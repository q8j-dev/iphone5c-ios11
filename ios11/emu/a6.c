#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "chardev/char-fe.h"
#include "hw/boards.h"
#include "hw/irq.h"
#include "hw/loader.h"
#include "hw/qdev-core.h"
#include "system/address-spaces.h"
#include "system/runstate.h"
#include "system/system.h"
#include "target/arm/cpregs.h"
#include "target/arm/cpu.h"
#include "target/arm/gtimer.h"

#define RAM_BASE 0x80000000
#define IO_BASE 0x30000000
#define IO_SIZE 0x10000000
#define AIC_BASE 0x3F200000
#define EXIT_BASE 0x3FFF0000
#define NIRQ 192

typedef struct {
    MemoryRegion mr;
    qemu_irq out;
    uint32_t mask[8], sw[8], hw[8], ipi, ipimask, cfg, dest[NIRQ];
} Aic;

typedef struct {
    MemoryRegion mr;
    CharBackend chr;
    qemu_irq irq;
    uint32_t reg[16];
    uint8_t fifo[256];
    unsigned head, tail, pend;
} Uart;

typedef struct {
    ARMCPU *cpu;
    MemoryRegion io, exitmr;
    Aic aic;
    Uart uart[7];
    qemu_irq irq;
    bool timer[2], ext;
    GHashTable *seen;
    uint32_t *back;
} A6;

static int aic_next(Aic *s)
{
    for (int i = 0; i < 8; i++) {
        uint32_t p = (s->hw[i] | s->sw[i]) & ~s->mask[i];
        if (p) {
            return i * 32 + ctz32(p);
        }
    }
    return -1;
}

static void aic_update(Aic *s)
{
    qemu_set_irq(s->out, aic_next(s) >= 0 || (s->ipi & ~s->ipimask));
}

static void aic_set(void *o, int n, int level)
{
    Aic *s = o;
    s->hw[n / 32] = deposit32(s->hw[n / 32], n & 31, 1, level);
    aic_update(s);
}

static uint64_t aic_read(void *o, hwaddr a, unsigned z)
{
    Aic *s = o;
    int n;
    switch (a) {
    case 0x0:
        return 0;
    case 0x4:
        return NIRQ;
    case 0x8:
        return 2;
    case 0x10:
        return s->cfg;
    case 0x1020:
        return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 3 / 125;
    case 0x1028:
        return (qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 3 / 125) >> 32;
    case 0x2000:
        return 0;
    case 0x2004:
        if (s->ipi & ~s->ipimask) {
            uint32_t k = s->ipi & ~s->ipimask;
            k = k & 1 ? 1 : 1u << 31;
            s->ipimask |= k;
            aic_update(s);
            return 4 << 16 | (k == 1 ? 1 : 2);
        }
        n = aic_next(s);
        if (n < 0) {
            return 0;
        }
        s->mask[n / 32] |= 1u << (n & 31);
        aic_update(s);
        return 1 << 16 | n;
    }
    if (a >= 0x3000 && a < 0x3000 + NIRQ * 4) {
        return s->dest[(a - 0x3000) / 4];
    }
    if (a >= 0x4000 && a < 0x4300) {
        int i = a >> 2 & 31;
        if (i < 8) {
            uint32_t *t[] = {s->sw, s->sw, s->mask, s->mask, s->hw, s->hw};
            return t[(a - 0x4000) >> 7][i];
        }
    }
    warn_report_once("aic read %" HWADDR_PRIx, a);
    return 0;
}

static void aic_write(void *o, hwaddr a, uint64_t v, unsigned z)
{
    Aic *s = o;
    switch (a) {
    case 0x10:
        s->cfg = v;
        return;
    case 0x2008:
        s->ipi |= v;
        aic_update(s);
        return;
    case 0x200C:
        s->ipi &= ~v;
        aic_update(s);
        return;
    case 0x2024:
        s->ipimask |= v;
        aic_update(s);
        return;
    case 0x2028:
        s->ipimask &= ~v;
        aic_update(s);
        return;
    }
    if (a >= 0x3000 && a < 0x3000 + NIRQ * 4) {
        s->dest[(a - 0x3000) / 4] = v;
        return;
    }
    if (a >= 0x4000 && a < 0x4200) {
        int i = a >> 2 & 31, k = (a - 0x4000) >> 7;
        if (i < 8) {
            uint32_t *t = k < 2 ? &s->sw[i] : &s->mask[i];
            *t = k & 1 ? *t & ~v : *t | v;
            aic_update(s);
            return;
        }
    }
    warn_report("aic write %" HWADDR_PRIx " = %" PRIx64, a, v);
}

static const MemoryRegionOps aic_ops = {
    .read = aic_read, .write = aic_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static void uart_update(Uart *u)
{
    unsigned k = u->pend;
    if (u->head != u->tail) {
        k |= 1;
    }
    qemu_set_irq(u->irq, ((k & 1) && (u->reg[1] & 0x1000)) || ((k & 2) && (u->reg[1] & 0x2000)));
}

static uint64_t uart_read(void *o, hwaddr a, unsigned z)
{
    Uart *u = o;
    unsigned n = u->head - u->tail;
    switch (a) {
    case 0x10:
        return 6 | (n > 0) | (n ? 0x10 : 0) | (u->pend & 2 ? 0x20 : 0);
    case 0x14:
        return 0;
    case 0x18:
        return MIN(n, 15);
    case 0x24: {
        uint8_t c = n ? u->fifo[u->tail++ & 255] : 0;
        qemu_chr_fe_accept_input(&u->chr);
        uart_update(u);
        return c;
    }
    }
    return a < 64 ? u->reg[a / 4] : 0;
}

static void uart_write(void *o, hwaddr a, uint64_t v, unsigned z)
{
    Uart *u = o;
    uint8_t c = v;
    if (a == 0x20) {
        qemu_chr_fe_write_all(&u->chr, &c, 1);
        u->pend |= 2;
    } else if (a == 0x10) {
        if (v & 0x20) {
            u->pend &= ~2;
        }
    } else if (a < 64) {
        u->reg[a / 4] = v;
    }
    uart_update(u);
}

static const MemoryRegionOps uart_ops = {
    .read = uart_read, .write = uart_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static int uart_room(void *o)
{
    Uart *u = o;
    return 255 - (u->head - u->tail);
}

static void uart_input(void *o, const uint8_t *b, int n)
{
    Uart *u = o;
    while (n--) {
        u->fifo[u->head++ & 255] = *b++;
    }
    uart_update(u);
}

static void io_log(A6 *m, char k, hwaddr a, uint64_t v)
{
    uint64_t key = a << 1 | (k == 'w');
    if (g_hash_table_add(m->seen, GUINT_TO_POINTER((gsize)key))) {
        fprintf(stderr, "io %c %08" PRIx64 " = %" PRIx64 " pc %08x lr %08x\n", k, (uint64_t)a + IO_BASE, v, m->cpu->env.regs[15], m->cpu->env.regs[14]);
    }
}

static uint64_t io_read(void *o, hwaddr a, unsigned z)
{
    A6 *m = o;
    uint32_t v = m->back[a / 4] >> (a & 3) * 8;
    io_log(m, 'r', a, v);
    return v;
}

static void io_write(void *o, hwaddr a, uint64_t v, unsigned z)
{
    A6 *m = o;
    io_log(m, 'w', a, v);
    if (z == 4) {
        m->back[a / 4] = v;
    }
}

static const MemoryRegionOps io_ops = {
    .read = io_read, .write = io_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static void exit_write(void *o, hwaddr a, uint64_t v, unsigned z)
{
    qemu_system_shutdown_request_with_code(SHUTDOWN_CAUSE_GUEST_SHUTDOWN, v);
}

static uint64_t exit_read(void *o, hwaddr a, unsigned z)
{
    return 0;
}

static const MemoryRegionOps exit_ops = {
    .read = exit_read, .write = exit_write, .endianness = DEVICE_LITTLE_ENDIAN,
};

static const ARMCPRegInfo swift_regs[] = {
    { .name = "SWIFT", .cp = 15, .crn = 15, .crm = CP_ANY, .opc1 = CP_ANY, .opc2 = CP_ANY,
      .access = PL1_RW, .type = ARM_CP_CONST | ARM_CP_OVERRIDE, .resetvalue = 0 },
};

extern bool arm_swift_timer;

static void irq_update(A6 *m)
{
    arm_swift_timer = m->timer[0] || m->timer[1];
    qemu_set_irq(m->irq, m->ext || arm_swift_timer);
}

static void timer_set(void *o, int n, int level)
{
    A6 *m = o;
    m->timer[n] = level;
    irq_update(m);
}

static void ext_set(void *o, int n, int level)
{
    A6 *m = o;
    m->ext = level;
    irq_update(m);
}

static void a6_init(MachineState *ms)
{
    A6 *m = g_new0(A6, 1);
    MemoryRegion *sys = get_system_memory();
    Object *c = object_new(ms->cpu_type);
    object_property_set_bool(c, "has_el3", false, NULL);
    object_property_set_bool(c, "has_el2", false, NULL);
    object_property_set_int(c, "midr", 0x610F0001, NULL);
    object_property_set_int(c, "cntfrq", 24000000, NULL);
    ARM_CPU(c)->ccsidr[2] = 0x70FFE03A;
    qdev_realize(DEVICE(c), NULL, &error_fatal);
    m->cpu = ARM_CPU(c);
    define_arm_cp_regs(m->cpu, swift_regs);

    memory_region_add_subregion(sys, RAM_BASE, ms->ram);
    MemoryRegion *rom = g_new(MemoryRegion, 1);
    memory_region_init_ram(rom, NULL, "stub", 64 * KiB, &error_fatal);
    memory_region_add_subregion(sys, 0, rom);

    m->seen = g_hash_table_new(NULL, NULL);
    m->back = g_malloc0(IO_SIZE);
    memory_region_init_io(&m->io, NULL, &io_ops, m, "io", IO_SIZE);
    memory_region_add_subregion_overlap(sys, IO_BASE, &m->io, -1);

    memset(m->aic.mask, 0xFF, sizeof(m->aic.mask));
    m->aic.ipimask = ~0u;
    m->irq = qdev_get_gpio_in(DEVICE(c), ARM_CPU_IRQ);
    m->aic.out = qemu_allocate_irq(ext_set, m, 0);
    memory_region_init_io(&m->aic.mr, NULL, &aic_ops, &m->aic, "aic", 0x10000);
    memory_region_add_subregion(sys, AIC_BASE, &m->aic.mr);
    qemu_irq *irq = qemu_allocate_irqs(aic_set, &m->aic, NIRQ);

    for (int i = 1; i < 7; i++) {
        static const unsigned base[7] = {0, 0x32600000, 0x32700000, 0x32800000, 0x32900000, 0x32A00000, 0x32B00000};
        Uart *u = &m->uart[i];
        u->irq = irq[0x15 + i];
        memory_region_init_io(&u->mr, NULL, &uart_ops, u, "uart", 0x1000);
        memory_region_add_subregion(sys, base[i], &u->mr);
        if (i == 6 && serial_hd(0)) {
            qemu_chr_fe_init(&u->chr, serial_hd(0), &error_fatal);
            qemu_chr_fe_set_handlers(&u->chr, uart_room, uart_input, NULL, NULL, u, NULL, true);
        }
    }

    qemu_irq *t = qemu_allocate_irqs(timer_set, m, 2);
    qdev_connect_gpio_out(DEVICE(c), GTIMER_PHYS, t[0]);
    qdev_connect_gpio_out(DEVICE(c), GTIMER_VIRT, t[1]);

    memory_region_init_io(&m->exitmr, NULL, &exit_ops, m, "exit", 0x1000);
    memory_region_add_subregion(sys, EXIT_BASE, &m->exitmr);
}

static void a6_machine_init(MachineClass *mc)
{
    mc->desc = "Apple A6 (S5L8950X), just enough to boot xnu";
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a15");
    mc->default_ram_size = 1 * GiB;
    mc->default_ram_id = "ram";
    mc->init = a6_init;
    mc->max_cpus = 1;
}

DEFINE_MACHINE("a6", a6_machine_init)

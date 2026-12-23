typedef unsigned u32;
typedef unsigned long long u64;

typedef struct {
  u32 w[32];
} Rest;

u64 G_sigprocmask(u32, u32, u32, u32, Rest);

static void mask(u32 how, u32 set, u32 old) {
  u32 stack[4] = {0};
  Rest r = {{old}};
  r.w[14] = (u32)stack;
  G_sigprocmask(how, 0, set, 0, r);
}

void rt_mask_save(u32 buf) { mask(1, 0, buf + 0xB0); }
void rt_mask_restore(u32 buf) { mask(3, buf + 0xB0, 0); }

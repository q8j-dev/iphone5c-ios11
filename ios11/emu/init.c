#include <stddef.h>

static int sys(int n, int a, int b, int c, int d)
{
    register int r0 __asm__("r0") = a;
    register int r1 __asm__("r1") = b;
    register int r2 __asm__("r2") = c;
    register int r3 __asm__("r3") = d;
    register int ip __asm__("r12") = n;
    __asm__ volatile("svc #0x80\n it cs\n movcs r0, #-1" : "+r"(r0), "+r"(r1) : "r"(r2), "r"(r3), "r"(ip) : "memory", "cc");
    return r0;
}

void start(void *sp, int slide)
{
    static const char m[] = "hello from user space\n";
    int f = sys(5, (int)"/dev/console", 2, 0, 0);
    sys(4, f, (int)m, sizeof m - 1, 0);
    for (;;)
        sys(93, 0, 0, 0, 0);
}

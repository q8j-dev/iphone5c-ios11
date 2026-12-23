typedef unsigned u32;
typedef unsigned char u8;

void *memcpy(void *d, const void *s, u32 n) {
  u8 *a = d;
  const u8 *b = s;
  if (!(((u32)a | (u32)b) & 3))
    for (; n >= 4; n -= 4, a += 4, b += 4)
      *(u32 *)a = *(const u32 *)b;
  while (n--)
    *a++ = *b++;
  return d;
}

void *memmove(void *d, const void *s, u32 n) {
  u8 *a = d;
  const u8 *b = s;
  if (a <= b || a >= b + n)
    return memcpy(d, s, n);
  while (n--)
    a[n] = b[n];
  return d;
}

void *memset(void *d, int v, u32 n) {
  u8 *a = d;
  while (n--)
    *a++ = v;
  return d;
}

void __aeabi_memclr(void *d, u32 n) { memset(d, 0, n); }
void __aeabi_memset(void *d, u32 n, int v) { memset(d, v, n); }
#define ALIAS(n, t) __typeof__(t) n __attribute__((alias(#t)))
ALIAS(__aeabi_memcpy, memcpy);
ALIAS(__aeabi_memcpy4, memcpy);
ALIAS(__aeabi_memcpy8, memcpy);
ALIAS(__aeabi_memmove, memmove);
ALIAS(__aeabi_memmove4, memmove);
ALIAS(__aeabi_memmove8, memmove);
ALIAS(__aeabi_memclr4, __aeabi_memclr);
ALIAS(__aeabi_memclr8, __aeabi_memclr);
ALIAS(__aeabi_memset4, __aeabi_memset);
ALIAS(__aeabi_memset8, __aeabi_memset);

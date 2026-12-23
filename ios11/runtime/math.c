typedef unsigned u32;
typedef unsigned long long u64;

typedef union {
  double d;
  u64 u;
} D;
typedef union {
  float f;
  u32 u;
} F;

#define SD (1ull << 63)
#define SF (1u << 31)

double trunc(double d) {
  D x = {d};
  int e = (int)(x.u >> 52 & 0x7FF) - 1023;
  if (e >= 52)
    return d + 0.0;
  x.u &= e < 0 ? SD : ~((1ull << (52 - e)) - 1);
  return x.d;
}

float truncf(float d) {
  F x = {d};
  int e = (int)(x.u >> 23 & 0xFF) - 127;
  if (e >= 23)
    return d + 0.0f;
  x.u &= e < 0 ? SF : ~((1u << (23 - e)) - 1);
  return x.f;
}

static double sd(double r, double s) {
  D x = {r}, y = {s};
  x.u = (x.u & ~SD) | (y.u & SD);
  return x.d;
}

static float sf(float r, float s) {
  F x = {r}, y = {s};
  x.u = (x.u & ~SF) | (y.u & SF);
  return x.f;
}

double floor(double d) {
  double t = trunc(d);
  return t > d ? t - 1 : t;
}

float floorf(float d) {
  float t = truncf(d);
  return t > d ? t - 1 : t;
}

double ceil(double d) {
  double t = trunc(d);
  return t < d ? sd(t + 1, d) : t;
}

double round(double d) {
  double t = trunc(d), r = d - t;
  if (r >= 0.5)
    return t + 1;
  return r <= -0.5 ? t - 1 : t;
}

float roundf(float d) {
  float t = truncf(d), r = d - t;
  if (r >= 0.5f)
    return t + 1;
  return r <= -0.5f ? t - 1 : t;
}

double rint(double d) {
  D x = {d};
  if ((x.u >> 52 & 0x7FF) >= 1075)
    return d + 0.0;
  volatile double t = x.u >> 63 ? d - 0x1p52 : d + 0x1p52;
  return sd(x.u >> 63 ? t + 0x1p52 : t - 0x1p52, d);
}

float rintf(float d) {
  F x = {d};
  if ((x.u >> 23 & 0xFF) >= 150)
    return d + 0.0f;
  volatile float t = x.u >> 31 ? d - 0x1p23f : d + 0x1p23f;
  return sf(x.u >> 31 ? t + 0x1p23f : t - 0x1p23f, d);
}

double roundeven(double d) {
  double t = trunc(d), r = sd(d - t, 1);
  if (r > 0.5 || (r == 0.5 && trunc(t / 2) * 2 != t))
    return sd(sd(t, 1) + 1, d);
  return t;
}

float roundevenf(float d) {
  float t = truncf(d), r = sf(d - t, 1);
  if (r > 0.5f || (r == 0.5f && truncf(t / 2) * 2 != t))
    return sf(sf(t, 1) + 1, d);
  return t;
}

double nearbyint(double d) { return rint(d); }
float nearbyintf(float d) { return rintf(d); }

double fmax(double a, double b) {
  D x = {a};
  if (a != a)
    return b;
  if (b != b)
    return a;
  return a == b ? (x.u >> 63 ? b : a) : a > b ? a : b;
}

double fmin(double a, double b) {
  D x = {a};
  if (a != a)
    return b;
  if (b != b)
    return a;
  return a == b ? (x.u >> 63 ? a : b) : a < b ? a : b;
}

float fmaxf(float a, float b) { return fmax(a, b); }
float fminf(float a, float b) { return fmin(a, b); }

#include "objc.h"

extern "C" {
void objc_exception_throw(id);
u64 *eh_out;
u64 eh_cnt;
}
static void put(u64 v) { eh_out[eh_cnt++] = v; }

__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
+ (Class)class;
- (id)init;
- (void)dealloc;
- (id)retain;
- (void)release;
- (BOOL)isKindOfClass:(Class)c;
@end

__attribute__((objc_exception))
@interface Err : NSObject {
@public
  u64 code;
}
@end
@implementation Err
- (void)dealloc {
  put(0xDEAD0000 + code);
  [super dealloc];
}
@end
__attribute__((objc_exception))
@interface Err2 : Err
@end
@implementation Err2
@end
@interface Other : NSObject
@end
@implementation Other
@end

static id mk(Class c, u64 n) {
  Err *e = [[(id)c alloc] init];
  e->code = n;
  return e;
}

struct Guard {
  u64 n;
  Guard(u64 x) : n(x) {}
  ~Guard() { put(0x6000 + n); }
};

struct Base {
  u64 a;
  virtual ~Base() {}
  virtual u64 v() { return a; }
};
struct Derived : Base {
  u64 b;
  u64 v() { return a * 100 + b; }
};

__attribute__((noinline)) static u64 thrower(u64 k, double d) {
  switch (k) {
  case 1: @throw mk([Err class], 1);
  case 2: @throw mk([Err2 class], 2);
  case 3: throw 42;
  case 4: {
    Derived x;
    x.a = 7;
    x.b = 8;
    throw x;
  }
  case 5: throw "text";
  case 6: @throw mk([Other class], 0);
  }
  return k + (u64)d;
}

__attribute__((noinline)) static u64 mid(u64 k, double d, u64 z) {
  Guard g(k);
  double keep = d * 3;
  u64 r = thrower(k, d);
  put(r + z);
  return r + (u64)keep;
}

__attribute__((noinline)) static u64 catcher(u64 k, u64 a, u64 b, double d) {
  u64 keep = a * b;
  double fk = d * 7;
  @try {
    return mid(k, d, a);
  } @catch (Err2 *e) {
    put(0x200 + e->code);
  } @catch (Err *e) {
    put(0x100 + e->code);
  } @finally {
    put(0x300);
  }
  put(keep);
  put((u64)(fk * 1000));
  return keep + 1;
}

static u64 cxx(u64 k) {
  try {
    Guard g(k + 10);
    return catcher(k, 3, 0x100000001ull, 2.5);
  } catch (int i) {
    put(i);
    return 1;
  } catch (Base &b) {
    put(b.v());
    return 2;
  } catch (const char *s) {
    put(s[0]);
    return 3;
  }
}

static u64 nested() {
  u64 r = 0;
  for (u64 i = 0; i < 5; i++) {
    @try {
      @try {
        thrower(i % 3, i);
        r += 1;
      } @catch (Err2 *e) {
        r += 100;
        @throw;
      }
    } @catch (id e) {
      r += 10000;
    }
  }
  return r;
}

static u64 sync(id o) {
  u64 r = 0;
  @try {
    @synchronized(o) {
      r = thrower(1, 0);
    }
  } @catch (id e) {
    r = 77;
  }
  @synchronized(o) {
    r++;
  }
  return r;
}

extern "C" u64 run_eh(u64 *o) {
  eh_out = o;
  eh_cnt = 0;
  for (u64 k = 0; k < 6; k++)
    put(cxx(k));
  @try {
    put(cxx(6));
  } @catch (id e) {
    put(0x999);
  }
  put(nested());
  put(sync(mk([Err class], 50)));
  return eh_cnt;
}

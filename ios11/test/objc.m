#include "objc.h"

__attribute__((objc_root_class))
@interface NSObject { Class isa; }
+ (id)alloc;
+ (id)new;
+ (Class)class;
+ (Class)superclass;
- (id)init;
- (void)dealloc;
- (id)retain;
- (void)release;
- (id)autorelease;
- (u64)retainCount;
- (BOOL)isKindOfClass:(Class)c;
- (BOOL)respondsToSelector:(SEL)s;
- (BOOL)conformsToProtocol:(id)p;
- (id)performSelector:(SEL)s withObject:(id)o;
- (u64)hash;
- (BOOL)isEqual:(id)o;
@end
@interface Protocol : NSObject
@end

static u64 *out;
static u64 cnt;
static u64 deaths, loads, inits;
static void put(u64 v) { out[cnt++] = v; }
static void puts64(const char *s) {
  u64 h = 1469598103934665603ull;
  while (*s)
    h = (h ^ (unsigned char)*s++) * 1099511628211ull;
  put(h);
}
static u64 bits(double d) { union { double d; u64 u; } x; x.d = d; return x.u; }
static u64 fbits(float d) { union { float d; unsigned u; } x; x.d = d; return x.u; }

@protocol Shape
- (double)area;
@optional
- (void)missing;
@end

@interface Base : NSObject {
@public
  u64 tag;
  double side;
}
@property(nonatomic, retain) id child;
@property(atomic, retain) id achild;
@property(nonatomic) int small;
@property(atomic) Rect frame;
+ (id)make:(u64)t;
- (u64)value;
- (u64)add:(u64)a;
- (u64)six:(u64)a b:(u64)b c:(int)c d:(char)d e:(u64)e f:(u64)f;
- (u64)many:(u64)a b:(u64)b c:(u64)c d:(u64)d e:(u64)e f:(u64)f g:(u64)g h:(u64)h i:(u64)i;
- (double)fp:(double)a f:(float)b i:(int)c d:(double)d;
- (Rect)rect:(Rect)r by:(double)k;
- (Big)big:(u64)a;
- (Pair)pair:(u64)a;
- (u64)sum:(int)n, ...;
- (float)half:(float)x;
@end

@interface Sub : Base <Shape>
- (u64)subOnly;
@end

@interface Base (Extra)
- (u64)extra;
- (u64)value2;
@end

@interface Dyn : NSObject
- (u64)dyn:(u64)a;
@end

@implementation Base
@synthesize child, achild, small, frame;
+ (void)load { loads = loads * 10 + 1; }
+ (void)initialize { inits = inits * 10 + (self == (Class)objc_getClass("Base") ? 1 : 2); }
+ (id)make:(u64)t {
  Base *b = [[self alloc] init];
  b->tag = t;
  b->side = t * 0.5;
  return [b autorelease];
}
- (void)dealloc {
  deaths = deaths * 31 + tag;
  self.child = nil;
  self.achild = nil;
  [super dealloc];
}
- (u64)value { return tag; }
- (u64)add:(u64)a { return tag + a; }
- (u64)six:(u64)a b:(u64)b c:(int)c d:(char)d e:(u64)e f:(u64)f { return a * 3 + b * 5 + c * 7 + d * 11 + e * 13 + f * 17 + tag; }
- (u64)many:(u64)a b:(u64)b c:(u64)c d:(u64)d e:(u64)e f:(u64)f g:(u64)g h:(u64)h i:(u64)i {
  return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9 + tag;
}
- (double)fp:(double)a f:(float)b i:(int)c d:(double)d { return a * b + c / d + side; }
- (Rect)rect:(Rect)r by:(double)k { return (Rect){r.x * k, r.y * k, r.w + k, r.h - side}; }
- (Big)big:(u64)a { return (Big){a, a + 1, a * a, tag, ~a}; }
- (Pair)pair:(u64)a { return (Pair){a << 33, a ^ tag}; }
- (u64)sum:(int)n, ... {
  va_list l;
  __builtin_va_start(l, n);
  u64 s = 0;
  while (n--)
    s = s * 7 + __builtin_va_arg(l, u64);
  double d = __builtin_va_arg(l, double);
  __builtin_va_end(l);
  return s + bits(d);
}
- (float)half:(float)x { return x / 2; }
@end

@implementation Sub
+ (void)load { loads = loads * 10 + 2; }
- (u64)value { return [super value] * 1000 + 7; }
- (double)area { return side * side; }
- (u64)subOnly { return 99; }
@end

@implementation Base (Extra)
+ (void)load { loads = loads * 10 + 3; }
- (u64)extra { return tag ^ 0xF0F0F0F0F0F0F0F0ull; }
- (u64)value2 { return tag * 2; }
@end

static id dynImp(id self, SEL _cmd, u64 a) { return (id)(a * 5 + 1); }

@implementation Dyn
+ (BOOL)resolveInstanceMethod:(SEL)s {
  if (s == @selector(dyn:)) {
    put(class_addMethod(self, s, (IMP)dynImp, "Q@:Q"));
    return 1;
  }
  return 0;
}
@end

@interface Tag : NSObject
- (u64)payload;
@end
@implementation Tag
- (u64)payload { return (u64)self & 0x0FFFFFFFFFFFFFFFull; }
- (id)retain { return self; }
- (void)release {}
@end

static id newImp(id self, SEL _cmd) { return (id)0x1234567890ull; }
static char key;

u64 run(u64 *o) {
  out = o;
  cnt = 0;
  put(loads);
  void *p = objc_autoreleasePoolPush();
  Base *b = [Base make:42];
  Sub *s = [Sub make:5];
  put(inits);
  put([b value]);
  put([s value]);
  put([b add:0xFFFFFFFF]);
  put([s add:0xFFFFFFFFFFull]);
  put([b six:1 b:2 c:-3 d:-4 e:0x100000000ull f:6]);
  put([s many:1 b:2 c:3 d:4 e:5 f:6 g:7 h:8 i:0x900000000ull]);
  put(bits([b fp:1.25 f:3.5f i:-7 d:0.3]));
  Rect r = [b rect:(Rect){1, 2, 3, 4} by:2.5];
  put(bits(r.x)); put(bits(r.y)); put(bits(r.w)); put(bits(r.h));
  Big g = [b big:0x123456789ull];
  put(g.a); put(g.b); put(g.c); put(g.d); put(g.e);
  Pair q = [s pair:77];
  put(q.a); put(q.b);
  put([b sum:3, 1ull, 2ull, 0x300000000ull, 6.5]);
  put(fbits([b half:5.0f]));
  put([b extra]); put([s value2]); put([s subOnly]);
  put(bits([s area]));

  Base *z = nil;
  put([z value]);
  put(bits([z fp:1 f:2 i:3 d:4]));
  r = [z rect:(Rect){1, 2, 3, 4} by:2];
  put(bits(r.x)); put(bits(r.h));
  q = [z pair:1];
  put(q.a); put(q.b);

  put([(Dyn *)[[Dyn alloc] init] dyn:9]);
  put([s isKindOfClass:[Base class]]);
  put([b isKindOfClass:[Sub class]]);
  put([s respondsToSelector:@selector(subOnly)]);
  put([b respondsToSelector:@selector(subOnly)]);
  put([s conformsToProtocol:(id)@protocol(Shape)]);
  put([b conformsToProtocol:(id)@protocol(Shape)]);
  put((u64)[b performSelector:@selector(add:) withObject:(id)8]);
  put([Sub superclass] == [Base class]);
  puts64(class_getName(object_getClass((id)s)));
  puts64(class_getName(class_getSuperclass([Base class])));
  put(class_getInstanceSize([Base class]));
  put([b isEqual:b]); put([b isEqual:s]);

  put([b retainCount]);
  [b retain];
  put([b retainCount]);
  [b release];
  for (int i = 0; i < 600; i++)
    objc_retain((id)b);
  put([b retainCount]);
  for (int i = 0; i < 600; i++)
    objc_release((id)b);
  put([b retainCount]);

  Base *c = [[Base alloc] init];
  c->tag = 1000;
  b.child = (id)c;
  b.achild = (id)c;
  put([c retainCount]);
  put([(Base *)b.achild value]);
  b.small = -5;
  put(b.small);
  b.frame = (Rect){9, 8, 7, 6};
  put(bits(b.frame.w));
  id w;
  objc_initWeak(&w, (id)c);
  put(objc_loadWeak(&w) == (id)c);
  [c release];
  void *p2 = objc_autoreleasePoolPush();
  put([(Base *)objc_loadWeak(&w) value]);
  objc_autoreleasePoolPop(p2);
  b.child = nil;
  p2 = objc_autoreleasePoolPush();
  b.achild = nil;
  objc_autoreleasePoolPop(p2);
  put(deaths);

  Base *own = [[Base alloc] init], *val = [[Base alloc] init];
  own->tag = 3;
  val->tag = 4;
  id w2;
  objc_initWeak(&w2, (id)val);
  put(objc_loadWeak(&w2) != nil);
  objc_setAssociatedObject((id)own, &key, (id)val, 01401);
  put([(Base *)objc_getAssociatedObject((id)own, &key) value]);

  SEL sels[64];
  Class k = objc_allocateClassPair([Base class], "Made", 0);
  put(class_addIvar(k, "extraIvar", 8, 3, "Q"));
  for (int i = 0; i < 40; i++) {
    char n[8] = {'d', 'm', '0' + i / 10, '0' + i % 10, ':', 0};
    sels[i] = sel_registerName(n);
    put(class_addMethod(k, sels[i], (IMP)dynImp, "Q@:Q"));
  }
  objc_registerClassPair(k);
  id made = [[(id)k alloc] init];
  put(class_getInstanceSize(k));
  for (int t = 0; t < 3; t++)
    for (int i = 0; i < 40; i++)
      put((u64)[(NSObject *)made performSelector:sels[i] withObject:(id)(u64)(t * 100 + i)]);
  puts64(sel_getName(sels[17]));
  put(class_respondsToSelector(k, sels[39]));
  unsigned n = 0;
  Method *ml = class_copyMethodList([Base class], &n);
  put(n);
  u64 h = 0;
  for (unsigned i = 0; i < n; i++)
    for (const char *x = sel_getName(method_getName(ml[i])); *x; x++)
      h = h * 31 + *x;
  put(h);
  free(ml);

  method_exchangeImplementations(class_getInstanceMethod([Base class], @selector(extra)), class_getInstanceMethod([Base class], @selector(value2)));
  put([b extra]); put([b value2]);
  class_replaceMethod([Sub class], @selector(subOnly), (IMP)newImp, "Q@:");
  put([s subOnly]);

  _objc_registerTaggedPointerClass(3, [Tag class]);
  id t = (id)0xB000000000ABCDEFull;
  put([(Tag *)t payload]);
  put(objc_retain(t) == t);
  puts64(class_getName(object_getClass(t)));

  objc_autoreleasePoolPop(p);
  put(deaths);
  put([(id)own retainCount]);
  [val release];
  put(objc_loadWeak(&w2) != nil);
  [own release];
  put(objc_loadWeak(&w2) != nil);
  objc_destroyWeak(&w);
  objc_destroyWeak(&w2);
  put(deaths);
  return cnt;
}

static Base *bench;
void prep(void) { bench = [[Base alloc] init]; bench->tag = 1; [bench value]; [bench add:1]; }
u64 loop0(u64 n) { u64 s = 0; while (n--) { __asm__ volatile("" : "+r"(s)); s += 1; } return s; }
u64 loop1(u64 n) { u64 s = 0; Base *b = bench; while (n--) s += [b value]; return s; }
u64 loop2(u64 n) { u64 s = 0; Base *b = bench; while (n--) s += [b add:n]; return s; }

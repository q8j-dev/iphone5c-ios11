#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned long long u64;
typedef long long i64;
typedef struct objc_class *Class;
typedef struct objc_object { Class isa; } *id;
typedef struct objc_selector *SEL;
typedef id (*IMP)(id, SEL, ...);
typedef struct objc_method *Method;
typedef signed char BOOL;
typedef __builtin_va_list va_list;
typedef struct { double x, y, w, h; } Rect;
typedef struct { u64 a, b, c, d, e; } Big;
typedef struct { u64 a, b; } Pair;
#define nil ((id)0)

id objc_getClass(const char *);
id objc_getMetaClass(const char *);
SEL sel_registerName(const char *);
const char *sel_getName(SEL);
BOOL class_addMethod(Class, SEL, IMP, const char *);
Class class_getSuperclass(Class);
Class object_getClass(id);
const char *class_getName(Class);
u64 class_getInstanceSize(Class);
BOOL class_respondsToSelector(Class, SEL);
BOOL class_conformsToProtocol(Class, id);
Method class_getInstanceMethod(Class, SEL);
Method *class_copyMethodList(Class, unsigned *);
SEL method_getName(Method);
const char *method_getTypeEncoding(Method);
void method_exchangeImplementations(Method, Method);
IMP class_replaceMethod(Class, SEL, IMP, const char *);
Class objc_allocateClassPair(Class, const char *, u64);
void objc_registerClassPair(Class);
BOOL class_addIvar(Class, const char *, u64, unsigned char, const char *);
void objc_setAssociatedObject(id, const void *, id, u64);
id objc_getAssociatedObject(id, const void *);
id objc_retain(id);
void objc_release(id);
id objc_autorelease(id);
void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *);
id objc_storeWeak(id *, id);
id objc_initWeak(id *, id);
id objc_loadWeak(id *);
void objc_destroyWeak(id *);
void _objc_registerTaggedPointerClass(unsigned short, Class);
id object_copy(id, u64);
void free(void *);
void *malloc(u64);
#ifdef __cplusplus
}
#endif

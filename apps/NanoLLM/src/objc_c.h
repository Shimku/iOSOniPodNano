/* objc_c.h - just enough of the Objective-C runtime and UIKit/Foundation ABI
 * to write a UIKit app in plain C without an iPhone SDK. */
#ifndef OBJC_C_H
#define OBJC_C_H
#include <stdint.h>
#include <stddef.h>
typedef struct objc_object *id;
typedef struct objc_selector *SEL;
typedef struct objc_class *Class;
typedef signed char BOOL;
typedef id (*IMP)(id, SEL, ...);
typedef float CGFloat;
typedef struct { CGFloat x, y; } CGPoint;
typedef struct { CGFloat w, h; } CGSize;
typedef struct { CGPoint origin; CGSize size; } CGRect;
typedef struct { unsigned int location, length; } NSRange;
#define YES ((BOOL)1)
#define NO ((BOOL)0)
#define nil ((id)0)

id objc_getClass(const char *);
SEL sel_registerName(const char *);
id objc_msgSend(id, SEL, ...);
void objc_msgSend_stret(void *, id, SEL, ...);
Class objc_allocateClassPair(Class, const char *, size_t);
void objc_registerClassPair(Class);
BOOL class_addMethod(Class, SEL, IMP, const char *);
int UIApplicationMain(int, char **, id, id);

#define CLS(n) objc_getClass(n)
#define SL(n) sel_registerName(n)
#define MSG0(o, s) ((id (*)(id, SEL))objc_msgSend)((id)(o), SL(s))
#define MSG1(o, s, a) ((id (*)(id, SEL, id))objc_msgSend)((id)(o), SL(s), (id)(a))
#define MSGI(o, s, a) ((id (*)(id, SEL, int))objc_msgSend)((id)(o), SL(s), (a))
#define MSGF(o, s, a) ((id (*)(id, SEL, CGFloat))objc_msgSend)((id)(o), SL(s), (a))
#define MSGR(o, s, r) ((id (*)(id, SEL, CGRect))objc_msgSend)((id)(o), SL(s), (r))

static inline CGRect R(CGFloat x, CGFloat y, CGFloat w, CGFloat h) { CGRect r = { { x, y }, { w, h } }; return r; }
static inline id NSSTR(const char *s) { return ((id (*)(id, SEL, const char *))objc_msgSend)(CLS("NSString"), SL("stringWithUTF8String:"), s); }
#endif

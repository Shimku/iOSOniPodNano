#!/bin/sh
set -eu
DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="$DIR/armv6"
LD="${LD_WRAPPER:-$DIR/../tools/ld_wrapper.sh}"
mkdir -p "$OUT"

build_stub() {
    name="$1"
    install_name="$2"
    src="$3"
    printf "%s\n" "$src" > "$OUT/$name.c"
    clang -target armv6-apple-ios4.0 -O2 -Wno-builtin-requires-header -c "$OUT/$name.c" -o "$OUT/$name.o"
    if [ "$name" = "libSystem.B.dylib" ]; then
        # ld64-957 grandfathers /usr/lib/system/libsystem_kernel.dylib without a libSystem input;
        # rewrite LC_ID_DYLIB to /usr/lib/libSystem.B.dylib immediately after linking.
        "$LD" -arch armv6 -dylib -iphoneos_version_min 4.0 \
            -install_name /usr/lib/system/libsystem_kernel.dylib \
            "$OUT/$name.o" -o "$OUT/$name"
        install_name_tool -id "$install_name" "$OUT/$name"
    else
        "$LD" -arch armv6 -dylib -iphoneos_version_min 4.0 \
            -install_name "$install_name" \
            "$OUT/$name.o" "$OUT/libSystem.B.dylib" -o "$OUT/$name"
    fi
    rm -f "$OUT/$name.c" "$OUT/$name.o"
}

build_stub "libSystem.B.dylib" "/usr/lib/libSystem.B.dylib" '
void stub_binder(void) __asm__("dyld_stub_binder"); void stub_binder(void) {}
void _exit(int c) { for(;;){} }
void exit(int c) { for(;;){} }
int printf(const char *f, ...) { return 0; }
int fprintf(void *s, const char *f, ...) { return 0; }
int snprintf(char *b, unsigned long sz, const char *f, ...) { return 0; }
void *__stderrp;
void *__stdoutp;
int strcmp(const char *a, const char *b) { return 0; }
int strncmp(const char *a, const char *b, unsigned long n) { return 0; }
int strcasecmp(const char *a, const char *b) { return 0; }
int strncasecmp(const char *a, const char *b, unsigned long n) { return 0; }
unsigned long strlen(const char *s) { return 0; }
char *strchr(const char *s, int c) { return 0; }
char *strstr(const char *a, const char *b) { return 0; }
char *getenv(const char *n) { return 0; }
const char *getprogname(void) { return 0; }
void *dlopen(const char *p, int m) { return 0; }
void *dlsym(void *h, const char *s) { return 0; }
void *malloc(unsigned long n) { return 0; }
void *calloc(unsigned long a, unsigned long b) { return 0; }
void *realloc(void *p, unsigned long n) { return 0; }
void free(void *p) {}
void *memcpy(void *d, const void *s, unsigned long n) { return d; }
void *memmove(void *d, const void *s, unsigned long n) { return d; }
void *memset(void *d, int c, unsigned long n) { return d; }
int memcmp(const void *a, const void *b, unsigned long n) { return 0; }
void *memchr(const void *s, int c, unsigned long n) { return 0; }
unsigned long wcslen(const int *s) { return 0; }
int inet_pton(int af, const char *src, void *dst) { return 0; }
int gettimeofday(void *tv, void *tz) { return 0; }
unsigned int __umodsi3(unsigned int a, unsigned int b) { return 0; }
unsigned int __udivsi3(unsigned int a, unsigned int b) { return 0; }
unsigned long long __udivdi3(unsigned long long a, unsigned long long b) { return 0; }
unsigned long long __umoddi3(unsigned long long a, unsigned long long b) { return 0; }
void bzero(void *d, unsigned long n) {}
int open(const char *p, int f, ...) { return -1; }
long read(int fd, void *b, unsigned long n) { return -1; }
long write(int fd, const void *b, unsigned long n) { return -1; }
int close(int fd) { return 0; }
int fstat(int fd, void *st) { return -1; }
long time(long *t) { return 0; }
void *gmtime_r(const long *t, void *tm) { return 0; }
int pthread_mutex_init(void *m, const void *a) { return 0; }
int pthread_mutex_lock(void *m) { return 0; }
int pthread_mutex_unlock(void *m) { return 0; }
void qsort(void *b, unsigned long n, unsigned long s, int (*c)(const void*, const void*)) {}
void abort(void) { for(;;){} }
void __assert_rtn(const char *a, const char *b, int c, const char *d) { for(;;){} }
'

build_stub "CoreFoundation" "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation" '
void *kCFAllocatorDefault;
void *kCFTypeArrayCallBacks;
void *CFDataCreate(void *a, const unsigned char *b, long len) { return 0; }
void *CFArrayCreate(void *a, const void **v, long n, const void *cb) { return 0; }
void *CFStringCreateWithCString(void *a, const char *s, unsigned int enc) { return 0; }
void *CFRetain(void *o) { return o; }
void CFRelease(void *o) {}
'

build_stub "Security" "/System/Library/Frameworks/Security.framework/Security" '
int SSLNewContext(int isServer, void **ctx) { return 0; }
int SSLDisposeContext(void *ctx) { return 0; }
int SSLSetIOFuncs(void *ctx, void *rf, void *wf) { return 0; }
int SSLSetConnection(void *ctx, void *conn) { return 0; }
int SSLSetPeerDomainName(void *ctx, const char *n, unsigned long l) { return 0; }
int SSLSetSessionOption(void *ctx, int opt, unsigned char val) { return 0; }
int SSLSetEnableCertVerify(void *ctx, unsigned char val) { return 0; }
int SSLSetAllowsAnyRoot(void *ctx, unsigned char val) { return 0; }
int SSLSetAllowsExpiredCerts(void *ctx, unsigned char val) { return 0; }
int SSLHandshake(void *ctx) { return 0; }
int SSLRead(void *ctx, void *d, unsigned long l, unsigned long *p) { return 0; }
int SSLWrite(void *ctx, const void *d, unsigned long l, unsigned long *p) { return 0; }
int SSLClose(void *ctx) { return 0; }
int SSLGetSessionState(void *ctx, int *st) { return 0; }
int SSLGetNegotiatedProtocolVersion(void *ctx, int *p) { return 0; }
int SSLGetNegotiatedCipher(void *ctx, unsigned short *c) { return 0; }
int SSLGetBufferedReadSize(void *ctx, unsigned long *sz) { return 0; }
int SSLCopyPeerCertificates(void *ctx, void **certs) { return 0; }
int SSLCopyPeerTrust(void *ctx, void **trust) { return 0; }
void *SecCertificateCreateWithData(void *alloc, void *data) { return 0; }
void *SecPolicyCreateSSL(unsigned char server, void *host) { return 0; }
int SecTrustCreateWithCertificates(void *certs, void *policies, void **trust) { return 0; }
int SecTrustEvaluate(void *trust, unsigned int *result) { return 0; }
'

build_stub "libobjc.A.dylib" "/usr/lib/libobjc.A.dylib" '
void *objc_getClass(const char *n) { return 0; }
void *objc_getMetaClass(const char *n) { return 0; }
void *sel_registerName(const char *n) { return 0; }
void *objc_msgSend(void *s, void *op, ...) { return 0; }
void objc_msgSend_stret(void *out, void *s, void *op, ...) {}
void *objc_allocateClassPair(void *sup, const char *n, unsigned long ex) { return 0; }
void objc_registerClassPair(void *cls) {}
int class_addMethod(void *cls, void *sel, void *imp, const char *t) { return 0; }
void *class_getInstanceMethod(void *cls, void *sel) { return 0; }
void *class_getClassMethod(void *cls, void *sel) { return 0; }
void *method_getImplementation(void *m) { return 0; }
void *method_setImplementation(void *m, void *imp) { return 0; }
const char *method_getTypeEncoding(void *m) { return 0; }
void *object_getClass(void *o) { return 0; }
const char *class_getName(void *cls) { return 0; }
void *class_getSuperclass(void *cls) { return 0; }
'

echo "Built ARMv6 link stubs in $OUT"

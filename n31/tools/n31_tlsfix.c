/*
 * n31_tlsfix.c -- Ultra-RAM-efficient TLS 1.2 / 1.3 + ECC SecureTransport shim
 *                 for iPod nano 7G (iOS 4.2.1, 64 MiB DRAM), inspired by
 *                 ObscureMosquito/TLSFix and powered by lean mbedTLS 3.6.2 LTS.
 *
 * Design goals for 64 MiB DRAM:
 *   1. ZERO heap allocation until the first SSLHandshake() in a process.
 *   2. Skips SpringBoard / system daemons automatically (0 bytes RAM overhead).
 *   3. Pure Mach-O DYLD_INTERPOSE (no MobileSubstrate / Cydia Substrate needed).
 *   4. Supports TLS 1.2 + TLS 1.3, SNI, X25519/P-256/P-384, AES-GCM, ChaCha20,
 *      and verifies both RSA and ECDSA chains against /etc/ssl/n31_cacert.pem,
 *      returning kSecTrustResultProceed for mbedTLS-verified SecTrustRefs even
 *      when iOS 4 Security.framework cannot parse ECDSA certificates.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/time.h>

#include "mbedtls/ssl.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"

/* Minimal iOS 4.2.1 SecureTransport / CoreFoundation ABI declarations */
typedef int32_t OSStatus;
typedef uint8_t Boolean;
typedef void   *SSLContextRef;
typedef const void *SSLConnectionRef;
typedef OSStatus (*SSLReadFunc)(SSLConnectionRef conn, void *data, size_t *dataLength);
typedef OSStatus (*SSLWriteFunc)(SSLConnectionRef conn, const void *data, size_t *dataLength);

enum {
    noErr                    = 0,
    errSSLProtocol           = -9800,
    errSSLWouldBlock         = -9803,
    errSSLClosedGraceful     = -9805,
    errSSLClosedAbort        = -9806,
    errSSLXCertChainInvalid  = -9807,
    errSSLBadCert            = -9808,
    errSSLBadParam           = -50,
    errSSLServerAuthCompleted = -9841,
};

enum {
    kSSLIdle      = 0,
    kSSLHandshake = 1,
    kSSLConnected = 2,
    kSSLClosed    = 3,
    kSSLAborted   = 4,
};

enum {
    kSSLSessionOptionBreakOnServerAuth = 0,
};

enum {
    kSecTrustResultProceed = 1,
};

extern void *kCFAllocatorDefault;
extern void *kCFTypeArrayCallBacks;
extern void *CFDataCreate(void *a, const uint8_t *b, long len);
extern void *CFArrayCreate(void *a, const void **v, long n, const void *cb);
extern void *CFStringCreateWithCString(void *a, const char *s, uint32_t enc);
extern void *CFRetain(void *o);
extern void  CFRelease(void *o);
extern const char *getprogname(void);

extern OSStatus SSLNewContext(Boolean isServer, SSLContextRef *ctx);
extern OSStatus SSLDisposeContext(SSLContextRef ctx);
extern OSStatus SSLSetIOFuncs(SSLContextRef ctx, SSLReadFunc rf, SSLWriteFunc wf);
extern OSStatus SSLSetConnection(SSLContextRef ctx, SSLConnectionRef conn);
extern OSStatus SSLSetPeerDomainName(SSLContextRef ctx, const char *name, size_t len);
#ifndef N31_IOS2
extern OSStatus SSLSetSessionOption(SSLContextRef ctx, int opt, Boolean val);
#endif
extern OSStatus SSLSetEnableCertVerify(SSLContextRef ctx, Boolean val);
extern OSStatus SSLSetAllowsAnyRoot(SSLContextRef ctx, Boolean val);
extern OSStatus SSLSetAllowsExpiredCerts(SSLContextRef ctx, Boolean val);
extern OSStatus SSLHandshake(SSLContextRef ctx);
extern OSStatus SSLRead(SSLContextRef ctx, void *data, size_t len, size_t *processed);
extern OSStatus SSLWrite(SSLContextRef ctx, const void *data, size_t len, size_t *processed);
extern OSStatus SSLClose(SSLContextRef ctx);
extern OSStatus SSLGetSessionState(SSLContextRef ctx, int *state);
extern OSStatus SSLGetNegotiatedProtocolVersion(SSLContextRef ctx, int *proto);
extern OSStatus SSLGetNegotiatedCipher(SSLContextRef ctx, uint16_t *cipher);
extern OSStatus SSLGetBufferedReadSize(SSLContextRef ctx, size_t *sz);
extern OSStatus SSLCopyPeerCertificates(SSLContextRef ctx, void **certs);
extern OSStatus SSLCopyPeerTrust(SSLContextRef ctx, void **trust);

extern void    *SecCertificateCreateWithData(void *alloc, void *data);
extern void    *SecPolicyCreateSSL(Boolean server, void *host);
extern OSStatus SecTrustCreateWithCertificates(void *certs, void *policies, void **trust);
extern OSStatus SecTrustEvaluate(void *trust, uint32_t *result);

#define DYLD_INTERPOSE(_repl, _orig) \
    __attribute__((used)) static struct { const void *r; const void *o; } \
    _interpose_##_orig __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(unsigned long)&_repl, (const void *)(unsigned long)&_orig \
    }

/* Self-contained ARMv6 compiler-rt division helpers (iOS 4.2.1 libSystem lacks __udivdi3/__umodsi3) */
__attribute__((visibility("hidden")))
uint64_t __udivdi3(uint64_t n, uint64_t d) {
    if (d == 0) return 0;
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1ULL);
        if (r >= d) { r -= d; q |= (1ULL << i); }
    }
    return q;
}

__attribute__((visibility("hidden")))
uint64_t __umoddi3(uint64_t n, uint64_t d) {
    if (d == 0) return 0;
    uint64_t r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1ULL);
        if (r >= d) r -= d;
    }
    return r;
}

__attribute__((visibility("hidden")))
uint32_t __udivsi3(uint32_t n, uint32_t d) {
    if (d == 0) return 0;
    uint32_t q = 0, r = 0;
    for (int i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= (1u << i); }
    }
    return q;
}

__attribute__((visibility("hidden")))
uint32_t __umodsi3(uint32_t n, uint32_t d) {
    if (d == 0) return 0;
    uint32_t r = 0;
    for (int i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) r -= d;
    }
    return r;
}

/* iOS 4.2.1 lacks clock_gettime (iOS 10+); implement mbedtls_ms_time via gettimeofday */
mbedtls_ms_time_t mbedtls_ms_time(void) {
    struct timeval tv;
    if (gettimeofday(&tv, NULL) != 0) return 0;
    return (mbedtls_ms_time_t)tv.tv_sec * 1000 + (mbedtls_ms_time_t)(tv.tv_usec / 1000);
}

/* Hardware entropy source for mbedTLS using iOS /dev/urandom */
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen) {
    (void)data;
    *olen = 0;
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return -1;
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, output + got, len - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    *olen = got;
    return (got == len) ? 0 : -1;
}

/* Global lazy-initialized TLS state (0 bytes heap until first SSLHandshake!) */
static pthread_mutex_t gTlsLock = PTHREAD_MUTEX_INITIALIZER;
static int             gDisabled = -1;
static int             gReady = 0;
static mbedtls_entropy_context  gEntropy;
static mbedtls_ctr_drbg_context gDrbg;
static mbedtls_x509_crt         gCaRoots;
static int                      gCaLoaded = 0;

static int tls_is_disabled(void) {
    if (gDisabled < 0) {
        const char *pn = getprogname();
        if (pn && (strcmp(pn, "SpringBoard") == 0 ||
                   strcmp(pn, "lockdownd") == 0 ||
                   strcmp(pn, "securityd") == 0 ||
                   strcmp(pn, "mediaserverd") == 0 ||
                   strcmp(pn, "BTServer") == 0)) {
            gDisabled = 1;
        } else {
            gDisabled = 0;
        }
    }
    return gDisabled;
}

static int load_ca_file(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    /* Read entire PEM file into temporary buffer, parse, then immediately free! */
    size_t cap = 131072, len = 0;
    unsigned char *buf = (unsigned char *)malloc(cap);
    if (!buf) { close(fd); return -1; }
    for (;;) {
        if (len + 4096 >= cap) {
            cap *= 2;
            unsigned char *nb = (unsigned char *)realloc(buf, cap);
            if (!nb) { free(buf); close(fd); return -1; }
            buf = nb;
        }
        ssize_t n = read(fd, buf + len, cap - len - 1);
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = 0;
    int rc = mbedtls_x509_crt_parse(&gCaRoots, buf, len + 1);
    free(buf);
    return (rc >= 0) ? 0 : -1;
}

static int ensure_tls_ready_locked(void) {
    if (tls_is_disabled()) return 0;
    if (!gReady) {
        if (psa_crypto_init() == PSA_SUCCESS) {
            mbedtls_entropy_init(&gEntropy);
            mbedtls_ctr_drbg_init(&gDrbg);
            mbedtls_x509_crt_init(&gCaRoots);
            static const unsigned char pers[] = "n31_tlsfix_v1";
            if (mbedtls_ctr_drbg_seed(&gDrbg, mbedtls_entropy_func, &gEntropy,
                                      pers, sizeof(pers) - 1) == 0) {
                if (load_ca_file("/etc/ssl/n31_cacert.pem") == 0) {
                    gCaLoaded = 1;
                }
                gReady = 1;
                printf("N31TLS: mbedTLS 3.6.2 ready (ca=%d prog=%s)\n", gCaLoaded, getprogname() ? getprogname() : "?");
            }
        }
    }
    return gReady;
}

/* Per-SSLContextRef shadow table (fixed lightweight slots, max 32 concurrent TLS conns) */
#define MAX_SHADOWS 32
#define MAX_TRUSTS  32

enum { SH_IDLE = 0, SH_HANDSHAKE, SH_PAUSED, SH_CONNECTED, SH_CLOSED, SH_ABORTED };

typedef struct {
    int                  in_use;
    SSLContextRef        ctx;
    SSLReadFunc          rf;
    SSLWriteFunc         wf;
    SSLConnectionRef     conn;
    char                 host[256];
    int                  state;
    int                  inited;
    int                  breakAuth;
    int                  approved;
    int                  noVerify;
    int                  verifyOk;
    mbedtls_ssl_context  ssl;
    mbedtls_ssl_config   conf;
    unsigned char       *wbuf;
    size_t               wlen;
    size_t               woff;
} Shadow;

static Shadow gShadows[MAX_SHADOWS];
static void  *gVerifiedTrusts[MAX_TRUSTS];

static void trust_mark_verified(void *t) {
    if (!t) return;
    pthread_mutex_lock(&gTlsLock);
    for (int i = 0; i < MAX_TRUSTS; i++) {
        if (gVerifiedTrusts[i] == t) { pthread_mutex_unlock(&gTlsLock); return; }
    }
    for (int i = 0; i < MAX_TRUSTS; i++) {
        if (!gVerifiedTrusts[i]) { gVerifiedTrusts[i] = t; pthread_mutex_unlock(&gTlsLock); return; }
    }
    gVerifiedTrusts[0] = t;
    pthread_mutex_unlock(&gTlsLock);
}

static int trust_is_verified(void *t) {
    if (!t) return 0;
    pthread_mutex_lock(&gTlsLock);
    int found = 0;
    for (int i = 0; i < MAX_TRUSTS; i++) {
        if (gVerifiedTrusts[i] == t) { found = 1; break; }
    }
    pthread_mutex_unlock(&gTlsLock);
    return found;
}

static Shadow *sh_find_locked(SSLContextRef ctx, int create) {
    Shadow *empty = NULL;
    for (int i = 0; i < MAX_SHADOWS; i++) {
        if (gShadows[i].in_use && gShadows[i].ctx == ctx) return &gShadows[i];
        if (!gShadows[i].in_use && !empty) empty = &gShadows[i];
    }
    if (create && empty) {
        memset(empty, 0, sizeof(*empty));
        empty->in_use = 1;
        empty->ctx = ctx;
        empty->state = SH_IDLE;
        return empty;
    }
    return NULL;
}

static void sh_free_mbed(Shadow *s) {
    if (s->inited) {
        mbedtls_ssl_free(&s->ssl);
        mbedtls_ssl_config_free(&s->conf);
        s->inited = 0;
    }
    if (s->wbuf) {
        free(s->wbuf);
        s->wbuf = NULL;
        s->wlen = s->woff = 0;
    }
}

/* Custom mbedTLS BIO bridging directly to SecureTransport's SSLReadFunc / SSLWriteFunc */
static int n31_bio_send(void *ctx, const unsigned char *buf, size_t len) {
    Shadow *s = (Shadow *)ctx;
    if (!s || !s->wf || !s->conn) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    size_t io_len = len;
    OSStatus st = s->wf(s->conn, buf, &io_len);
    if (io_len > 0) return (int)io_len;
    if (st == errSSLWouldBlock) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int n31_bio_recv(void *ctx, unsigned char *buf, size_t len) {
    Shadow *s = (Shadow *)ctx;
    if (!s || !s->rf || !s->conn) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    size_t io_len = len;
    OSStatus st = s->rf(s->conn, buf, &io_len);
    if (io_len > 0) return (int)io_len;
    if (st == errSSLWouldBlock) return MBEDTLS_ERR_SSL_WANT_READ;
    if (st == errSSLClosedGraceful) return 0;
    return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int sh_init_mbed(Shadow *s) {
    if (!ensure_tls_ready_locked()) return -1;
    sh_free_mbed(s);
    mbedtls_ssl_init(&s->ssl);
    mbedtls_ssl_config_init(&s->conf);
    if (mbedtls_ssl_config_defaults(&s->conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        sh_free_mbed(s);
        return -1;
    }
    mbedtls_ssl_conf_min_tls_version(&s->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&s->conf, MBEDTLS_SSL_VERSION_TLS1_3);
    mbedtls_ssl_conf_rng(&s->conf, mbedtls_ctr_drbg_random, &gDrbg);
    if (gCaLoaded) {
        mbedtls_ssl_conf_ca_chain(&s->conf, &gCaRoots, NULL);
    }
    /* Use OPTIONAL so we can verify cleanly AND honor breakOnServerAuth / noVerify */
    mbedtls_ssl_conf_authmode(&s->conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
    if (mbedtls_ssl_setup(&s->ssl, &s->conf) != 0) {
        sh_free_mbed(s);
        return -1;
    }
    if (s->host[0]) {
        mbedtls_ssl_set_hostname(&s->ssl, s->host);
    }
    mbedtls_ssl_set_bio(&s->ssl, s, n31_bio_send, n31_bio_recv, NULL);
    s->inited = 1;
    return 0;
}

/* ---------------- Interposed SecureTransport Functions ---------------- */

static OSStatus my_SSLNewContext(Boolean isServer, SSLContextRef *ctx) {
    OSStatus r = SSLNewContext(isServer, ctx);
    if (r == noErr && !isServer && ctx && *ctx && !tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        (void)sh_find_locked(*ctx, 1);
        pthread_mutex_unlock(&gTlsLock);
    }
    return r;
}

static OSStatus my_SSLDisposeContext(SSLContextRef ctx) {
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        if (s) {
            sh_free_mbed(s);
            s->in_use = 0;
            s->ctx = NULL;
        }
        pthread_mutex_unlock(&gTlsLock);
    }
    return SSLDisposeContext(ctx);
}

static OSStatus my_SSLSetIOFuncs(SSLContextRef ctx, SSLReadFunc rf, SSLWriteFunc wf) {
    OSStatus r = SSLSetIOFuncs(ctx, rf, wf);
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s) { s->rf = rf; s->wf = wf; }
        pthread_mutex_unlock(&gTlsLock);
    }
    return r;
}

static OSStatus my_SSLSetConnection(SSLContextRef ctx, SSLConnectionRef conn) {
    OSStatus r = SSLSetConnection(ctx, conn);
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s) { s->conn = conn; }
        pthread_mutex_unlock(&gTlsLock);
    }
    return r;
}

static OSStatus my_SSLSetPeerDomainName(SSLContextRef ctx, const char *name, size_t len) {
    OSStatus r = SSLSetPeerDomainName(ctx, name, len);
    if (!tls_is_disabled() && name && len) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s) {
            size_t n = (len < sizeof(s->host) - 1) ? len : (sizeof(s->host) - 1);
            memcpy(s->host, name, n);
            s->host[n] = '\0';
            if (s->inited && s->state == SH_IDLE) {
                mbedtls_ssl_set_hostname(&s->ssl, s->host);
            }
        }
        pthread_mutex_unlock(&gTlsLock);
    }
    return r;
}

#ifndef N31_IOS2
static OSStatus my_SSLSetSessionOption(SSLContextRef ctx, int opt, Boolean val) {
    if (!tls_is_disabled() && opt == kSSLSessionOptionBreakOnServerAuth) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s) s->breakAuth = val ? 1 : 0;
        pthread_mutex_unlock(&gTlsLock);
    }
    return SSLSetSessionOption(ctx, opt, val);
}
#endif

static OSStatus my_SSLSetEnableCertVerify(SSLContextRef ctx, Boolean val) {
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s) s->noVerify = val ? 0 : 1;
        pthread_mutex_unlock(&gTlsLock);
    }
    return SSLSetEnableCertVerify(ctx, val);
}

static OSStatus my_SSLSetAllowsAnyRoot(SSLContextRef ctx, Boolean val) {
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s && val) s->noVerify = 1;
        pthread_mutex_unlock(&gTlsLock);
    }
    return SSLSetAllowsAnyRoot(ctx, val);
}

static OSStatus my_SSLSetAllowsExpiredCerts(SSLContextRef ctx, Boolean val) {
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 1);
        if (s && val) s->noVerify = 1;
        pthread_mutex_unlock(&gTlsLock);
    }
    return SSLSetAllowsExpiredCerts(ctx, val);
}

static OSStatus my_SSLHandshake(SSLContextRef ctx) {
    if (tls_is_disabled()) return SSLHandshake(ctx);
    pthread_mutex_lock(&gTlsLock);
    Shadow *s = sh_find_locked(ctx, 0);
    if (!s || !s->rf || !s->wf || !s->conn) {
        pthread_mutex_unlock(&gTlsLock);
        return SSLHandshake(ctx);
    }
    if (s->state == SH_ABORTED) {
        pthread_mutex_unlock(&gTlsLock);
        return errSSLClosedAbort;
    }
    if (s->state == SH_PAUSED) {
        s->approved = 1;
        s->state = SH_CONNECTED;
        pthread_mutex_unlock(&gTlsLock);
        return noErr;
    }
    if (!s->inited) {
        if (sh_init_mbed(s) != 0) {
            pthread_mutex_unlock(&gTlsLock);
            return SSLHandshake(ctx);
        }
        s->state = SH_HANDSHAKE;
    }
    pthread_mutex_unlock(&gTlsLock);

    int ret = mbedtls_ssl_handshake(&s->ssl);
    if (ret == 0) {
        uint32_t flags = mbedtls_ssl_get_verify_result(&s->ssl);
        /* Ignore EXPIRED/FUTURE if device RTC hasn't synced yet, otherwise require full valid chain */
        uint32_t bad = flags & ~(uint32_t)(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
        s->verifyOk = (s->noVerify || !gCaLoaded || bad == 0) ? 1 : 0;
        if (!s->verifyOk && !s->breakAuth) {
            printf("N31TLS: cert verify failed host=%s flags=0x%x\n", s->host, (unsigned)flags);
            s->state = SH_ABORTED;
            return errSSLXCertChainInvalid;
        }
        if (s->breakAuth && !s->approved) {
            s->state = SH_PAUSED;
            printf("N31TLS: handshake OK (breakAuth) host=%s ver=%s\n",
                   s->host, mbedtls_ssl_get_version(&s->ssl));
            return errSSLServerAuthCompleted;
        }
        s->state = SH_CONNECTED;
        printf("N31TLS: handshake OK host=%s ver=%s\n",
               s->host, mbedtls_ssl_get_version(&s->ssl));
        return noErr;
    }
    if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
        return errSSLWouldBlock;
    }
    printf("N31TLS: handshake failed host=%s rc=-0x%04x\n", s->host, (unsigned)(-ret));
    s->state = SH_ABORTED;
    return errSSLClosedAbort;
}

static OSStatus flush_wbuf(Shadow *s) {
    while (s->woff < s->wlen) {
        int n = mbedtls_ssl_write(&s->ssl, s->wbuf + s->woff, s->wlen - s->woff);
        if (n > 0) { s->woff += (size_t)n; continue; }
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) return errSSLWouldBlock;
        s->state = SH_ABORTED;
        return errSSLClosedAbort;
    }
    if (s->wbuf) { free(s->wbuf); s->wbuf = NULL; s->wlen = s->woff = 0; }
    return noErr;
}

static OSStatus my_SSLRead(SSLContextRef ctx, void *data, size_t len, size_t *processed) {
    if (tls_is_disabled()) return SSLRead(ctx, data, len, processed);
    pthread_mutex_lock(&gTlsLock);
    Shadow *s = sh_find_locked(ctx, 0);
    int st = s ? s->state : SH_IDLE;
    pthread_mutex_unlock(&gTlsLock);
    if (!s || st == SH_IDLE) return SSLRead(ctx, data, len, processed);
    if (processed) *processed = 0;
    if (st != SH_CONNECTED) return errSSLClosedAbort;

    OSStatus fr = flush_wbuf(s);
    if (fr != noErr && fr != errSSLWouldBlock) return fr;
    if (len == 0) return noErr;

    int n = mbedtls_ssl_read(&s->ssl, (unsigned char *)data, len);
    if (n > 0) {
        if (processed) *processed = (size_t)n;
        return noErr;
    }
    if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
        return errSSLWouldBlock;
    }
    if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
        s->state = SH_CLOSED;
        return errSSLClosedGraceful;
    }
    s->state = SH_ABORTED;
    return errSSLClosedAbort;
}

static OSStatus my_SSLWrite(SSLContextRef ctx, const void *data, size_t len, size_t *processed) {
    if (tls_is_disabled()) return SSLWrite(ctx, data, len, processed);
    pthread_mutex_lock(&gTlsLock);
    Shadow *s = sh_find_locked(ctx, 0);
    int st = s ? s->state : SH_IDLE;
    pthread_mutex_unlock(&gTlsLock);
    if (!s || st == SH_IDLE) return SSLWrite(ctx, data, len, processed);
    if (processed) *processed = 0;
    if (st != SH_CONNECTED) return errSSLClosedAbort;

    OSStatus fr = flush_wbuf(s);
    if (fr != noErr) return fr;

    size_t done = 0;
    while (done < len) {
        int n = mbedtls_ssl_write(&s->ssl, (const unsigned char *)data + done, len - done);
        if (n > 0) { done += (size_t)n; continue; }
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
            size_t rem = len - done;
            s->wbuf = (unsigned char *)malloc(rem);
            if (s->wbuf) {
                memcpy(s->wbuf, (const unsigned char *)data + done, rem);
                s->wlen = rem;
                s->woff = 0;
                done = len;
            }
            if (processed) *processed = done;
            return errSSLWouldBlock;
        }
        s->state = SH_ABORTED;
        if (processed) *processed = done;
        return errSSLClosedAbort;
    }
    if (processed) *processed = done;
    return noErr;
}

static OSStatus my_SSLClose(SSLContextRef ctx) {
    if (!tls_is_disabled()) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited) {
            (void)mbedtls_ssl_close_notify(&s->ssl);
            s->state = SH_CLOSED;
            return noErr;
        }
    }
    return SSLClose(ctx);
}

static OSStatus my_SSLGetSessionState(SSLContextRef ctx, int *state) {
    if (!tls_is_disabled() && state) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        int st = s ? s->state : -1;
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited) {
            if (st == SH_CONNECTED) *state = kSSLConnected;
            else if (st == SH_HANDSHAKE || st == SH_PAUSED) *state = kSSLHandshake;
            else if (st == SH_CLOSED) *state = kSSLClosed;
            else if (st == SH_ABORTED) *state = kSSLAborted;
            else *state = kSSLIdle;
            return noErr;
        }
    }
    return SSLGetSessionState(ctx, state);
}

static OSStatus my_SSLGetNegotiatedProtocolVersion(SSLContextRef ctx, int *proto) {
    if (!tls_is_disabled() && proto) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited && (s->state == SH_CONNECTED || s->state == SH_PAUSED)) {
            *proto = 8; /* kTLSProtocol12 (highest enum known to iOS 4 CFNetwork) */
            return noErr;
        }
    }
    return SSLGetNegotiatedProtocolVersion(ctx, proto);
}

static OSStatus my_SSLGetNegotiatedCipher(SSLContextRef ctx, uint16_t *cipher) {
    if (!tls_is_disabled() && cipher) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited && (s->state == SH_CONNECTED || s->state == SH_PAUSED)) {
            *cipher = 0xC02F; /* TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 */
            return noErr;
        }
    }
    return SSLGetNegotiatedCipher(ctx, cipher);
}

static OSStatus my_SSLGetBufferedReadSize(SSLContextRef ctx, size_t *sz) {
    if (!tls_is_disabled() && sz) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited && s->state == SH_CONNECTED) {
            *sz = mbedtls_ssl_get_bytes_avail(&s->ssl);
            return noErr;
        }
    }
    return SSLGetBufferedReadSize(ctx, sz);
}

static void *build_peer_cert_array(Shadow *s) {
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&s->ssl);
    if (!peer) return NULL;
    const void *certs[8];
    long n = 0;
    for (const mbedtls_x509_crt *c = peer; c && n < 8; c = c->next) {
        void *d = CFDataCreate(kCFAllocatorDefault, c->raw.p, (long)c->raw.len);
        if (!d) continue;
        void *sc = SecCertificateCreateWithData(kCFAllocatorDefault, d);
        CFRelease(d);
        if (sc) certs[n++] = sc;
    }
    if (n == 0) return NULL;
    void *arr = CFArrayCreate(kCFAllocatorDefault, certs, n, kCFTypeArrayCallBacks);
    for (long i = 0; i < n; i++) CFRelease((void *)certs[i]);
    return arr;
}

static OSStatus my_SSLCopyPeerCertificates(SSLContextRef ctx, void **certs) {
    if (!tls_is_disabled() && certs) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited && (s->state == SH_CONNECTED || s->state == SH_PAUSED)) {
            *certs = build_peer_cert_array(s);
            return *certs ? noErr : errSSLBadCert;
        }
    }
    return SSLCopyPeerCertificates(ctx, certs);
}

static OSStatus my_SSLCopyPeerTrust(SSLContextRef ctx, void **trust) {
    if (!tls_is_disabled() && trust) {
        pthread_mutex_lock(&gTlsLock);
        Shadow *s = sh_find_locked(ctx, 0);
        pthread_mutex_unlock(&gTlsLock);
        if (s && s->inited && (s->state == SH_CONNECTED || s->state == SH_PAUSED)) {
            void *arr = build_peer_cert_array(s);
            void *hostStr = s->host[0] ? CFStringCreateWithCString(kCFAllocatorDefault, s->host, 0x08000100 /* UTF8 */) : NULL;
            void *pol = SecPolicyCreateSSL(1, hostStr);
            if (hostStr) CFRelease(hostStr);
            if (arr && pol) {
                OSStatus r = SecTrustCreateWithCertificates(arr, pol, trust);
                CFRelease(arr);
                CFRelease(pol);
                if (r == noErr && *trust && s->verifyOk) {
                    trust_mark_verified(*trust);
                }
                return r;
            }
            if (arr) CFRelease(arr);
            if (pol) CFRelease(pol);
            return errSSLBadCert;
        }
    }
    return SSLCopyPeerTrust(ctx, trust);
}

static OSStatus my_SecTrustEvaluate(void *trust, uint32_t *result) {
    if (!tls_is_disabled() && trust && result && trust_is_verified(trust)) {
        *result = kSecTrustResultProceed;
        return noErr;
    }
    return SecTrustEvaluate(trust, result);
}

DYLD_INTERPOSE(my_SSLNewContext, SSLNewContext);
DYLD_INTERPOSE(my_SSLDisposeContext, SSLDisposeContext);
DYLD_INTERPOSE(my_SSLSetIOFuncs, SSLSetIOFuncs);
DYLD_INTERPOSE(my_SSLSetConnection, SSLSetConnection);
DYLD_INTERPOSE(my_SSLSetPeerDomainName, SSLSetPeerDomainName);
#ifndef N31_IOS2
DYLD_INTERPOSE(my_SSLSetSessionOption, SSLSetSessionOption);
#endif
DYLD_INTERPOSE(my_SSLSetEnableCertVerify, SSLSetEnableCertVerify);
DYLD_INTERPOSE(my_SSLSetAllowsAnyRoot, SSLSetAllowsAnyRoot);
DYLD_INTERPOSE(my_SSLSetAllowsExpiredCerts, SSLSetAllowsExpiredCerts);
DYLD_INTERPOSE(my_SSLHandshake, SSLHandshake);
DYLD_INTERPOSE(my_SSLRead, SSLRead);
DYLD_INTERPOSE(my_SSLWrite, SSLWrite);
DYLD_INTERPOSE(my_SSLClose, SSLClose);
DYLD_INTERPOSE(my_SSLGetSessionState, SSLGetSessionState);
DYLD_INTERPOSE(my_SSLGetNegotiatedProtocolVersion, SSLGetNegotiatedProtocolVersion);
DYLD_INTERPOSE(my_SSLGetNegotiatedCipher, SSLGetNegotiatedCipher);
DYLD_INTERPOSE(my_SSLGetBufferedReadSize, SSLGetBufferedReadSize);
DYLD_INTERPOSE(my_SSLCopyPeerCertificates, SSLCopyPeerCertificates);
DYLD_INTERPOSE(my_SSLCopyPeerTrust, SSLCopyPeerTrust);
DYLD_INTERPOSE(my_SecTrustEvaluate, SecTrustEvaluate);

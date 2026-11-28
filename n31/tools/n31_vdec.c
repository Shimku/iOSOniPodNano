/*
 * n31_vdec.c -> /usr/lib/libn31vdec.dylib (loaded into mediaserverd)
 *
 * Software H.264 for the stock iOS 3 video player on N31.
 *
 * The iPod touch 2G H.264 plugin (/System/Library/VideoDecoders/H264M2.videodecoder)
 * registers itself only when the IOKit service "AppleM2H264MPDDriver" exists, and then
 * hands every frame to that driver. N31 has no such hardware driver, so iOS 3 finds no
 * H.264 decoder: movies play their sound over a black screen.
 *
 * This library answers the plugin's IOKit calls itself and decodes in software with
 * h264bsd (Android's baseline decoder, Apache-2.0, fetched at build time by
 * build_h264bsd.sh). Only the plugin's own imports are rebound, in memory, so nothing
 * else in mediaserverd is touched and the kernel is unchanged.
 *
 * Plugin <-> driver protocol, read from the plugin's machine code:
 *   scalar 0 = open, scalar 1 = close
 *   struct 2 = session, 0x34 bytes in:
 *       +0x04 height in MBs, +0x08 width in MBs, +0x0c NAL length size,
 *       +0x1c/+0x20 stream buffer CoreSurface IDs, +0x24/+0x28 their sizes
 *       (SPS/PPS arrive pre-parsed, so the raw avcC is taken from the format
 *        description instead, see h_FigFormatDescriptionGetExtension)
 *   struct 3 = decode, 0x2c bytes in / 0x48 bytes out:
 *       in  +0x00 CVPixelBufferRef to fill ('420v'), +0x0c stream buffer index,
 *           +0x10 sample length, +0x14 "new stream buffer" flag, +0x18 its ID
 *       out +0x00 byte: 1 = no picture this time, +0x04..+0x40 up to 16 pixel
 *           buffers the driver no longer needs, +0x44 status (0 = ok)
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>
#include "string.h"
#include "stdlib.h"
#include "h264bsd_decoder.h"

/* ---- minimal Darwin / CF / IOKit declarations (no SDK needed) ---- */
typedef int kern_return_t;
typedef unsigned int mach_port_t;
typedef mach_port_t io_object_t;
typedef const void *CFTypeRef;
typedef unsigned long CFTypeID;
typedef long CFIndex;

#define RTLD_DEFAULT ((void *)-2)
void *dlsym(void *handle, const char *symbol);

struct mach_header { uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags; };
struct load_command { uint32_t cmd, cmdsize; };
struct segment_command {
    uint32_t cmd, cmdsize; char segname[16];
    uint32_t vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, flags;
};
struct section {
    char sectname[16], segname[16];
    uint32_t addr, size, offset, align, reloff, nreloc, flags, reserved1, reserved2;
};
struct symtab_command { uint32_t cmd, cmdsize, symoff, nsyms, stroff, strsize; };
struct dysymtab_command {
    uint32_t cmd, cmdsize, ilocalsym, nlocalsym, iextdefsym, nextdefsym, iundefsym, nundefsym,
             tocoff, ntoc, modtaboff, nmodtab, extrefsymoff, nextrefsyms,
             indirectsymoff, nindirectsyms, extreloff, nextrel, locreloff, nlocrel;
};
struct nlist { uint32_t n_strx; uint8_t n_type, n_sect; int16_t n_desc; uint32_t n_value; };
#define LC_SEGMENT 0x1
#define LC_SYMTAB 0x2
#define LC_DYSYMTAB 0xb
#define S_NON_LAZY_SYMBOL_POINTERS 0x6
#define S_LAZY_SYMBOL_POINTERS 0x7
#define INDIRECT_SYMBOL_LOCAL 0x80000000u
#define INDIRECT_SYMBOL_ABS 0x40000000u

/* ---- resolved at load time ---- */
static void (*p_syslog)(int, const char *, ...);
static void *(*r_IOServiceMatching)(const char *);
static io_object_t (*r_IOServiceGetMatchingService)(mach_port_t, const void *);
static kern_return_t (*r_IOServiceGetMatchingServices)(mach_port_t, const void *, io_object_t *);
static io_object_t (*r_IOIteratorNext)(io_object_t);
static kern_return_t (*r_IOObjectRelease)(io_object_t);
static kern_return_t (*r_IOServiceOpen)(io_object_t, mach_port_t, uint32_t, io_object_t *);
static kern_return_t (*r_IOServiceClose)(io_object_t);
static kern_return_t (*r_IOConnectCallScalarMethod)(io_object_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
static kern_return_t (*r_IOConnectCallStructMethod)(io_object_t, uint32_t, const void *, size_t, void *, size_t *);
static CFTypeRef (*r_FigFormatDescriptionGetExtension)(CFTypeRef, CFTypeRef);

static CFTypeID (*p_CFGetTypeID)(CFTypeRef);
static CFTypeID (*p_CFDictionaryGetTypeID)(void);
static CFTypeID (*p_CFDataGetTypeID)(void);
static CFTypeRef (*p_CFDictionaryGetValue)(CFTypeRef, CFTypeRef);
static CFTypeRef (*p_CFStringCreateWithCString)(CFTypeRef, const char *, uint32_t);
static const uint8_t *(*p_CFDataGetBytePtr)(CFTypeRef);
static CFIndex (*p_CFDataGetLength)(CFTypeRef);
static int32_t (*p_CVPixelBufferLockBaseAddress)(CFTypeRef, uint64_t);
static int32_t (*p_CVPixelBufferUnlockBaseAddress)(CFTypeRef, uint64_t);
static void *(*p_CVPixelBufferGetBaseAddressOfPlane)(CFTypeRef, size_t);
static size_t (*p_CVPixelBufferGetBytesPerRowOfPlane)(CFTypeRef, size_t);
static size_t (*p_CVPixelBufferGetWidthOfPlane)(CFTypeRef, size_t);
static size_t (*p_CVPixelBufferGetHeightOfPlane)(CFTypeRef, size_t);
static CFTypeRef (*p_CoreSurfaceBufferLookup)(uint32_t);
static CFTypeRef (*p_CVPixelBufferGetCoreSurfaceBuffer)(CFTypeRef);
static size_t (*p_CoreSurfaceBufferGetBytesPerRow)(CFTypeRef);
static size_t (*p_CoreSurfaceBufferGetAllocSize)(CFTypeRef);
static void n31_yuv_layout(size_t w, size_t h, size_t row, size_t alloc, size_t *ystride, size_t *uvoff);
static void *(*p_CoreSurfaceBufferGetBaseAddress)(CFTypeRef);
static CFTypeRef (*r_CoreSurfaceBufferCreate)(CFTypeRef);
static int32_t (*r_CoreSurfaceBufferLock)(CFTypeRef, uint32_t);
static int32_t (*r_CoreSurfaceBufferUnlock)(CFTypeRef);
static void *(*r_CoreSurfaceBufferGetBaseAddress)(CFTypeRef);
static uint32_t (*r_CoreSurfaceBufferGetID)(CFTypeRef);
static const CFTypeRef *p_kCoreSurfaceBufferPixelFormat, *p_kCoreSurfaceBufferAllocSize;
static int (*p_CFNumberGetValue)(CFTypeRef, CFIndex, void *);
static CFTypeRef (*p_CFDataCreateMutable)(CFTypeRef, CFIndex);
static void (*p_CFDataSetLength)(CFTypeRef, CFIndex);
static uint8_t *(*p_CFDataGetMutableBytePtr)(CFTypeRef);
static uint32_t (*p_dyld_image_count)(void);
static const struct mach_header *(*p_dyld_get_image_header)(uint32_t);
static const char *(*p_dyld_get_image_name)(uint32_t);
static void (*p_dyld_register_func_for_add_image)(void (*)(const struct mach_header *, intptr_t));

/* armv6 has no divide instruction. clang emits calls to these helpers, which iOS 3 keeps
 * in libgcc_s rather than libSystem, so this library carries its own private copies. */
__attribute__((visibility("hidden"))) unsigned __udivsi3(unsigned n, unsigned d)
{
    unsigned q = 0, bit = 1;
    if (!d)
        return 0;
    while (d < n && !(d & 0x80000000u)) {
        d <<= 1;
        bit <<= 1;
    }
    while (bit) {
        if (n >= d) {
            n -= d;
            q |= bit;
        }
        d >>= 1;
        bit >>= 1;
    }
    return q;
}

__attribute__((visibility("hidden"))) unsigned __umodsi3(unsigned n, unsigned d)
{
    return n - __udivsi3(n, d) * d;
}

#define LOG(...) do { if (p_syslog) p_syslog(5, __VA_ARGS__); } while (0)

/* ---- fake IOKit objects (only ever seen by the H.264 plugin) ---- */
static int g_fake_dict;
#define FAKE_DICT ((void *)&g_fake_dict)
#define FAKE_SVC  0x4E33F001u
#define FAKE_ITER 0x4E33F002u
#define FAKE_CONN 0x4E33F003u
#define DRIVER_NAME "AppleM2H264MPDDriver"

/* ---- decoder state ---- */
static storage_t *g_dec;
static uint8_t g_avcc[1024];
static uint32_t g_avcc_len;
static uint32_t g_nal_len = 4;
static uint32_t g_sb_id[2];
static uint32_t g_frames, g_errors, g_pic_id;
static struct { uint32_t id; uint8_t *base; } g_sb_cache[8];

/* The N31 kernel's CoreSurface root refuses the plugin's plain-memory 'h264' stream
 * buffers (kIOReturnUnsupported), so those become CFMutableData objects instead. They
 * are only ever read by this library, and the plugin's own CFRelease frees them. */
static struct { CFTypeRef obj; uint8_t *base; uint32_t id; } g_fake_sb[8];
static uint32_t g_fake_sb_next;

static int fake_sb_index(CFTypeRef obj)
{
    unsigned i;
    for (i = 0; i < 8; i++)
        if (obj && g_fake_sb[i].obj == obj)
            return i;
    return -1;
}

static uint8_t *stream_buffer(uint32_t id)
{
    unsigned i;
    for (i = 0; i < 8; i++)
        if (g_fake_sb[i].obj && g_fake_sb[i].id == id)
            return g_fake_sb[i].base;
    for (i = 0; i < 8; i++)
        if (g_sb_cache[i].id == id && g_sb_cache[i].base)
            return g_sb_cache[i].base;
    CFTypeRef sb = p_CoreSurfaceBufferLookup ? p_CoreSurfaceBufferLookup(id) : 0;
    uint8_t *base = sb && p_CoreSurfaceBufferGetBaseAddress ? p_CoreSurfaceBufferGetBaseAddress(sb) : 0;
    if (base) {  /* keep the lookup reference: the plugin keeps these buffers for the session */
        for (i = 0; i < 8; i++)
            if (!g_sb_cache[i].base) { g_sb_cache[i].id = id; g_sb_cache[i].base = base; break; }
        if (i == 8) { g_sb_cache[0].id = id; g_sb_cache[0].base = base; }
    }
    return base;
}

/* Feed one NAL unit; returns 1 if a picture finished. */
static int feed_nal(uint8_t *p, uint32_t n)
{
    int pic = 0, guard = 8;
    while (n && guard--) {
        u32 used = 0;
        u32 r = h264bsdDecode(g_dec, p, n, g_pic_id, &used);
        if (r == H264BSD_PIC_RDY)
            pic = 1;
        else if (r == H264BSD_ERROR || r == H264BSD_PARAM_SET_ERROR || r == H264BSD_MEMALLOC_ERROR) {
            if (g_errors++ < 8)
                LOG("n31vdec: h264bsd error %u on NAL type %u (%u bytes)", r, p[0] & 0x1f, n);
            break;
        }
        if (used > n)
            used = n;
        if (!used && r != H264BSD_HDRS_RDY && r != H264BSD_PIC_RDY)
            break;
        p += used;
        n -= used;
    }
    return pic;
}

static void feed_avcc(void)
{
    const uint8_t *a = g_avcc, *end = g_avcc + g_avcc_len;
    unsigned i, cnt;
    if (g_avcc_len < 7)
        return;
    g_nal_len = (a[4] & 3) + 1;
    cnt = a[5] & 0x1f;
    a += 6;
    for (int pass = 0; pass < 2; pass++) {
        for (i = 0; i < cnt && a + 2 <= end; i++) {
            uint32_t l = (a[0] << 8) | a[1];
            a += 2;
            if (a + l > end)
                return;
            static uint8_t tmp[512];  /* h264bsd may rewrite emulation bytes in place */
            if (l && l <= sizeof(tmp)) {
                memcpy(tmp, a, l);
                feed_nal(tmp, l);
            }
            a += l;
        }
        if (pass == 0) {
            if (a >= end)
                return;
            cnt = *a++;
        }
    }
}

static void start_session(const uint32_t *s)
{
    if (g_dec) {
        h264bsdShutdown(g_dec);
        h264bsdFree(g_dec);
    }
    g_dec = h264bsdAlloc();
    if (!g_dec || h264bsdInit(g_dec, 1) != 0) {
        LOG("n31vdec: decoder init failed");
        return;
    }
    g_nal_len = s[3] >= 1 && s[3] <= 4 ? s[3] : 4;
    g_sb_id[0] = s[7];
    g_sb_id[1] = s[8];
    g_frames = g_errors = 0;
    feed_avcc();
    LOG("n31vdec: session %ux%u MBs, NAL length %u, avcC %u bytes, stream buffers %u/%u",
        s[2], s[1], g_nal_len, g_avcc_len, s[7], s[8]);
}

static void copy_picture(CFTypeRef pb, const uint8_t *img)
{
    uint32_t w = h264bsdPicWidth(g_dec) * 16, h = h264bsdPicHeight(g_dec) * 16;
    if (!pb || !p_CVPixelBufferLockBaseAddress || p_CVPixelBufferLockBaseAddress(pb, 0))
        return;
    uint8_t *y = p_CVPixelBufferGetBaseAddressOfPlane(pb, 0);
    uint8_t *uv = p_CVPixelBufferGetBaseAddressOfPlane(pb, 1);
    size_t ys = p_CVPixelBufferGetBytesPerRowOfPlane(pb, 0), uvs = p_CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
    size_t yw = p_CVPixelBufferGetWidthOfPlane(pb, 0), yh = p_CVPixelBufferGetHeightOfPlane(pb, 0);
    size_t cw = p_CVPixelBufferGetWidthOfPlane(pb, 1), ch = p_CVPixelBufferGetHeightOfPlane(pb, 1);
    if (!uv && p_CVPixelBufferGetCoreSurfaceBuffer) {
        /* N31's CoreSurface root gives '420v' a single plane: put CbCr after the luma
         * (n31_yuv_layout), where the software scaler in SpringBoard looks for it */
        CFTypeRef cs = p_CVPixelBufferGetCoreSurfaceBuffer(pb);
        uint8_t *base = cs ? p_CoreSurfaceBufferGetBaseAddress(cs) : 0;
        size_t row = cs && p_CoreSurfaceBufferGetBytesPerRow ? p_CoreSurfaceBufferGetBytesPerRow(cs) : 0;
        size_t alloc = cs && p_CoreSurfaceBufferGetAllocSize ? p_CoreSurfaceBufferGetAllocSize(cs) : 0;
        size_t ystride, uvoff;
        if (base && row && alloc && yw && yh) {
            n31_yuv_layout(yw, yh, row, alloc, &ystride, &uvoff);
            if (uvoff + ystride * ((yh + 1) / 2) <= alloc) {
                y = base;
                ys = uvs = ystride;
                uv = base + uvoff;
                cw = yw / 2;
                ch = (yh + 1) / 2;
            }
        }
        if (g_frames < 1)
            LOG("n31vdec: single-plane '420v' %ux%u row %u alloc %u: luma stride %u, CbCr at %u",
                (unsigned)yw, (unsigned)yh, (unsigned)row, (unsigned)alloc, (unsigned)ys,
                (unsigned)(uv ? uv - y : 0));
    }
    if (y && uv) {
        const uint8_t *sy = img, *su = img + w * h, *sv = su + (w / 2) * (h / 2);
        size_t cols = yw < w ? yw : w, rows = yh < h ? yh : h, r, c;
        for (r = 0; r < rows; r++)
            memcpy(y + r * ys, sy + r * w, cols);
        cols = cw < w / 2 ? cw : w / 2;
        rows = ch < h / 2 ? ch : h / 2;
        for (r = 0; r < rows; r++) {
            uint8_t *d = uv + r * uvs;
            const uint8_t *u = su + r * (w / 2), *v = sv + r * (w / 2);
            for (c = 0; c < cols; c++) {
                d[2 * c] = u[c];
                d[2 * c + 1] = v[c];
            }
        }
    } else if (g_errors++ < 8) {
        LOG("n31vdec: pixel buffer has no planes (%p %p, row %u, %ux%u)", y, uv, (unsigned)ys,
            (unsigned)yw, (unsigned)yh);
    }
    p_CVPixelBufferUnlockBaseAddress(pb, 0);
}

static void decode_frame(const uint32_t *in, uint8_t *out, size_t out_size)
{
    CFTypeRef pb = (CFTypeRef)(uintptr_t)in[0];
    uint32_t idx = in[3] & 1, len = in[4];
    uint8_t *data, *last = 0;
    int pics = 0;

    memset(out, 0, out_size);
    out[0] = 1;  /* no picture unless one is decoded below */
    if (out_size >= 8)
        ((uint32_t *)out)[1] = in[0];  /* the plugin may drop its hold on this buffer */
    if (in[5])
        g_sb_id[idx] = in[6];
    if (!g_dec)
        return;
    data = stream_buffer(g_sb_id[idx]);
    if (!data) {
        if (g_errors++ < 8)
            LOG("n31vdec: stream buffer %u not found", g_sb_id[idx]);
        return;
    }
    g_pic_id++;
    while (len > g_nal_len) {
        uint32_t n = 0, i;
        for (i = 0; i < g_nal_len; i++)
            n = (n << 8) | data[i];
        data += g_nal_len;
        len -= g_nal_len;
        if (n > len)
            n = len;
        if (n)
            pics += feed_nal(data, n);
        data += n;
        len -= n;
    }
    if (pics) {
        u32 id, idr, err;
        uint8_t *img;
        while ((img = h264bsdNextOutputPicture(g_dec, &id, &idr, &err)))
            last = img;
    }
    if (last) {
        copy_picture(pb, last);
        out[0] = 0;
        if ((++g_frames % 48) == 1)
            LOG("n31vdec: frame %u decoded (%ux%u)", g_frames,
                h264bsdPicWidth(g_dec) * 16, h264bsdPicHeight(g_dec) * 16);
    }
}

/* ---- hooks ---- */
static void *h_IOServiceMatching(const char *name)
{
    if (name && !strcmp(name, DRIVER_NAME))
        return FAKE_DICT;
    return r_IOServiceMatching(name);
}

static io_object_t h_IOServiceGetMatchingService(mach_port_t m, const void *d)
{
    return d == FAKE_DICT ? FAKE_SVC : r_IOServiceGetMatchingService(m, d);
}

static kern_return_t h_IOServiceGetMatchingServices(mach_port_t m, const void *d, io_object_t *it)
{
    if (d != FAKE_DICT)
        return r_IOServiceGetMatchingServices(m, d, it);
    *it = FAKE_ITER;
    return 0;
}

static io_object_t h_IOIteratorNext(io_object_t it)
{
    return it == FAKE_ITER ? FAKE_SVC : r_IOIteratorNext(it);
}

static kern_return_t h_IOObjectRelease(io_object_t o)
{
    if (o == FAKE_SVC || o == FAKE_ITER || o == FAKE_CONN)
        return 0;
    return r_IOObjectRelease(o);
}

static kern_return_t h_IOServiceOpen(io_object_t s, mach_port_t task, uint32_t type, io_object_t *c)
{
    if (s != FAKE_SVC)
        return r_IOServiceOpen(s, task, type, c);
    *c = FAKE_CONN;
    LOG("n31vdec: software H.264 decoder opened");
    return 0;
}

static kern_return_t h_IOServiceClose(io_object_t c)
{
    return c == FAKE_CONN ? 0 : r_IOServiceClose(c);
}

static kern_return_t h_IOConnectCallScalarMethod(io_object_t c, uint32_t sel, const uint64_t *in, uint32_t inc,
                                                 uint64_t *out, uint32_t *outc)
{
    if (c != FAKE_CONN)
        return r_IOConnectCallScalarMethod(c, sel, in, inc, out, outc);
    if (sel == 1 && g_dec) {
        LOG("n31vdec: closed after %u frames", g_frames);
        h264bsdShutdown(g_dec);
        h264bsdFree(g_dec);
        g_dec = 0;
    }
    return 0;
}

static kern_return_t h_IOConnectCallStructMethod(io_object_t c, uint32_t sel, const void *in, size_t ins,
                                                 void *out, size_t *outs)
{
    if (c != FAKE_CONN)
        return r_IOConnectCallStructMethod(c, sel, in, ins, out, outs);
    if (sel == 2 && in && ins >= 0x2c)
        start_session(in);
    else if (sel == 3 && in && ins >= 0x1c && out && outs && *outs >= 0x48)
        decode_frame(in, out, *outs);
    return 0;
}

static CFTypeRef h_FigFormatDescriptionGetExtension(CFTypeRef desc, CFTypeRef key)
{
    static CFTypeRef avcc_key;
    CFTypeRef r = r_FigFormatDescriptionGetExtension(desc, key);
    if (!r || !p_CFGetTypeID || p_CFGetTypeID(r) != p_CFDictionaryGetTypeID())
        return r;
    if (!avcc_key)
        avcc_key = p_CFStringCreateWithCString(0, "avcC", 0x08000100u);
    CFTypeRef v = avcc_key ? p_CFDictionaryGetValue(r, avcc_key) : 0;
    if (v && p_CFGetTypeID(v) == p_CFDataGetTypeID()) {
        CFIndex n = p_CFDataGetLength(v);
        if (n > 0 && (size_t)n <= sizeof(g_avcc)) {
            memcpy(g_avcc, p_CFDataGetBytePtr(v), n);
            g_avcc_len = n;
        }
    }
    return r;
}

static CFTypeRef h_CoreSurfaceBufferCreate(CFTypeRef props)
{
    CFTypeRef r = r_CoreSurfaceBufferCreate(props);
    int32_t pf = 0, size = 0;
    if (r || !props || !p_kCoreSurfaceBufferPixelFormat || !p_kCoreSurfaceBufferAllocSize)
        return r;
    CFTypeRef v = p_CFDictionaryGetValue(props, *p_kCoreSurfaceBufferPixelFormat);
    if (v)
        p_CFNumberGetValue(v, 3 /* kCFNumberSInt32Type */, &pf);
    v = p_CFDictionaryGetValue(props, *p_kCoreSurfaceBufferAllocSize);
    if (v)
        p_CFNumberGetValue(v, 3, &size);
    if (pf != 0x68323634 /* 'h264' */ || size <= 0 || size > (8 << 20))
        return r;
    r = p_CFDataCreateMutable(0, 0);
    if (!r)
        return r;
    p_CFDataSetLength(r, size);
    int i = fake_sb_index(r);
    if (i < 0)
        i = g_fake_sb_next++ & 7;
    g_fake_sb[i].obj = r;
    g_fake_sb[i].base = p_CFDataGetMutableBytePtr(r);
    g_fake_sb[i].id = 0x4E330100u + (g_fake_sb_next & 0xff);
    LOG("n31vdec: stream buffer %u (%d bytes) in process memory", g_fake_sb[i].id, size);
    return r;
}

static int32_t h_CoreSurfaceBufferLock(CFTypeRef b, uint32_t f)
{
    return fake_sb_index(b) >= 0 ? 0 : r_CoreSurfaceBufferLock(b, f);
}

static int32_t h_CoreSurfaceBufferUnlock(CFTypeRef b)
{
    return fake_sb_index(b) >= 0 ? 0 : r_CoreSurfaceBufferUnlock(b);
}

static void *h_CoreSurfaceBufferGetBaseAddress(CFTypeRef b)
{
    int i = fake_sb_index(b);
    return i >= 0 ? g_fake_sb[i].base : r_CoreSurfaceBufferGetBaseAddress(b);
}

static uint32_t h_CoreSurfaceBufferGetID(CFTypeRef b)
{
    int i = fake_sb_index(b);
    return i >= 0 ? g_fake_sb[i].id : r_CoreSurfaceBufferGetID(b);
}

/* ---- software stand-in for the M2 scaler, for CoreAnimation in SpringBoard ----
 *
 * CoreAnimation's window server shows a movie by asking the M2 scaler/colour converter
 * (IOSurfaceAcceleratorTransferSurfaceWithSwap) to copy each '420v' frame into an RGB
 * layer surface. N31 has no such engine, so IOSurfaceAcceleratorCreate fails and the
 * video layer stays black. Inside QuartzCore only, a failed create is replaced by a
 * software accelerator that converts and scales with the CPU.
 *
 * N31's CoreSurface root gives '420v' buffers a single plane, so the decoder above stores
 * the CbCr plane after the luma plane (n31_yuv_layout) and this reader uses the same rule.
 */
typedef uintptr_t W;
static int32_t (*r_IOSurfaceAcceleratorCreate)(W, W, W *);
static int32_t (*r_IOSurfaceAcceleratorTransferSurfaceWithSwap)(W, W, W, W, W, W, W, W, W, W);
static uint32_t (*p_IOSurfaceGetPixelFormat)(W);
static size_t (*p_IOSurfaceGetWidth)(W), (*p_IOSurfaceGetHeight)(W), (*p_IOSurfaceGetBytesPerRow)(W);
static size_t (*p_IOSurfaceGetBytesPerElement)(W), (*p_IOSurfaceGetAllocSize)(W);
static void *(*p_IOSurfaceGetBaseAddress)(W);
static int32_t (*p_IOSurfaceLock)(W, uint32_t, uint32_t *), (*p_IOSurfaceUnlock)(W, uint32_t, uint32_t *);
static CFIndex (*p_CFDictionaryGetCount)(CFTypeRef);
static void (*p_CFDictionaryGetKeysAndValues)(CFTypeRef, const void **, const void **);
static int g_fake_accel;
static uint32_t g_qc_frames;

static void n31_yuv_layout(size_t w, size_t h, size_t row, size_t alloc, size_t *ystride, size_t *uvoff)
{
    if (alloc >= row * h + row * ((h + 1) / 2)) {
        *ystride = row;               /* plain NV12 with the surface's own row length */
        *uvoff = row * h;
    } else {
        *ystride = w;                 /* tight: luma rows of w bytes, CbCr right after */
        *uvoff = w * h;
    }
}

static int32_t h_IOSurfaceAcceleratorCreate(W alloc, W type, W *out)
{
    int32_t r = r_IOSurfaceAcceleratorCreate(alloc, type, out);
    if (r && out) {
        *out = (W)&g_fake_accel;
        LOG("n31vdec: no hardware scaler (%x), CoreAnimation gets the software one", r);
        r = 0;
    }
    return r;
}

static inline uint8_t clamp8(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static int32_t soft_transfer(W src, W dst, uint32_t transform)
{
    uint32_t sf = p_IOSurfaceGetPixelFormat(src);
    size_t sw = p_IOSurfaceGetWidth(src), sh = p_IOSurfaceGetHeight(src);
    size_t dw = p_IOSurfaceGetWidth(dst), dh = p_IOSurfaceGetHeight(dst);
    size_t drow = p_IOSurfaceGetBytesPerRow(dst), dbpe = p_IOSurfaceGetBytesPerElement(dst);
    size_t ys, uvoff, x, y;
    static int32_t xmap[2048];
    int rot = transform & 4, fh = transform & 1, fv = transform & 2;

    if ((sf != 0x34323076 && sf != 0x34323066) || !sw || !sh || !dw || !dh || dw > 2048 ||
        (dbpe != 2 && dbpe != 4))
        return 0xe00002c7;  /* kIOReturnUnsupported */
    p_IOSurfaceLock(src, 1, 0);
    p_IOSurfaceLock(dst, 0, 0);
    const uint8_t *sb = p_IOSurfaceGetBaseAddress(src);
    uint8_t *db = p_IOSurfaceGetBaseAddress(dst);
    n31_yuv_layout(sw, sh, p_IOSurfaceGetBytesPerRow(src), p_IOSurfaceGetAllocSize(src), &ys, &uvoff);
    size_t tw = rot ? sh : sw, th = rot ? sw : sh;  /* source size after rotation */
    for (x = 0; x < dw; x++)
        xmap[x] = (int32_t)(x * tw / dw);
    for (y = 0; y < dh && sb && db; y++) {
        size_t ty = y * th / dh;
        uint8_t *d = db + y * drow;
        for (x = 0; x < dw; x++) {
            size_t tx = xmap[x], u, v;
            if (rot) {             /* undo a 90 degree clockwise turn */
                u = ty;
                v = sh - 1 - tx;
            } else {
                u = tx;
                v = ty;
            }
            if (fh)
                u = sw - 1 - u;
            if (fv)
                v = sh - 1 - v;
            int c = 298 * (sb[v * ys + u] - 16);
            const uint8_t *uv = sb + uvoff + (v >> 1) * ys + (u & ~(size_t)1);
            int cb = uv[0] - 128, cr = uv[1] - 128;
            int r = clamp8((c + 409 * cr + 128) >> 8);
            int g = clamp8((c - 100 * cb - 208 * cr + 128) >> 8);
            int b = clamp8((c + 516 * cb + 128) >> 8);
            if (dbpe == 4) {
                d[4 * x] = b;
                d[4 * x + 1] = g;
                d[4 * x + 2] = r;
                d[4 * x + 3] = 255;
            } else {
                ((uint16_t *)d)[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            }
        }
    }
    p_IOSurfaceUnlock(dst, 0, 0);
    p_IOSurfaceUnlock(src, 1, 0);
    if (g_qc_frames++ == 0)
        LOG("n31vdec: software scaler: %ux%u -> %ux%u (%u bytes/pixel, transform %u)",
            (unsigned)sw, (unsigned)sh, (unsigned)dw, (unsigned)dh, (unsigned)dbpe, transform);
    return 0;
}

/* CoreAnimation on M2 devices moves a full-screen movie onto its own display layer
 * ("detached layer"). The N31 framebuffer shows one layer only, so the movie must stay
 * in the normal composited scene. M2Display's constructor turns detaching off when the
 * framebuffer service has a property named "K48" (M2Display::detachable_layer_p then
 * returns false), so report one. */
static CFTypeRef (*r_IORegistryEntryCreateCFProperty)(io_object_t, CFTypeRef, CFTypeRef, uint32_t);
static int (*p_CFEqual)(CFTypeRef, CFTypeRef);

static CFTypeRef h_IORegistryEntryCreateCFProperty(io_object_t e, CFTypeRef key, CFTypeRef alloc, uint32_t opt)
{
    static CFTypeRef k48;
    CFTypeRef r = r_IORegistryEntryCreateCFProperty(e, key, alloc, opt);
    if (!r && key && p_CFEqual) {
        if (!k48)
            k48 = p_CFStringCreateWithCString(0, "K48", 0x08000100u);
        if (k48 && p_CFEqual(key, k48)) {
            LOG("n31vdec: movies stay in the composited scene (no detached display layer)");
            r = p_CFStringCreateWithCString(0, "N31", 0x08000100u);
        }
    }
    return r;
}

static int32_t h_IOSurfaceAcceleratorTransferSurfaceWithSwap(W accel, W src, W dst, W dict, W a4, W a5, W a6,
                                                             W a7, W a8, W a9)
{
    if (accel != (W)&g_fake_accel)
        return r_IOSurfaceAcceleratorTransferSurfaceWithSwap(accel, src, dst, dict, a4, a5, a6, a7, a8, a9);
    uint32_t transform = 0;
    if (dict && p_CFDictionaryGetCount((CFTypeRef)dict) == 1) {
        const void *k, *v;
        p_CFDictionaryGetKeysAndValues((CFTypeRef)dict, &k, &v);
        if (v)
            p_CFNumberGetValue(v, 3, &transform);
    }
    return soft_transfer(src, dst, transform);
}
/* ---- rebinding of the plugin's imports ---- */
/* where: 1 = the H.264 plugin (mediaserverd), 2 = QuartzCore (SpringBoard) */
static const struct { const char *name; void *hook; void **orig; unsigned where; } g_hooks[] = {
    { "_IOServiceMatching", h_IOServiceMatching, (void **)&r_IOServiceMatching, 1 },
    { "_IOServiceGetMatchingService", h_IOServiceGetMatchingService, (void **)&r_IOServiceGetMatchingService, 1 },
    { "_IOServiceGetMatchingServices", h_IOServiceGetMatchingServices, (void **)&r_IOServiceGetMatchingServices, 1 },
    { "_IOIteratorNext", h_IOIteratorNext, (void **)&r_IOIteratorNext, 1 },
    { "_IOObjectRelease", h_IOObjectRelease, (void **)&r_IOObjectRelease, 1 },
    { "_IOServiceOpen", h_IOServiceOpen, (void **)&r_IOServiceOpen, 1 },
    { "_IOServiceClose", h_IOServiceClose, (void **)&r_IOServiceClose, 1 },
    { "_IOConnectCallScalarMethod", h_IOConnectCallScalarMethod, (void **)&r_IOConnectCallScalarMethod, 1 },
    { "_IOConnectCallStructMethod", h_IOConnectCallStructMethod, (void **)&r_IOConnectCallStructMethod, 1 },
    { "_FigFormatDescriptionGetExtension", h_FigFormatDescriptionGetExtension, (void **)&r_FigFormatDescriptionGetExtension, 1 },
    { "_CoreSurfaceBufferCreate", h_CoreSurfaceBufferCreate, (void **)&r_CoreSurfaceBufferCreate, 1 },
    { "_CoreSurfaceBufferLock", h_CoreSurfaceBufferLock, (void **)&r_CoreSurfaceBufferLock, 1 },
    { "_CoreSurfaceBufferUnlock", h_CoreSurfaceBufferUnlock, (void **)&r_CoreSurfaceBufferUnlock, 1 },
    { "_CoreSurfaceBufferGetBaseAddress", h_CoreSurfaceBufferGetBaseAddress, (void **)&r_CoreSurfaceBufferGetBaseAddress, 1 },
    { "_CoreSurfaceBufferGetID", h_CoreSurfaceBufferGetID, (void **)&r_CoreSurfaceBufferGetID, 1 },
    { "_IOSurfaceAcceleratorCreate", h_IOSurfaceAcceleratorCreate, (void **)&r_IOSurfaceAcceleratorCreate, 2 },
    { "_IORegistryEntryCreateCFProperty", h_IORegistryEntryCreateCFProperty, (void **)&r_IORegistryEntryCreateCFProperty, 2 },
    { "_IOSurfaceAcceleratorTransferSurfaceWithSwap", h_IOSurfaceAcceleratorTransferSurfaceWithSwap,
      (void **)&r_IOSurfaceAcceleratorTransferSurfaceWithSwap, 2 },
};
#define NHOOKS (sizeof(g_hooks) / sizeof(g_hooks[0]))

static int ends_with(const char *s, const char *suffix)
{
    size_t a = s ? strlen(s) : 0, b = strlen(suffix);
    return a >= b && !strcmp(s + a - b, suffix);
}

static int rebind_image(const struct mach_header *mh, intptr_t slide, unsigned where)
{
    const struct load_command *lc = (const void *)(mh + 1);
    const struct segment_command *linkedit = 0;
    const struct symtab_command *st = 0;
    const struct dysymtab_command *dy = 0;
    uint32_t i, j, k, done = 0;

    for (i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd == LC_SEGMENT && !strcmp(((const struct segment_command *)lc)->segname, "__LINKEDIT"))
            linkedit = (const void *)lc;
        else if (lc->cmd == LC_SYMTAB)
            st = (const void *)lc;
        else if (lc->cmd == LC_DYSYMTAB)
            dy = (const void *)lc;
    }
    if (!linkedit || !st || !dy)
        return 0;
    uintptr_t le = (uintptr_t)slide + linkedit->vmaddr - linkedit->fileoff;
    const struct nlist *syms = (const void *)(le + st->symoff);
    const char *strs = (const char *)(le + st->stroff);
    const uint32_t *ind = (const void *)(le + dy->indirectsymoff);

    lc = (const void *)(mh + 1);
    for (i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
        const struct segment_command *seg = (const void *)lc;
        if (lc->cmd != LC_SEGMENT || strcmp(seg->segname, "__DATA"))
            continue;
        const struct section *sec = (const void *)(seg + 1);
        for (j = 0; j < seg->nsects; j++, sec++) {
            uint32_t type = sec->flags & 0xff;
            if (type != S_LAZY_SYMBOL_POINTERS && type != S_NON_LAZY_SYMBOL_POINTERS)
                continue;
            void **slots = (void **)((uintptr_t)slide + sec->addr);
            for (k = 0; k < sec->size / 4; k++) {
                uint32_t si = ind[sec->reserved1 + k];
                if (si & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS) || si >= st->nsyms)
                    continue;
                const char *name = strs + syms[si].n_strx;
                unsigned h;
                for (h = 0; h < NHOOKS; h++)
                    if ((g_hooks[h].where & where) && !strcmp(name, g_hooks[h].name)) {
                        slots[k] = g_hooks[h].hook;
                        done++;
                    }
            }
        }
    }
    return done;
}

static void on_add_image(const struct mach_header *mh, intptr_t slide)
{
    uint32_t i, n = p_dyld_image_count();
    for (i = 0; i < n; i++) {
        if (p_dyld_get_image_header(i) != mh)
            continue;
        const char *name = p_dyld_get_image_name(i);
        if (ends_with(name, "/H264M2.videodecoder"))
            LOG("n31vdec: %d imports of %s redirected", rebind_image(mh, slide, 1), name);
        else if (ends_with(name, "/QuartzCore"))
            LOG("n31vdec: %d imports of %s redirected", rebind_image(mh, slide, 2), name);
        return;
    }
}

#define RESOLVE(var, name) (*(void **)&(var) = dlsym(RTLD_DEFAULT, name))

__attribute__((constructor)) static void n31vdec_init(void)
{
    unsigned h;
    RESOLVE(p_syslog, "syslog");
    for (h = 0; h < NHOOKS; h++)
        *g_hooks[h].orig = dlsym(RTLD_DEFAULT, g_hooks[h].name + 1);
    RESOLVE(p_CFGetTypeID, "CFGetTypeID");
    RESOLVE(p_CFDictionaryGetTypeID, "CFDictionaryGetTypeID");
    RESOLVE(p_CFDataGetTypeID, "CFDataGetTypeID");
    RESOLVE(p_CFDictionaryGetValue, "CFDictionaryGetValue");
    RESOLVE(p_CFStringCreateWithCString, "CFStringCreateWithCString");
    RESOLVE(p_CFDataGetBytePtr, "CFDataGetBytePtr");
    RESOLVE(p_CFDataGetLength, "CFDataGetLength");
    RESOLVE(p_CVPixelBufferLockBaseAddress, "CVPixelBufferLockBaseAddress");
    RESOLVE(p_CVPixelBufferUnlockBaseAddress, "CVPixelBufferUnlockBaseAddress");
    RESOLVE(p_CVPixelBufferGetBaseAddressOfPlane, "CVPixelBufferGetBaseAddressOfPlane");
    RESOLVE(p_CVPixelBufferGetBytesPerRowOfPlane, "CVPixelBufferGetBytesPerRowOfPlane");
    RESOLVE(p_CVPixelBufferGetWidthOfPlane, "CVPixelBufferGetWidthOfPlane");
    RESOLVE(p_CVPixelBufferGetHeightOfPlane, "CVPixelBufferGetHeightOfPlane");
    RESOLVE(p_CoreSurfaceBufferLookup, "CoreSurfaceBufferLookup");
    RESOLVE(p_CVPixelBufferGetCoreSurfaceBuffer, "CVPixelBufferGetCoreSurfaceBuffer");
    RESOLVE(p_CoreSurfaceBufferGetBytesPerRow, "CoreSurfaceBufferGetBytesPerRow");
    RESOLVE(p_CoreSurfaceBufferGetAllocSize, "CoreSurfaceBufferGetAllocSize");
    RESOLVE(p_CoreSurfaceBufferGetBaseAddress, "CoreSurfaceBufferGetBaseAddress");
    RESOLVE(p_kCoreSurfaceBufferPixelFormat, "kCoreSurfaceBufferPixelFormat");
    RESOLVE(p_kCoreSurfaceBufferAllocSize, "kCoreSurfaceBufferAllocSize");
    RESOLVE(p_CFNumberGetValue, "CFNumberGetValue");
    RESOLVE(p_CFDataCreateMutable, "CFDataCreateMutable");
    RESOLVE(p_CFDataSetLength, "CFDataSetLength");
    RESOLVE(p_CFDataGetMutableBytePtr, "CFDataGetMutableBytePtr");
    RESOLVE(p_IOSurfaceGetPixelFormat, "IOSurfaceGetPixelFormat");
    RESOLVE(p_IOSurfaceGetWidth, "IOSurfaceGetWidth");
    RESOLVE(p_IOSurfaceGetHeight, "IOSurfaceGetHeight");
    RESOLVE(p_IOSurfaceGetBytesPerRow, "IOSurfaceGetBytesPerRow");
    RESOLVE(p_IOSurfaceGetBytesPerElement, "IOSurfaceGetBytesPerElement");
    RESOLVE(p_IOSurfaceGetAllocSize, "IOSurfaceGetAllocSize");
    RESOLVE(p_IOSurfaceGetBaseAddress, "IOSurfaceGetBaseAddress");
    RESOLVE(p_IOSurfaceLock, "IOSurfaceLock");
    RESOLVE(p_IOSurfaceUnlock, "IOSurfaceUnlock");
    RESOLVE(p_CFDictionaryGetCount, "CFDictionaryGetCount");
    RESOLVE(p_CFEqual, "CFEqual");
    RESOLVE(p_CFDictionaryGetKeysAndValues, "CFDictionaryGetKeysAndValues");
    RESOLVE(p_dyld_image_count, "_dyld_image_count");
    RESOLVE(p_dyld_get_image_header, "_dyld_get_image_header");
    RESOLVE(p_dyld_get_image_name, "_dyld_get_image_name");
    RESOLVE(p_dyld_register_func_for_add_image, "_dyld_register_func_for_add_image");
    for (h = 0; h < NHOOKS; h++)
        if (!*g_hooks[h].orig) {
            LOG("n31vdec: %s not found, staying inactive", g_hooks[h].name + 1);
            return;
        }
    if (!p_CVPixelBufferGetBaseAddressOfPlane || !p_CoreSurfaceBufferLookup || !p_dyld_register_func_for_add_image) {
        LOG("n31vdec: CoreVideo/CoreSurface/dyld functions missing, staying inactive");
        return;
    }
    p_dyld_register_func_for_add_image(on_add_image);
}

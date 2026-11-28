/* Host tests for the iPhone OS 1 software rasterizer in AppleMBXDevice.cpp.
 * Each test builds one LayerKit-style command payload (layout as decoded by the
 * kernel code), runs it on in-memory surfaces and checks the pixels. */
#include "shim.h"
#include "raster_extract.inc"

static AppleMBXSharedUserClient C;
enum { DW = 64, DH = 64, TW = 32, TH = 32 };
static uint32_t dstpx[DW * DH], texpx[TW * TH];
static int failures;

static uint32_t f(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }
static void setup(uint32_t bg)
{
    memset(&C, 0, sizeof C);
    C.surfaces[0] = (MBXSurfaceRec){ 1, sizeof dstpx, dstpx };
    C.surfaces[1] = (MBXSurfaceRec){ 2, sizeof texpx, texpx };
    for (int i = 0; i < DW * DH; i++) dstpx[i] = bg;
}
static void check(const char *name, int bad, int total)
{
    printf("%-58s %s (%d of %d pixels wrong)\n", name, bad ? "FAIL" : "ok  ", bad, total);
    if (bad) failures++;
}
static void dump(const char *path)
{
    FILE *o = fopen(path, "wb");
    if (!o) return;
    fprintf(o, "P6 %d %d 255\n", DW, DH);
    for (int i = 0; i < DW * DH; i++) {
        unsigned char c[3] = { (unsigned char)(dstpx[i] >> 16), (unsigned char)(dstpx[i] >> 8), (unsigned char)dstpx[i] };
        fwrite(c, 1, 3, o);
    }
    fclose(o);
}
/* textured quad: 4 vertices (strip order) x,y and u,v in 0..1 */
static void tquad(uint32_t type, const float *xy, const float *uv, uint32_t color, uint32_t texStridePx, int log2w)
{
    uint32_t p[32] = { 0 };
    p[0] = f(0); p[1] = f(0); p[2] = f(DW); p[3] = f(DH);
    p[4] = 0x18000u; p[5] = DW;
    p[10] = (uint32_t)(log2w - 3); p[11] = 5 - 3;
    p[12] = 0x18000u; p[13] = texStridePx;
    for (int i = 0; i < 4; i++) {
        p[14 + 2 * i] = f(xy[2 * i]); p[15 + 2 * i] = f(xy[2 * i + 1]);
        p[22 + 2 * i] = f(uv[2 * i]); p[23 + 2 * i] = f(uv[2 * i + 1]);
    }
    p[31] = color;
    C.execIOS1Quad3D(type, 2, 1, p, 32);
}
static void squad(uint32_t type, const float *xy, uint32_t color)
{
    uint32_t p[19] = { 0 };
    p[0] = f(0); p[1] = f(0); p[2] = f(DW); p[3] = f(DH);
    p[4] = 0x18000u; p[5] = DW;
    for (int i = 0; i < 4; i++) { p[10 + 2 * i] = f(xy[2 * i]); p[11 + 2 * i] = f(xy[2 * i + 1]); }
    p[18] = color;
    C.execIOS1Quad3D(type, 0, 1, p, 19);
}
static uint32_t texel(int x, int y) { return 0xff000000u | ((uint32_t)x * 8u << 16) | ((uint32_t)y * 8u << 8) | 0x40u; }

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : 0;
    char path[512];
    for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) texpx[y * TW + x] = texel(x, y);

    /* 1. Upright image, 1:1 (the common case): must stay exactly as it was. */
    {
        setup(0xff000000u);
        const float xy[8] = { 8, 8, 8, 40, 40, 8, 40, 40 };     /* TL, BL, TR, BR */
        const float uv[8] = { 0, 0, 0, 1, 1, 0, 1, 1 };
        tquad(8, xy, uv, 0xffffffffu, TW, 5);
        int bad = 0;
        for (int j = 0; j < 32; j++) for (int i = 0; i < 32; i++)
            if (dstpx[(8 + j) * DW + 8 + i] != texel(i, j)) bad++;
        check("1 upright image, 1:1", bad, 32 * 32);
        if (out) { snprintf(path, sizeof path, "%s/1-upright.ppm", out); dump(path); }
    }
    /* 2. Image turned 90 degrees inside an upright rectangle (landscape content). */
    {
        setup(0xff000000u);
        const float xy[8] = { 8, 8, 8, 40, 40, 8, 40, 40 };
        const float uv[8] = { 0, 1, 1, 1, 0, 0, 1, 0 };          /* dst (i,j) shows tex (j, 31-i) */
        tquad(8, xy, uv, 0xffffffffu, TW, 5);
        int bad = 0;
        for (int j = 0; j < 32; j++) for (int i = 0; i < 32; i++)
            if (dstpx[(8 + j) * DW + 8 + i] != texel(j, 31 - i)) bad++;
        check("2 image turned 90 degrees in an upright rectangle", bad, 32 * 32);
        if (out) { snprintf(path, sizeof path, "%s/2-turned.ppm", out); dump(path); }
    }
    /* 3. Half-transparent tilted rectangle (a diamond whose middle line runs through
     *    pixel centres): every pixel blended once, never twice. */
    {
        uint32_t bg = 0xff204060u;
        setup(bg);
        const float xy[8] = { 32.5f, 8.5f, 8.5f, 32.5f, 56.5f, 32.5f, 32.5f, 56.5f };
        uint32_t col = 0x80808080u;                              /* 50% white, premultiplied */
        squad(7, xy, col);
        uint32_t once = ios1_blend_premul_over(col, bg, 255u);
        int bad = 0, covered = 0;
        for (int i = 0; i < DW * DH; i++) {
            if (dstpx[i] == bg) continue;
            covered++;
            if (dstpx[i] != once) bad++;
        }
        int mid = 0;                                             /* the shared middle line is drawn */
        for (int x = 0; x < DW; x++) mid += dstpx[32 * DW + x] != bg;
        if (mid < 40) bad += 48 - mid;
        check("3 tilted half-transparent shape, no double-blended seam", bad, covered);
        if (out) { snprintf(path, sizeof path, "%s/3-tilted-blend.ppm", out); dump(path); }
    }
    printf("%s\n", failures ? "SOME TESTS FAILED" : "all tests passed");
    return failures ? 1 : 0;
}

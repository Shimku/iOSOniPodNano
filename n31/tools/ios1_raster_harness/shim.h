/* Just enough of the kernel environment to compile the iPhone OS 1 rasterizer. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define IOLog(...) do { if (getenv("RASTER_LOG")) fprintf(stderr, __VA_ARGS__); } while (0)

struct MBXSurfaceRec {
    uint32_t id;
    uint32_t size;
    void *kernVA;
};

#define MBX_MAX_SURFACES 8
class AppleMBXSharedUserClient {
public:
    MBXSurfaceRec surfaces[MBX_MAX_SURFACES];
    MBXSurfaceRec *findSurfaceById(uint32_t sid) {
        for (int i = 0; i < MBX_MAX_SURFACES; i++)
            if (surfaces[i].id && surfaces[i].id == sid) return &surfaces[i];
        return 0;
    }
    void execIOS1Blit2D(uint32_t cmdType, uint32_t srcID, uint32_t dstID, const uint32_t *p, uint32_t nwords);
    void execIOS1Quad3D(uint32_t cmdType, uint32_t srcID, uint32_t dstID, const uint32_t *p, uint32_t nwords);
};

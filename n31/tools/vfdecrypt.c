#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonHMAC.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static uint64_t be64(const uint8_t *p) {
    return ((uint64_t)be32(p) << 32) | be32(p + 4);
}
static int hex2bytes(const char *hex, uint8_t *out, size_t n) {
    if (strlen(hex) != n * 2) return -1;
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1) return -1;
        out[i] = (uint8_t)v;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <in.dmg> <out.dmg> <72-hex-key>\n", argv[0]);
        return 1;
    }
    uint8_t key[36];
    if (hex2bytes(argv[3], key, 36) != 0) {
        fprintf(stderr, "Bad 36-byte hex key\n");
        return 1;
    }
    FILE *fi = fopen(argv[1], "rb");
    if (!fi) { perror("open in"); return 1; }
    uint8_t hdr[256];
    if (fread(hdr, 1, sizeof(hdr), fi) != sizeof(hdr) || memcmp(hdr, "encrcdsa", 8) != 0) {
        fprintf(stderr, "Not an encrcdsa v2 DMG\n");
        return 1;
    }
    uint32_t bs = be32(hdr + 52);
    uint64_t datasize = be64(hdr + 56);
    uint64_t dataoff = be64(hdr + 64);
    fprintf(stderr, "encrcdsa: bs=%u datasize=%llu dataoff=%llu\n",
            bs, (unsigned long long)datasize, (unsigned long long)dataoff);
    if (fseeko(fi, (off_t)dataoff, SEEK_SET) != 0) { perror("fseeko"); return 1; }
    FILE *fo = fopen(argv[2], "wb");
    if (!fo) { perror("open out"); return 1; }

    uint8_t *inbuf = malloc(bs);
    uint8_t *outbuf = malloc(bs);
    if (!inbuf || !outbuf) return 1;

    uint64_t left = datasize;
    uint32_t chunk = 0;
    while (left > 0) {
        size_t want = (left < bs) ? (size_t)left : bs;
        size_t padded = (want + 15u) & ~15u;
        size_t got = fread(inbuf, 1, padded, fi);
        if (got == 0) break;
        uint8_t cbe[4] = { (uint8_t)(chunk >> 24), (uint8_t)(chunk >> 16),
                           (uint8_t)(chunk >> 8), (uint8_t)chunk };
        uint8_t mac[20];
        CCHmac(kCCHmacAlgSHA1, key + 16, 20, cbe, 4, mac);
        size_t outlen = 0;
        CCCryptorStatus st = CCCrypt(kCCDecrypt, kCCAlgorithmAES128, 0,
                                     key, 16, mac, inbuf, got, outbuf, bs, &outlen);
        if (st != kCCSuccess) {
            fprintf(stderr, "CCCrypt failed at chunk %u: %d\n", chunk, (int)st);
            return 1;
        }
        size_t take = (left < outlen) ? (size_t)left : outlen;
        if (fwrite(outbuf, 1, take, fo) != take) { perror("fwrite"); return 1; }
        left -= take;
        chunk++;
    }
    fclose(fi);
    fclose(fo);
    free(inbuf);
    free(outbuf);
    fprintf(stderr, "Decrypted %u chunks cleanly.\n", chunk);
    return 0;
}

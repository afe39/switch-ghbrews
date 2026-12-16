#include "nro.h"
#include "dlog.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* NRO layout: the "NRO0" header is at 0x10, with the total size at 0x18.
   Right after it (at offset = size) comes the "ASET" asset header:
   0x00 magic, 0x04 version, 0x08 icon{off,size}, 0x18 nacp{off,size}, 0x28 romfs{off,size}
   (offsets relative to the asset header). In the NACP the display version is at 0x3060, 0x10 bytes. */

#define NACP_DISPLAY_VERSION 0x3060
#define NACP_SIZE            0x4000

static uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const unsigned char *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }

/* seeks f to the start of the NACP; false if there is none */
static bool seek_nacp(FILE *f) {
    unsigned char hdr[0x10], aset[0x38];
    if (fseek(f, 0x10, SEEK_SET) || fread(hdr, 1, sizeof hdr, f) != sizeof hdr || memcmp(hdr, "NRO0", 4))
        return false;
    uint32_t nro_size = rd32(hdr + 8);
    if (fseek(f, nro_size, SEEK_SET) || fread(aset, 1, sizeof aset, f) != sizeof aset || memcmp(aset, "ASET", 4))
        return false;
    uint64_t nacp_off = rd64(aset + 0x18), nacp_size = rd64(aset + 0x20);
    if (nacp_size < NACP_SIZE) return false;
    return fseek(f, nro_size + nacp_off, SEEK_SET) == 0;
}

bool nro_read_info(const char *path, nro_info *info) {
    static unsigned char nacp[NACP_SIZE];
    bool ok = false;
    memset(info, 0, sizeof *info);
    dlog("nro_read_info %s", path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (seek_nacp(f) && fread(nacp, 1, NACP_SIZE, f) == NACP_SIZE) {
        for (int i = 0; i < 16 && !info->name[0]; i++) {
            memcpy(info->name, nacp + i * 0x300, 0x200);
            memcpy(info->author, nacp + i * 0x300 + 0x200, 0x100);
        }
        memcpy(info->version, nacp + NACP_DISPLAY_VERSION, 0x10);
        info->name[0x200] = info->author[0x100] = info->version[0x10] = 0;
        ok = true;
    }
    fclose(f);
    return ok;
}

unsigned char *nro_read_icon(const char *path, size_t *size, size_t max_size) {
    unsigned char hdr[0x10], aset[0x38];
    unsigned char *buf = NULL;
    *size = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0x10, SEEK_SET) == 0 && fread(hdr, 1, sizeof hdr, f) == sizeof hdr && !memcmp(hdr, "NRO0", 4)) {
        uint32_t nro_size = rd32(hdr + 8);
        if (fseek(f, nro_size, SEEK_SET) == 0 && fread(aset, 1, sizeof aset, f) == sizeof aset &&
            !memcmp(aset, "ASET", 4)) {
            uint64_t off = rd64(aset + 0x08), len = rd64(aset + 0x10);
            if (len > 0 && len <= max_size && fseek(f, (long)(nro_size + off), SEEK_SET) == 0) {
                buf = malloc((size_t)len);
                if (buf && fread(buf, 1, (size_t)len, f) == (size_t)len) {
                    *size = (size_t)len;
                } else {
                    free(buf);
                    buf = NULL;
                }
            }
        }
    }
    fclose(f);
    return buf;
}

bool nro_read_version(const char *path, char *out, size_t n) {
    nro_info info;
    if (!nro_read_info(path, &info) || !info.version[0]) return false;
    snprintf(out, n, "%s", info.version);
    return true;
}

static const char *skip_prefix(const char *s) {
    const char *p = s;
    while (*p && (*p < '0' || *p > '9')) p++;
    return *p ? p : s;
}

bool version_eq(const char *a, const char *b) {
    return !strcasecmp(skip_prefix(a), skip_prefix(b));
}

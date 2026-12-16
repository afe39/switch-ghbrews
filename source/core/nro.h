#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include <stdbool.h>
#include <stddef.h>

/* Reads the display version from the NACP embedded in an .nro. false if the file
   is not an NRO or has no asset section with the NACP. */
bool nro_read_version(const char *path, char *out, size_t n);

/* Name, author and version from the NACP (name/author: first non-empty language). */
typedef struct { char name[0x201]; char author[0x101]; char version[0x11]; } nro_info;
bool nro_read_info(const char *path, nro_info *info);

/* Icon (JPEG) from the asset section. Returns a buffer to free with free(),
   NULL if there is none or it is larger than max_size. */
unsigned char *nro_read_icon(const char *path, size_t *size, size_t max_size);

/* Compares two versions ignoring the prefix before the first digit
   ("v1.2" == "1.2", "release-1.2" == "1.2"). */
bool version_eq(const char *a, const char *b);

#ifdef __cplusplus
}
#endif

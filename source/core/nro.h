#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include <stdbool.h>
#include <stddef.h>

/* Legge la display version dal NACP incorporato in un .nro. false se il file
   non è un NRO o non ha la sezione asset con il NACP. */
bool nro_read_version(const char *path, char *out, size_t n);

/* Nome, autore e versione dal NACP (nome/autore: prima lingua non vuota). */
typedef struct { char name[0x201]; char author[0x101]; char version[0x11]; } nro_info;
bool nro_read_info(const char *path, nro_info *info);

/* Icona (JPEG) dalla sezione asset. Restituisce un buffer da liberare con free(),
   NULL se non c'è o è più grande di max_size. */
unsigned char *nro_read_icon(const char *path, size_t *size, size_t max_size);

/* Confronta due versioni ignorando il prefisso prima della prima cifra
   ("v1.2" == "1.2", "release-1.2" == "1.2"). */
bool version_eq(const char *a, const char *b);

#ifdef __cplusplus
}
#endif

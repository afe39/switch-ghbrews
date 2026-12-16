#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include <stddef.h>
#include <stdint.h>

typedef struct { char *data; size_t size; } membuf;

/* ritorna != 0 per annullare il download */
typedef int (*progress_fn)(void *ud, int64_t now, int64_t total);

int http_init(void);
void http_exit(void);

/* GET verso l'API GitHub. Ritorna lo status HTTP, -1 su errore di rete.
   out->data è terminato da NUL; va liberato con free(). */
long http_get(const char *url, membuf *out);

/* GET semplice (immagini, file grezzi): niente header dell'API né token.
   Fallisce se la risposta supera max_size byte. Ritorna lo status HTTP, -1 su errore. */
long http_fetch(const char *url, membuf *out, size_t max_size);

/* Scarica url in path (passando da path.part). 0 = ok, 1 = annullato, -1 = errore. */
int http_download(const char *url, const char *path, progress_fn cb, void *ud);

const char *http_error(void);

/* con 1 tutte le richieste in corso e future falliscono subito (uscita dall'app) */
void http_set_abort(int abort);

/* 1 se la build include un token GitHub (definito a compile time con GHB_TOKEN) */
int http_has_token(void);

/* percent-encoding; da liberare con free() */
char *http_escape(const char *s);

#ifdef __cplusplus
}
#endif

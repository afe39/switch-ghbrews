#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include <stddef.h>
#include <stdint.h>

typedef struct { char *data; size_t size; } membuf;

/* return != 0 to cancel the download */
typedef int (*progress_fn)(void *ud, int64_t now, int64_t total);

int http_init(void);
void http_exit(void);

/* GET to the GitHub API. Returns the HTTP status, -1 on network error.
   out->data is NUL-terminated; free it with free(). */
long http_get(const char *url, membuf *out);

/* like http_get, but the error goes into err (HTTP_ERR_SIZE bytes) instead of the
   shared http_error() buffer: for parallel calls from several threads */
#define HTTP_ERR_SIZE 256
long http_get_err(const char *url, membuf *out, char *err);

/* Plain GET (images, raw files): no API headers and no token.
   Fails if the response exceeds max_size bytes. Returns the HTTP status, -1 on error. */
long http_fetch(const char *url, membuf *out, size_t max_size);

/* Downloads url to path (through path.part). 0 = ok, 1 = cancelled, -1 = error. */
int http_download(const char *url, const char *path, progress_fn cb, void *ud);

const char *http_error(void);           /* last http_get / http_fetch error */
const char *http_download_error(void);  /* last http_download error */

/* with 1, all running and future requests fail immediately (app exit) */
void http_set_abort(int abort);

/* 1 if the build includes a GitHub token (defined at compile time with GHB_TOKEN) */
int http_has_token(void);

/* percent-encoding; free the result with free() */
char *http_escape(const char *s);

#ifdef __cplusplus
}
#endif

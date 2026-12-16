#include "http.h"
#include "dlog.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USER_AGENT "ghbrews-nx/0.3"

/* errors of API calls (job thread) and of the download (its own thread) are kept apart:
   they run in parallel. No __thread: C code here reads tpidr_el0, which libnx does not set. */
static char g_err[CURL_ERROR_SIZE];
static char g_dlerr[CURL_ERROR_SIZE];
static volatile int g_abort;

void http_set_abort(int abort) { g_abort = abort; }

int http_has_token(void) {
#ifdef GHB_TOKEN
    return GHB_TOKEN[0] != 0;
#else
    return 0;
#endif
}

static int abort_info(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)ud; (void)a; (void)b; (void)c; (void)d;
    return g_abort;
}

int http_init(void) {
    return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK ? 0 : -1;
}

void http_exit(void) {
    curl_global_cleanup();
}

const char *http_error(void) {
    return g_err;
}

const char *http_download_error(void) {
    return g_dlerr;
}

static size_t mem_write(void *ptr, size_t sz, size_t n, void *ud) {
    membuf *m = ud;
    size_t len = sz * n;
    char *nd = realloc(m->data, m->size + len + 1);
    if (!nd) return 0;
    m->data = nd;
    memcpy(m->data + m->size, ptr, len);
    m->size += len;
    m->data[m->size] = 0;
    return len;
}

static CURL *make_handle(const char *url, char *err) {
    CURL *c = curl_easy_init();
    if (!c) return NULL;
    err[0] = 0;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, abort_info);
    return c;
}

long http_get(const char *url, membuf *out) {
    return http_get_err(url, out, g_err);
}

long http_get_err(const char *url, membuf *out, char *err) {
    out->data = NULL;
    out->size = 0;
    CURL *c = make_handle(url, err);
    if (!c) { snprintf(err, HTTP_ERR_SIZE, "curl_easy_init failed"); return -1; }

    struct curl_slist *h = NULL;
    h = curl_slist_append(h, "Accept: application/vnd.github+json");
    h = curl_slist_append(h, "X-GitHub-Api-Version: 2022-11-28");
#ifdef GHB_TOKEN
    /* API only: on downloads curl 7.69 would also send it to the redirect host */
    if (GHB_TOKEN[0]) h = curl_slist_append(h, "Authorization: Bearer " GHB_TOKEN);
#endif
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);

    long status = -1;
    dlog("http_get start %s", url);
    CURLcode rc = curl_easy_perform(c);
    dlog("http_get end rc=%d", (int)rc);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    } else if (!err[0]) {
        snprintf(err, HTTP_ERR_SIZE, "%s", curl_easy_strerror(rc));
    }
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    if (status < 0) { free(out->data); out->data = NULL; out->size = 0; }
    return status;
}

typedef struct { membuf *m; size_t max; } capped_ctx;

static size_t capped_write(void *ptr, size_t sz, size_t n, void *ud) {
    capped_ctx *c = ud;
    if (c->m->size + sz * n > c->max) return 0; /* too big: curl aborts */
    return mem_write(ptr, sz, n, c->m);
}

long http_fetch(const char *url, membuf *out, size_t max_size) {
    out->data = NULL;
    out->size = 0;
    CURL *c = make_handle(url, g_err);
    if (!c) { snprintf(g_err, sizeof g_err, "curl_easy_init failed"); return -1; }
    capped_ctx cc = { out, max_size };
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, capped_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &cc);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);

    long status = -1;
    dlog("http_fetch start %s", url);
    CURLcode rc = curl_easy_perform(c);
    dlog("http_fetch end rc=%d size=%u", (int)rc, (unsigned)out->size);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    } else if (!g_err[0]) {
        snprintf(g_err, sizeof g_err, "%s", curl_easy_strerror(rc));
    }
    curl_easy_cleanup(c);
    if (status < 0) { free(out->data); out->data = NULL; out->size = 0; }
    return status;
}

typedef struct { progress_fn cb; void *ud; } prog_ctx;

static int xferinfo(void *ud, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    prog_ctx *p = ud;
    (void)ultotal; (void)ulnow;
    if (g_abort) return 1;
    return p->cb ? p->cb(p->ud, dlnow, dltotal) : 0;
}

int http_download(const char *url, const char *path, progress_fn cb, void *ud) {
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s.part", path);

    FILE *f = fopen(tmp, "wb");
    if (!f) { snprintf(g_dlerr, sizeof g_dlerr, "cannot write %s", tmp); return -1; }
    static char fbuf[256 * 1024]; /* large writes: easier on the SD card */
    setvbuf(f, fbuf, _IOFBF, sizeof fbuf);

    CURL *c = make_handle(url, g_dlerr);
    if (!c) { fclose(f); remove(tmp); snprintf(g_dlerr, sizeof g_dlerr, "curl_easy_init failed"); return -1; }

    prog_ctx pc = { cb, ud };
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, fwrite);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, xferinfo);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &pc);
    curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 128L * 1024L);

    dlog("http_download start %s -> %s", url, path);
    CURLcode rc = curl_easy_perform(c);
    dlog("http_download end rc=%d", (int)rc);
    curl_easy_cleanup(c);
    int close_err = fclose(f);

    if (rc == CURLE_ABORTED_BY_CALLBACK) { remove(tmp); return 1; }
    if (rc != CURLE_OK || close_err) {
        if (!g_dlerr[0]) snprintf(g_dlerr, sizeof g_dlerr, "%s", rc ? curl_easy_strerror(rc) : "write error");
        remove(tmp);
        return -1;
    }
    remove(path);
    if (rename(tmp, path) != 0) {
        snprintf(g_dlerr, sizeof g_dlerr, "rename to %s failed", path);
        remove(tmp);
        return -1;
    }
    return 0;
}

char *http_escape(const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    char *o = malloc(strlen(s) * 3 + 1), *p = o;
    if (!o) return NULL;
    for (; *s; s++) {
        unsigned char c = *s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            *p++ = c;
        } else {
            *p++ = '%'; *p++ = hex[c >> 4]; *p++ = hex[c & 15];
        }
    }
    *p = 0;
    return o;
}

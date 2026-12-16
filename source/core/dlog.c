#include "dlog.h"
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static FILE *g_log;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;

void dlog_open(const char *path) {
    g_log = fopen(path, "w");
    if (!g_log) {
        int err = errno;
        g_log = fopen("sdmc:/ghbrews_log.txt", "w");
        if (g_log) fprintf(g_log, "failed to open %s: errno %d (%s)\n", path, err, strerror(err));
    }
    if (g_log) setvbuf(g_log, NULL, _IONBF, 0);
}

/* the line is built whole and written in one go, so lines from different threads never interleave */
void dlog(const char *fmt, ...) {
    char line[1024];
    if (!g_log) return;
    int n = snprintf(line, sizeof line, "[%ld] ", (long)time(NULL));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - n - 1, fmt, ap);
    va_end(ap);
    size_t len = strlen(line);
    line[len++] = '\n';
    pthread_mutex_lock(&g_mtx);
    fwrite(line, 1, len, g_log);
    fflush(g_log);
    pthread_mutex_unlock(&g_mtx);
}

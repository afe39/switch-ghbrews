#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/* Debug log to file, written and flushed line by line (survives a crash). */
void dlog_open(const char *path);
void dlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#ifdef __cplusplus
}
#endif

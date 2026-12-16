#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/* Log di debug su file, scritto e flushato riga per riga (sopravvive a un crash). */
void dlog_open(const char *path);
void dlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#ifdef __cplusplus
}
#endif

#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define MAX_INSTALLED 256

/* app data folder (outside /switch, so hbmenu does not list it) */
#define GHB_DATA_DIR "sdmc:/config/ghbrews"
/* older locations, from before the GHBrews name */
#define GHB_PREV_DATA_DIR "sdmc:/config/ghbrowser"
#define GHB_OLD_DATA_DIR "sdmc:/switch/ghbrowser"

/* creates the data folder and moves the files there from the old locations */
void data_migrate(void);

typedef struct {
    char repo[160];      /* owner/repo */
    char tag[96];        /* tag of the installed release */
    char asset[256];     /* name of the downloaded file */
    char path[512];      /* where it was saved */
    char ext[8];         /* "nro" / "nsp" / ... : one record per (repo, ext) */
    /* result of the last update check (saved, except for errors) */
    char latest[96];     /* latest release found */
    int status;          /* 0 = not checked, 1 = up to date, 2 = update available, -1 = error */
    char checked[20];    /* when: "YYYY-MM-DD HH:MM", empty if never */
} installed_t;

extern installed_t g_inst[MAX_INSTALLED];
extern int g_inst_count;

void inst_load(void);
int inst_save(void);

/* updates or adds the record for (repo, ext) */
void inst_record(const char *repo, const char *tag, const char *asset, const char *path, const char *ext);
void inst_remove(int idx);
installed_t *inst_find(const char *repo, const char *ext);
/* 1 if any entry of repo is at the given tag */
int inst_has_tag(const char *repo, const char *tag);

#ifdef __cplusplus
}
#endif

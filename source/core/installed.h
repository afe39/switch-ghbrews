#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define MAX_INSTALLED 256

/* cartella dei dati dell'app (fuori da /switch, così hbmenu non la elenca) */
#define GHB_DATA_DIR "sdmc:/config/ghbrowser"
#define GHB_OLD_DATA_DIR "sdmc:/switch/ghbrowser"

/* crea la cartella dati e ci sposta i file dalla vecchia posizione */
void data_migrate(void);

typedef struct {
    char repo[160];      /* owner/repo */
    char tag[96];        /* tag della release installata */
    char asset[256];     /* nome del file scaricato */
    char path[512];      /* dove è stato salvato */
    char ext[8];         /* "nro" / "nsp" / ... : un record per (repo, ext) */
    /* esito dell'ultimo controllo aggiornamenti (salvato, tranne l'errore) */
    char latest[96];     /* ultima release trovata */
    int status;          /* 0 = non controllato, 1 = aggiornato, 2 = update disponibile, -1 = errore */
    char checked[20];    /* quando: "AAAA-MM-GG HH:MM", vuoto se mai */
} installed_t;

extern installed_t g_inst[MAX_INSTALLED];
extern int g_inst_count;

void inst_load(void);
int inst_save(void);

/* aggiorna o aggiunge il record per (repo, ext) */
void inst_record(const char *repo, const char *tag, const char *asset, const char *path, const char *ext);
void inst_remove(int idx);
installed_t *inst_find(const char *repo, const char *ext);
/* 1 se una qualunque voce di repo è al tag dato */
int inst_has_tag(const char *repo, const char *tag);

#ifdef __cplusplus
}
#endif

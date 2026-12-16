#include "installed.h"
#include "json.h"
#include "nro.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define DB_PATH GHB_DATA_DIR "/installed.json"

installed_t g_inst[MAX_INSTALLED];
int g_inst_count;

static void copy(char *dst, size_t n, const char *src) {
    snprintf(dst, n, "%s", src ? src : "");
}

void data_migrate(void) {
    static const char *files[] = { "installed.json", "scan.json" };
    char from[256], to[256];
    struct stat st;
    mkdir("sdmc:/config", 0777);
    /* GH Browser -> GHBrews: the whole data folder moves to the new name */
    if (stat(GHB_DATA_DIR, &st) != 0 && stat(GHB_PREV_DATA_DIR, &st) == 0) rename(GHB_PREV_DATA_DIR, GHB_DATA_DIR);
    mkdir(GHB_DATA_DIR, 0777);
    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(from, sizeof from, GHB_OLD_DATA_DIR "/%s", files[i]);
        snprintf(to, sizeof to, GHB_DATA_DIR "/%s", files[i]);
        if (stat(from, &st) == 0 && stat(to, &st) != 0) rename(from, to);
    }
    remove(GHB_OLD_DATA_DIR "/log.txt");
    remove(GHB_OLD_DATA_DIR "/installed.json.tmp");
    remove(GHB_OLD_DATA_DIR "/scan.json.tmp");
    rmdir(GHB_OLD_DATA_DIR); /* succeeds only if it is empty (i.e. the .nro is not there) */
}

void inst_load(void) {
    g_inst_count = 0;
    FILE *f = fopen(DB_PATH, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(len + 1);
    if (!buf) { fclose(f); return; }
    buf[fread(buf, 1, len, f)] = 0;
    fclose(f);

    json *root = json_parse(buf);
    free(buf);
    json *arr = json_get(root, "installed");
    if (arr && arr->type == JSON_ARRAY) {
        for (json *e = arr->child; e && g_inst_count < MAX_INSTALLED; e = e->next) {
            installed_t *it = &g_inst[g_inst_count];
            memset(it, 0, sizeof *it);
            copy(it->repo, sizeof it->repo, json_str(e, "repo"));
            copy(it->tag, sizeof it->tag, json_str(e, "tag"));
            copy(it->asset, sizeof it->asset, json_str(e, "asset"));
            copy(it->path, sizeof it->path, json_str(e, "path"));
            copy(it->ext, sizeof it->ext, json_str(e, "ext"));
            copy(it->latest, sizeof it->latest, json_str(e, "latest"));
            copy(it->checked, sizeof it->checked, json_str(e, "checked"));
            it->status = (int)json_num(e, "status");
            if (it->status != 1 && it->status != 2) it->status = 0;
            if (it->repo[0]) g_inst_count++;
        }
    }
    json_free(root);
}

int inst_save(void) {
    char tmp[] = DB_PATH ".tmp";
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    fputs("{\"installed\":[\n", f);
    for (int i = 0; i < g_inst_count; i++) {
        installed_t *it = &g_inst[i];
        fputs("  {\"repo\":", f);  json_write_str(f, it->repo);
        fputs(",\"tag\":", f);     json_write_str(f, it->tag);
        fputs(",\"asset\":", f);   json_write_str(f, it->asset);
        fputs(",\"path\":", f);    json_write_str(f, it->path);
        fputs(",\"ext\":", f);     json_write_str(f, it->ext);
        fputs(",\"latest\":", f);  json_write_str(f, it->latest);
        fputs(",\"checked\":", f); json_write_str(f, it->checked);
        /* errors are not saved: on the next start the entry shows as not checked */
        fprintf(f, ",\"status\":%d", it->status == 1 || it->status == 2 ? it->status : 0);
        fputs(i + 1 < g_inst_count ? "},\n" : "}\n", f);
    }
    fputs("]}\n", f);
    if (fclose(f) != 0) { remove(tmp); return -1; }
    remove(DB_PATH);
    return rename(tmp, DB_PATH);
}

installed_t *inst_find(const char *repo, const char *ext) {
    for (int i = 0; i < g_inst_count; i++)
        if (!strcasecmp(g_inst[i].repo, repo) && !strcasecmp(g_inst[i].ext, ext)) return &g_inst[i];
    return NULL;
}

int inst_has_tag(const char *repo, const char *tag) {
    for (int i = 0; i < g_inst_count; i++)
        if (!strcasecmp(g_inst[i].repo, repo) && !strcmp(g_inst[i].tag, tag)) return 1;
    return 0;
}

void inst_record(const char *repo, const char *tag, const char *asset, const char *path, const char *ext) {
    installed_t *it = inst_find(repo, ext);
    char latest[sizeof it->latest] = "", checked[sizeof it->checked] = "";
    if (it) {
        /* the last check result stays valid: it is compared with the new tag */
        copy(latest, sizeof latest, it->latest);
        copy(checked, sizeof checked, it->checked);
    } else {
        if (g_inst_count >= MAX_INSTALLED) return;
        it = &g_inst[g_inst_count++];
    }
    memset(it, 0, sizeof *it);
    copy(it->repo, sizeof it->repo, repo);
    copy(it->tag, sizeof it->tag, tag);
    copy(it->asset, sizeof it->asset, asset);
    copy(it->path, sizeof it->path, path);
    copy(it->ext, sizeof it->ext, ext);
    copy(it->latest, sizeof it->latest, latest);
    copy(it->checked, sizeof it->checked, checked);
    it->status = latest[0] ? (version_eq(tag, latest) ? 1 : 2) : 0;
    inst_save();
}

void inst_remove(int idx) {
    if (idx < 0 || idx >= g_inst_count) return;
    memmove(&g_inst[idx], &g_inst[idx + 1], (g_inst_count - idx - 1) * sizeof g_inst[0]);
    g_inst_count--;
    inst_save();
}

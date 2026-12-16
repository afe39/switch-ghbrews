#include <switch.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>

#include "http.h"
#include "installed.h"
#include "json.h"
#include "nro.h"

#define COLS      80
#define ROW_LIST  4
#define ROW_FOOT  45

#define API "https://api.github.com"
#define NSP_DIR "sdmc:/ghbrews/nsp"
#define OTHER_DIR "sdmc:/ghbrews/downloads"

#define CLR_RESET  "\x1b[0m"
#define CLR_SEL    "\x1b[30;47m"
#define CLR_TITLE  "\x1b[36;1m"
#define CLR_DIM    "\x1b[36m"
#define CLR_OK     "\x1b[32m"
#define CLR_WARN   "\x1b[33m"
#define CLR_ERR    "\x1b[31m"

static PadState g_pad;
static bool g_quit;

/* UI language: English, or Italian if the console is set to Italian.
   T("english", "italiano") picks the text; both must take the same printf arguments. */
static bool g_it;
#define T(en, it) (g_it ? (it) : (en))

static void detect_language(void) {
    u64 code = 0;
    if (R_SUCCEEDED(setInitialize())) {
        if (R_SUCCEEDED(setGetSystemLanguage(&code))) g_it = !strncmp((const char *)&code, "it", 2);
        setExit();
    }
}

/* ------------------------------------------------------------------ input */

static u64 poll_input(void) {
    static int held_frames;
    if (!appletMainLoop()) { g_quit = true; return 0; }
    padUpdate(&g_pad);
    u64 down = padGetButtonsDown(&g_pad);
    u64 held = padGetButtons(&g_pad) & (HidNpadButton_AnyUp | HidNpadButton_AnyDown);
    if (held) {
        held_frames++;
        if (held_frames > 20 && held_frames % 4 == 0) down |= held; /* autorepeat */
    } else {
        held_frames = 0;
    }
    if (down & HidNpadButton_Plus) g_quit = true;
    return down;
}

/* returns true if the selection changed */
static bool nav(u64 k, int count, int *sel, int page) {
    int old = *sel;
    if (count <= 0) return false;
    if (k & HidNpadButton_AnyUp) *sel = *sel > 0 ? *sel - 1 : count - 1;
    if (k & HidNpadButton_AnyDown) *sel = *sel < count - 1 ? *sel + 1 : 0;
    if (k & HidNpadButton_AnyLeft) *sel -= page;
    if (k & HidNpadButton_AnyRight) *sel += page;
    if (*sel < 0) *sel = 0;
    if (*sel >= count) *sel = count - 1;
    return *sel != old;
}

static int list_top(int sel, int rows, int count) {
    int top = sel - rows / 2;
    if (top > count - rows) top = count - rows;
    if (top < 0) top = 0;
    return top;
}

/* ------------------------------------------------------------------ text */

/* copies src into dst keeping only printable ASCII (the console font has nothing else) */
static void ascii(char *dst, size_t n, const char *src) {
    size_t o = 0;
    for (; src && *src && o + 1 < n; src++) {
        unsigned char c = *src;
        if (c >= 0x80) {
            if ((c & 0xC0) == 0x80) continue; /* UTF-8 continuation byte */
            c = '?';
        } else if (c < 0x20) {
            c = ' ';
        }
        dst[o++] = c;
    }
    dst[o] = 0;
}

/* rotating buffers to use ascii() inside printf */
static const char *A(const char *s) {
    static char bufs[6][512];
    static int i;
    char *b = bufs[i++ % 6];
    ascii(b, sizeof bufs[0], s);
    return b;
}

static void line(int row, const char *attr, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    buf[COLS - 1] = 0;
    printf("\x1b[%d;1H%s%-79s" CLR_RESET, row, attr ? attr : "", buf);
}

static void header(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    consoleClear();
    line(1, CLR_TITLE, " GHBrews  >  %s", A(buf));
    line(2, CLR_DIM, "-------------------------------------------------------------------------------");
}

static void footer(const char *hints) {
    line(ROW_FOOT - 1, CLR_DIM, "-------------------------------------------------------------------------------");
    line(ROW_FOOT, CLR_DIM, " %s", hints);
}

/* multi-line text with automatic wrapping, empty lines collapsed */
static void wrapped(int row, int maxlines, const char *s) {
    int ln = 0, col = 0, last_nl = 1;
    printf("\x1b[%d;1H", row);
    for (; s && *s && ln < maxlines; s++) {
        unsigned char c = *s;
        if (c == '\r') continue;
        if (c == '\n') {
            if (last_nl) continue;
            last_nl = 1;
            col = 0;
            if (++ln < maxlines) printf("\x1b[%d;1H", row + ln);
            continue;
        }
        if (c >= 0x80) {
            if ((c & 0xC0) == 0x80) continue;
            c = '?';
        } else if (c < 0x20) {
            c = ' ';
        }
        if (col >= COLS - 1) {
            col = 0;
            if (++ln >= maxlines) break;
            printf("\x1b[%d;1H", row + ln);
        }
        putchar(c);
        col++;
        last_nl = 0;
    }
}

static void loading(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    line(ROW_FOOT - 2, CLR_WARN, " %s", A(buf));
    consoleUpdate(NULL);
}

/* message screen; with ask=true returns true for A, false for B */
static bool dialog(bool ask, const char *title, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    header("%s", title);
    wrapped(ROW_LIST + 1, 30, buf);
    footer(ask ? T("A: confirm   B: cancel", "A: conferma   B: annulla") : "A/B: ok");
    consoleUpdate(NULL);
    while (!g_quit) {
        u64 k = poll_input();
        if (k & HidNpadButton_A) return true;
        if (k & HidNpadButton_B) return false;
        consoleUpdate(NULL);
    }
    return false;
}

#define message(title, ...) dialog(false, title, __VA_ARGS__)
#define confirm(title, ...) dialog(true, title, __VA_ARGS__)

static bool keyboard(const char *guide, const char *initial, char *out, size_t n) {
    SwkbdConfig kbd;
    out[0] = 0;
    Result rc = swkbdCreate(&kbd, 0);
    if (R_FAILED(rc)) {
        message(T("Keyboard unavailable", "Tastiera non disponibile"),
                T("Cannot open the system keyboard (0x%x).", "Impossibile aprire la tastiera di sistema (0x%x)."), rc);
        return false;
    }
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetGuideText(&kbd, guide);
    if (initial && initial[0]) swkbdConfigSetInitialText(&kbd, initial);
    rc = swkbdShow(&kbd, out, n);
    swkbdClose(&kbd);
    return R_SUCCEEDED(rc) && out[0];
}

/* ------------------------------------------------------------------ util */

static void mkdirs(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    char *p = strchr(tmp, ':');
    p = p ? p + 2 : tmp + 1;
    for (; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static const char *file_ext(const char *name) {
    const char *d = strrchr(name, '.');
    return d ? d + 1 : "";
}

static bool is_wanted(const char *name) {
    const char *e = file_ext(name);
    return !strcasecmp(e, "nro") || !strcasecmp(e, "nsp");
}

static void safe_filename(char *dst, size_t n, const char *src) {
    snprintf(dst, n, "%s", src);
    for (char *p = dst; *p; p++)
        if (strchr("/\\:*?\"<>|", *p) || (unsigned char)*p < 0x20) *p = '_';
}

static const char *human_size(double bytes) {
    static char b[2][32];
    static int i;
    char *o = b[i++ % 2];
    if (bytes >= 1024 * 1024) snprintf(o, 32, "%.1f MB", bytes / (1024 * 1024));
    else snprintf(o, 32, "%.0f KB", bytes / 1024);
    return o;
}

/* accepts "owner/repo" or a github.com/owner/repo/... URL */
static bool normalize_repo(const char *in, char *out, size_t n) {
    const char *s = in;
    const char *g = strstr(s, "github.com/");
    if (g) s = g + strlen("github.com/");
    while (*s == ' ' || *s == '/') s++;
    const char *slash = strchr(s, '/');
    if (!slash || slash == s) return false;
    const char *end = slash + 1;
    while (*end && *end != '/' && *end != ' ' && *end != '?' && *end != '#') end++;
    if (end == slash + 1) return false;
    size_t len = end - s;
    if (len >= n) return false;
    memcpy(out, s, len);
    out[len] = 0;
    if (len > 4 && !strcmp(out + len - 4, ".git")) out[len - 4] = 0;
    return true;
}

/* GET + parse; on error shows the message and returns NULL */
static json *api_get(const char *url, long *status_out, bool show_error) {
    membuf m;
    long st = http_get(url, &m);
    if (status_out) *status_out = st;
    json *j = (st == 200) ? json_parse(m.data) : NULL;
    if (show_error && !j) {
        if (st < 0)
            message(T("Network error", "Errore di rete"),
                    T("%s\n\nCheck that the console is connected to the Internet.",
                      "%s\n\nControlla che la console sia connessa a Internet."), http_error());
        else if (st == 404)
            message(T("Not found", "Non trovato"),
                    T("GitHub returned 404: no such repository or release.",
                      "GitHub risponde 404: repository o release inesistente."));
        else if (st == 403 || st == 429)
            message(T("API limit reached", "Limite API raggiunto"),
                    T("GitHub allows 60 requests per hour without login.\nTry again later.",
                      "GitHub concede 60 richieste l'ora senza login.\nRiprova piu' tardi."));
        else if (st == 200)
            message(T("Error", "Errore"), T("Invalid response from GitHub.", "Risposta di GitHub non valida."));
        else
            message(T("Error", "Errore"), T("GitHub returned HTTP %ld.", "GitHub ha risposto HTTP %ld."), st);
    }
    free(m.data);
    return j;
}

/* ------------------------------------------------------------------ download */

typedef struct { u64 start, last; } dl_ctx;

static int dl_progress(void *ud, int64_t now, int64_t total) {
    dl_ctx *c = ud;
    u64 t = armGetSystemTick();
    if (armTicksToNs(t - c->last) < 100000000ULL) return 0;
    c->last = t;
    if (!appletMainLoop()) { g_quit = true; return 1; }
    padUpdate(&g_pad);
    if (padGetButtonsDown(&g_pad) & HidNpadButton_B) return 1;

    double secs = armTicksToNs(t - c->start) / 1e9;
    double speed = secs > 0 ? now / secs : 0;
    char bar[51];
    int fill = total > 0 ? (int)(50 * now / total) : 0;
    for (int i = 0; i < 50; i++) bar[i] = i < fill ? '#' : '-';
    bar[50] = 0;
    line(8, NULL, " [%s] %3d%%", bar, total > 0 ? (int)(100 * now / total) : 0);
    line(10, NULL, " %s / %s   %s/s", human_size(now), total > 0 ? human_size(total) : "?", human_size(speed));
    consoleUpdate(NULL);
    return 0;
}

static bool download_asset(const char *repo, const char *tag, const json *asset) {
    const char *name = json_str(asset, "name");
    const char *url = json_str(asset, "browser_download_url");
    const char *ext = file_ext(name);
    const char *repo_name = strchr(repo, '/') + 1;
    char dir[512], path[768], fname[256];

    if (!strcasecmp(ext, "nro")) snprintf(dir, sizeof dir, "sdmc:/switch/%s", repo_name);
    else if (!strcasecmp(ext, "nsp")) snprintf(dir, sizeof dir, NSP_DIR);
    else snprintf(dir, sizeof dir, OTHER_DIR);
    safe_filename(fname, sizeof fname, name);
    snprintf(path, sizeof path, "%s/%s", dir, fname);

    installed_t *old = inst_find(repo, ext);
    char old_path[512] = "", old_tag[96] = "";
    if (old) {
        snprintf(old_path, sizeof old_path, "%s", old->path);
        snprintf(old_tag, sizeof old_tag, "%s", old->tag);
    }

    if (!confirm("Download",
                 T("%s  (%s)\nrelease %s of %s\n\nIt will be saved to:\n%s%s%s",
                   "%s  (%s)\nrelease %s di %s\n\nVerra' salvato in:\n%s%s%s"),
                 A(name), human_size(json_num(asset, "size")), A(tag), repo, path,
                 old ? T("\n\nReplaces the tracked version: ", "\n\nSostituisce la versione tracciata: ") : "",
                 old ? A(old_tag) : ""))
        return false;

    mkdirs(dir);
    header("Download");
    line(5, NULL, " %s", A(name));
    footer(T("B: cancel", "B: annulla"));
    consoleUpdate(NULL);

    dl_ctx ctx = { armGetSystemTick(), 0 };
    int r = http_download(url, path, dl_progress, &ctx);
    if (r == 1) {
        if (!g_quit) message("Download", T("Download cancelled.", "Download annullato."));
        return false;
    }
    if (r < 0) {
        message(T("Download failed", "Download fallito"), "%s", http_download_error());
        return false;
    }

    /* update: remove the previous version's file if it had another name */
    if (old && strcmp(old_tag, tag) && old_path[0] && strcmp(old_path, path) && file_exists(old_path))
        remove(old_path);

    inst_record(repo, tag, name, path, ext);

    if (!strcasecmp(ext, "nro"))
        message(T("Done", "Fatto"),
                T("%s saved to\n%s\n\nYou will find it in the Homebrew Menu.",
                  "%s salvato in\n%s\n\nLo trovi nell'Homebrew Menu."), A(name), path);
    else if (!strcasecmp(ext, "nsp"))
        message(T("Done", "Fatto"),
                T("%s saved to\n%s\n\nInstall it with your installer (DBI, etc.).",
                  "%s salvato in\n%s\n\nInstallalo con il tuo installer (DBI, ecc.)."), A(name), path);
    else
        message(T("Done", "Fatto"), T("%s saved to\n%s", "%s salvato in\n%s"), A(name), path);
    return true;
}

/* ------------------------------------------------------------------ assets */

static void screen_assets(const char *repo, const json *release) {
    const char *tag = json_str(release, "tag_name");
    json *assets = json_get(release, "assets");
    int total = json_count(assets);
    const json **list = malloc(sizeof *list * (total ? total : 1));
    bool show_all = false, rebuild = true, dirty = true;
    int count = 0, sel = 0;
    const int rows = 34;

    while (!g_quit) {
        if (rebuild) {
            count = 0;
            for (json *a = assets ? assets->child : NULL; a; a = a->next)
                if (show_all || is_wanted(json_str(a, "name"))) list[count++] = a;
            sel = 0;
            rebuild = false;
            dirty = true;
        }
        u64 k = poll_input();
        if (k & HidNpadButton_B) break;
        if (k & HidNpadButton_Y) { show_all = !show_all; rebuild = true; continue; }
        if (nav(k, count, &sel, rows)) dirty = true;
        if ((k & HidNpadButton_A) && count) {
            download_asset(repo, tag, list[sel]);
            dirty = true;
        }
        if (dirty) {
            header("%s  >  %s", repo, tag);
            line(3, CLR_DIM, T(" %d files (%s)", " %d file (%s)"), count,
                 show_all ? T("all", "tutti") : T("only .nro / .nsp", "solo .nro / .nsp"));
            if (!count)
                line(ROW_LIST + 1, CLR_WARN, "%s",
                     show_all ? T(" No files in this release.", " Nessun file in questa release.")
                              : T(" No .nro/.nsp: press Y to show all files.",
                                  " Nessun .nro/.nsp: premi Y per vedere tutti i file."));
            int top = list_top(sel, rows, count);
            for (int i = top; i < count && i < top + rows; i++) {
                const json *a = list[i];
                const char *name = json_str(a, "name");
                const char *ext = file_ext(name);
                installed_t *it = inst_find(repo, ext);
                bool inst = it && !strcmp(it->tag, tag) && !strcmp(it->asset, name);
                line(ROW_LIST + i - top, i == sel ? CLR_SEL : (inst ? CLR_OK : NULL),
                     " %-52.52s %10s %6d dl %s", A(name), human_size(json_num(a, "size")),
                     (int)json_num(a, "download_count"), inst ? "*" : "");
            }
            footer(T("A: download   Y: all files / nro-nsp only   B: back   +: exit",
                     "A: scarica   Y: tutti i file / solo nro-nsp   B: indietro   +: esci"));
            dirty = false;
        }
        consoleUpdate(NULL);
    }
    free(list);
}

/* ------------------------------------------------------------------ release */

static int wanted_count(const json *release) {
    int n = 0;
    json *assets = json_get(release, "assets");
    for (json *a = assets ? assets->child : NULL; a; a = a->next)
        if (is_wanted(json_str(a, "name"))) n++;
    return n;
}

/* ------------------------------------------------------------------ nro already on the SD */

/* does the file name match an .nro of one of the releases? */
static bool is_release_nro(const char *fname, const json **rel, int count) {
    if (strcasecmp(file_ext(fname), "nro")) return false;
    for (int i = 0; i < count; i++) {
        json *assets = json_get(rel[i], "assets");
        for (json *a = assets ? assets->child : NULL; a; a = a->next)
            if (!strcasecmp(json_str(a, "name"), fname)) return true;
    }
    return false;
}

/* looks in dir (and, if depth > 0, in its subfolders) for an .nro of the releases */
static bool find_nro(const char *dir, int depth, const json **rel, int count, char *path, size_t n,
                     char *fname, size_t fn) {
    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *e;
    bool found = false;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[768];
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        if (stat(full, &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0) found = find_nro(full, depth - 1, rel, count, path, n, fname, fn);
        } else if (is_release_nro(e->d_name, rel, count)) {
            snprintf(path, n, "%s", full);
            snprintf(fname, fn, "%s", e->d_name);
            found = true;
        }
    }
    closedir(d);
    return found;
}

/* If the SD already has an untracked .nro of this repo, adds it to tracking,
   using the NACP version to tell which release it matches. */
static void adopt_existing_nro(const char *repo, const json **rel, int count) {
    char path[768], fname[256], ver[32] = "";
    if (inst_find(repo, "nro")) return;
    if (!find_nro("sdmc:/switch", 1, rel, count, path, sizeof path, fname, sizeof fname)) return;

    bool has_ver = nro_read_version(path, ver, sizeof ver);
    const char *tag = NULL;
    for (int i = 0; has_ver && i < count && !tag; i++)
        if (version_eq(json_str(rel[i], "tag_name"), ver)) tag = json_str(rel[i], "tag_name");

    inst_record(repo, tag ? tag : has_ver ? ver : "?", fname, path, "nro");
    installed_t *it = inst_find(repo, "nro");
    if (it) it->status = 0;

    if (tag)
        message(T("Already on the SD", "Gia' presente"),
                T("Found %s\nversion %s, matches release %s.\n\nAdded to tracking.",
                  "Trovato %s\nversione %s, corrisponde alla release %s.\n\nAggiunto al tracking."),
                path, A(ver), A(tag));
    else if (has_ver)
        message(T("Already on the SD", "Gia' presente"),
                T("Found %s\nversion %s, which matches no release tag.\n\n"
                  "Added to tracking: the update check will flag it as outdated.",
                  "Trovato %s\nversione %s, che non corrisponde a nessun tag delle release.\n\n"
                  "Aggiunto al tracking: il controllo aggiornamenti lo segnalera' da aggiornare."),
                path, A(ver));
    else
        message(T("Already on the SD", "Gia' presente"),
                T("Found %s\nbut it has no version (no NACP).\n\n"
                  "Added to tracking as unknown version.",
                  "Trovato %s\nma non contiene la versione (NACP assente).\n\n"
                  "Aggiunto al tracking come versione sconosciuta."), path);
}

static void screen_repo(const char *repo) {
    char url[512];
    snprintf(url, sizeof url, API "/repos/%s/releases?per_page=50", repo);
    header("%s", repo);
    loading(T("Loading releases of %s...", "Carico le release di %s..."), repo);
    json *root = api_get(url, NULL, true);
    if (!root) return;
    int count = json_count(root);
    if (root->type != JSON_ARRAY || !count) {
        message(repo, T("This repository has no published releases.", "Questo repository non ha release pubblicate."));
        json_free(root);
        return;
    }
    const json **rel = malloc(sizeof *rel * count);
    int n = 0;
    for (json *r = root->child; r; r = r->next) rel[n++] = r;
    adopt_existing_nro(repo, rel, count);

    int sel = 0;
    bool dirty = true;
    const int rows = 24;
    while (!g_quit) {
        u64 k = poll_input();
        if (k & HidNpadButton_B) break;
        if (nav(k, count, &sel, rows)) dirty = true;
        if (k & HidNpadButton_A) { screen_assets(repo, rel[sel]); dirty = true; }
        if (dirty) {
            header("%s", repo);
            line(3, CLR_DIM, " %-22s %-36s %-10s %s", "tag", T("name", "nome"), T("date", "data"), "nro/nsp");
            int top = list_top(sel, rows, count);
            for (int i = top; i < count && i < top + rows; i++) {
                const json *r = rel[i];
                const char *tag = json_str(r, "tag_name");
                bool pre = json_bool(r, "prerelease");
                bool inst = inst_has_tag(repo, tag);
                char date[11];
                snprintf(date, sizeof date, "%s", json_str(r, "published_at"));
                line(ROW_LIST + i - top, i == sel ? CLR_SEL : inst ? CLR_OK : pre ? CLR_WARN : NULL,
                     " %-22.22s %-36.36s %-10s %3d %s%s", A(tag), A(json_str(r, "name")), date,
                     wanted_count(r), pre ? " [pre]" : "", inst ? T(" [installed]", " [installata]") : "");
            }
            line(ROW_LIST + rows + 1, CLR_DIM, "%s", T(" Release notes:", " Note della release:"));
            wrapped(ROW_LIST + rows + 2, ROW_FOOT - 2 - (ROW_LIST + rows + 2), json_str(rel[sel], "body"));
            footer(T("A: release files   B: back   +: exit", "A: file della release   B: indietro   +: esci"));
            dirty = false;
        }
        consoleUpdate(NULL);
    }
    free(rel);
    json_free(root);
}

static void open_repo_prompt(void) {
    static char last[200];
    char in[256], repo[200];
    if (!keyboard(T("owner/repo (e.g. switchbrew/nx-hbmenu)", "owner/repo (es. switchbrew/nx-hbmenu)"), last, in, sizeof in))
        return;
    if (!normalize_repo(in, repo, sizeof repo)) {
        message(T("Invalid format", "Formato non valido"),
                T("Write the repository as owner/repo, for example switchbrew/nx-hbmenu.",
                  "Scrivi il repository come owner/repo, per esempio switchbrew/nx-hbmenu."));
        return;
    }
    snprintf(last, sizeof last, "%s", repo);
    screen_repo(repo);
}

/* ------------------------------------------------------------------ search */

typedef struct {
    const json *r;
    char date[24];   /* published_at ISO 8601: comparable as a string */
    char tag[96];
    int state;       /* 1 = ok, 2 = no release, -1 = error */
    int order;       /* original position, for a stable sort */
} search_hit;

static int cmp_hit(const void *a, const void *b) {
    const search_hit *x = a, *y = b;
    int c = strcmp(y->date, x->date); /* newest first, undated last */
    return c ? c : x->order - y->order;
}

static void screen_search(void) {
    static char last[128];
    char q[128], url[512];
    if (!keyboard(T("Repository name to search", "Nome del repository da cercare"), last, q, sizeof q)) return;
    snprintf(last, sizeof last, "%s", q);

    char *esc = http_escape(q);
    snprintf(url, sizeof url, API "/search/repositories?q=%s+in:name&sort=updated&order=desc&per_page=50", esc ? esc : "");
    free(esc);
    header(T("Search: %s", "Cerca: %s"), q);
    loading(T("Searching \"%s\" on GitHub...", "Cerco \"%s\" su GitHub..."), q);
    json *root = api_get(url, NULL, true);
    if (!root) return;

    json *items = json_get(root, "items");
    int count = json_count(items);
    if (!count) {
        message(T("Search", "Cerca"), T("No repository found for \"%s\".", "Nessun repository trovato per \"%s\"."), A(q));
        json_free(root);
        return;
    }
    search_hit *list = calloc(count, sizeof *list);
    int n = 0;
    for (json *it = items->child; it; it = it->next, n++) { list[n].r = it; list[n].order = n; }

    /* latest release of every result (prereleases included), then sort by date */
    bool limited = false;
    for (int i = 0; i < count && !g_quit; i++) {
        long st;
        const char *full = json_str(list[i].r, "full_name");
        loading("Release %d/%d: %s", i + 1, count, full);
        snprintf(url, sizeof url, API "/repos/%s/releases?per_page=1", full);
        json *arr = api_get(url, &st, false);
        if (arr && arr->child) {
            snprintf(list[i].date, sizeof list[i].date, "%s", json_str(arr->child, "published_at"));
            snprintf(list[i].tag, sizeof list[i].tag, "%s", json_str(arr->child, "tag_name"));
            list[i].state = 1;
        } else if (arr) {
            list[i].state = 2;            /* no release */
        } else {
            list[i].state = -1;           /* error */
            if (st == 403 || st == 429) { limited = true; break; }
        }
        json_free(arr);
    }
    qsort(list, count, sizeof *list, cmp_hit);
    if (limited)
        message(T("API limit reached", "Limite API raggiunto"),
                T("GitHub allows 60 requests per hour without login.\n"
                  "Some results are missing the latest release date and are at the bottom of the list.",
                  "GitHub concede 60 richieste l'ora senza login.\n"
                  "Alcuni risultati non hanno la data dell'ultima release e sono in fondo alla lista."));

    int sel = 0;
    bool dirty = true;
    const int rows = 30;
    while (!g_quit) {
        u64 k = poll_input();
        if (k & HidNpadButton_B) break;
        if (nav(k, count, &sel, rows)) dirty = true;
        if (k & HidNpadButton_A) { screen_repo(json_str(list[sel].r, "full_name")); dirty = true; }
        if (dirty) {
            header(T("Search: %s", "Cerca: %s"), q);
            line(3, CLR_DIM, " %-40s %-16s %-10s %s", "repository", T("latest release", "ultima release"),
                 T("date", "data"), T("stars", "stelle"));
            int top = list_top(sel, rows, count);
            for (int i = top; i < count && i < top + rows; i++) {
                const search_hit *h = &list[i];
                char date[11];
                snprintf(date, sizeof date, "%s", h->date);
                const char *tag = h->state == 1 ? A(h->tag) : h->state == 2 ? T("none", "nessuna") : "?";
                line(ROW_LIST + i - top, i == sel ? CLR_SEL : h->state == 1 ? NULL : CLR_DIM,
                     " %-40.40s %-16.16s %-10s %6d", A(json_str(h->r, "full_name")), tag, date,
                     (int)json_num(h->r, "stargazers_count"));
            }
            const json *r = list[sel].r;
            line(ROW_LIST + rows + 1, CLR_DIM, " %s  -  %s", A(json_str(r, "language")),
                 A(json_str(r, "html_url")));
            wrapped(ROW_LIST + rows + 2, ROW_FOOT - 2 - (ROW_LIST + rows + 2), json_str(r, "description"));
            footer(T("A: open releases   B: back   +: exit", "A: apri release   B: indietro   +: esci"));
            dirty = false;
        }
        consoleUpdate(NULL);
    }
    free(list);
    json_free(root);
}

/* ------------------------------------------------------------------ installed */

static void check_updates(void) {
    for (int i = 0; i < g_inst_count; i++) g_inst[i].status = 0;
    for (int i = 0; i < g_inst_count && !g_quit; i++) {
        installed_t *it = &g_inst[i];
        /* same repo already checked in this round? */
        int j;
        for (j = 0; j < i; j++)
            if (!strcasecmp(g_inst[j].repo, it->repo)) break;
        if (j < i) {
            if (g_inst[j].status < 0) { it->status = -1; continue; }
            snprintf(it->latest, sizeof it->latest, "%s", g_inst[j].latest);
        } else {
            char url[512];
            long st;
            loading(T("Checking %d/%d: %s", "Controllo %d/%d: %s"), i + 1, g_inst_count, it->repo);
            snprintf(url, sizeof url, API "/repos/%s/releases/latest", it->repo);
            json *r = api_get(url, &st, false);
            if (!r && st == 404) { /* prereleases only: take the newest */
                snprintf(url, sizeof url, API "/repos/%s/releases?per_page=1", it->repo);
                json *arr = api_get(url, &st, false);
                if (arr && arr->child) { r = arr->child; arr->child = NULL; }
                json_free(arr);
            }
            if (!r) {
                it->status = -1;
                if (st == 403 || st == 429) {
                    message(T("API limit reached", "Limite API raggiunto"),
                            T("GitHub allows 60 requests per hour without login.\nCheck stopped at %s.",
                              "GitHub concede 60 richieste l'ora senza login.\nControllo interrotto a %s."),
                            it->repo);
                    return;
                }
                continue;
            }
            snprintf(it->latest, sizeof it->latest, "%s", json_str(r, "tag_name"));
            json_free(r);
        }
        it->status = version_eq(it->latest, it->tag) ? 1 : 2;
    }
}

static void update_entry(int idx) {
    installed_t *it = &g_inst[idx];
    char repo[160], ext[8], url[512];
    snprintf(repo, sizeof repo, "%s", it->repo);
    snprintf(ext, sizeof ext, "%s", it->ext);

    char *esc = http_escape(it->latest);
    snprintf(url, sizeof url, API "/repos/%s/releases/tags/%s", repo, esc ? esc : "");
    free(esc);
    loading(T("Loading release %s...", "Carico la release %s..."), it->latest);
    json *rel = api_get(url, NULL, true);
    if (!rel) return;

    json *assets = json_get(rel, "assets");
    json *match = NULL;
    int n = 0;
    for (json *a = assets ? assets->child : NULL; a; a = a->next)
        if (!strcasecmp(file_ext(json_str(a, "name")), ext)) { match = a; n++; }

    if (n == 1)
        download_asset(repo, json_str(rel, "tag_name"), match);
    else if (n > 1)
        screen_assets(repo, rel); /* several candidates: the user chooses */
    else
        message(T("Update", "Aggiornamento"), T("Release %s contains no .%s file.", "La release %s non contiene file .%s."),
                A(json_str(rel, "tag_name")), ext);
    json_free(rel);
}

static void screen_installed(void) {
    int sel = 0;
    bool dirty = true;
    const int rows = 36;
    while (!g_quit) {
        u64 k = poll_input();
        if (k & HidNpadButton_B) break;
        if (nav(k, g_inst_count, &sel, rows)) dirty = true;
        if (k & HidNpadButton_X) { check_updates(); dirty = true; }
        if ((k & HidNpadButton_A) && g_inst_count) {
            if (g_inst[sel].status == 2) update_entry(sel);
            else screen_repo(g_inst[sel].repo);
            dirty = true;
        }
        if ((k & HidNpadButton_Y) && g_inst_count) { screen_repo(g_inst[sel].repo); dirty = true; }
        if ((k & HidNpadButton_Minus) && g_inst_count) {
            if (confirm(T("Remove", "Rimuovi"),
                        T("Stop tracking %s (.%s)?\n\nThe file on the SD is not deleted:\n%s",
                          "Smettere di tracciare %s (.%s)?\n\nIl file sulla SD non viene cancellato:\n%s"),
                        g_inst[sel].repo, g_inst[sel].ext, g_inst[sel].path)) {
                inst_remove(sel);
                if (sel >= g_inst_count && sel > 0) sel--;
            }
            dirty = true;
        }
        if (dirty) {
            header("%s", T("Installed", "Installati"));
            int updates = 0;
            for (int i = 0; i < g_inst_count; i++) updates += g_inst[i].status == 2;
            line(3, CLR_DIM, " %-36s %-4s %-16s %-16s", "repository", T("type", "tipo"), T("installed", "installata"),
                 T("latest", "ultima"));
            if (!g_inst_count)
                line(ROW_LIST + 1, CLR_WARN, "%s",
                     T(" Nothing yet: download something from a release.", " Ancora niente: scarica qualcosa da una release."));
            int top = list_top(sel, rows, g_inst_count);
            for (int i = top; i < g_inst_count && i < top + rows; i++) {
                installed_t *it = &g_inst[i];
                const char *st = it->status == 2  ? T("UPDATE", "AGGIORNA")
                                 : it->status == 1 ? "ok"
                                 : it->status < 0  ? T("error", "errore")
                                                   : "";
                const char *clr = it->status == 2 ? CLR_WARN : it->status < 0 ? CLR_ERR : it->status == 1 ? CLR_OK : NULL;
                line(ROW_LIST + i - top, i == sel ? CLR_SEL : clr, " %-36.36s %-4.4s %-16.16s %-16.16s %s",
                     it->repo, it->ext, A(it->tag), it->status ? A(it->latest) : "-", st);
            }
            if (updates)
                line(ROW_FOOT - 2, CLR_WARN,
                     updates == 1 ? T(" %d update available", " %d aggiornamento disponibile")
                                  : T(" %d updates available", " %d aggiornamenti disponibili"),
                     updates);
            footer(T("X: check updates   A: update/open   Y: releases   -: remove   B: back",
                     "X: controlla aggiornamenti   A: aggiorna/apri   Y: release   -: rimuovi   B: indietro"));
            dirty = false;
        }
        consoleUpdate(NULL);
    }
}

/* ------------------------------------------------------------------ menu */

static void screen_main(void) {
    const char *items[] = {
        T("Open repository (owner/repo)", "Apri repository (owner/repo)"),
        T("Search repositories by name", "Cerca repository per nome"),
        T("Installed and updates", "Installati e aggiornamenti"),
    };
    const int count = 3;
    int sel = 0;
    bool dirty = true;

    while (!g_quit) {
        u64 k = poll_input();
        if (nav(k, count, &sel, 1)) dirty = true;
        if (k & HidNpadButton_A) {
            if (sel == 0) open_repo_prompt();
            else if (sel == 1) screen_search();
            else screen_installed();
            dirty = true;
        }
        if (dirty) {
            header("Menu");
            for (int i = 0; i < count; i++)
                line(ROW_LIST + 1 + i * 2, i == sel ? CLR_SEL : NULL, "   %s", items[i]);
            line(ROW_LIST + 9, CLR_DIM, T("   %d apps tracked", "   %d app tracciate"), g_inst_count);
            line(ROW_LIST + 11, CLR_DIM, "   .nro  -> sdmc:/switch/<repo>/");
            line(ROW_LIST + 12, CLR_DIM, "   .nsp  -> " NSP_DIR "/");
            line(ROW_LIST + 13, CLR_DIM, "   %s -> " OTHER_DIR "/", T("other", "altro"));
            footer(T("A: select   +: exit", "A: seleziona   +: esci"));
            dirty = false;
        }
        consoleUpdate(NULL);
    }
}

int main(int argc, char **argv) {
    detect_language();
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
    socketInitializeDefault();
    http_init();

    data_migrate();
    inst_load();

    screen_main();

    http_exit();
    socketExit();
    consoleExit(NULL);
    return 0;
}

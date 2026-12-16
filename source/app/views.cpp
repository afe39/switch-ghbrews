#include "views.hpp"

#include <strings.h>
#include <sys/stat.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "dlog.h"
#include "installed.h"
#include "json.h"
#include "media.hpp"
#include "store.hpp"

/* ------------------------------------------------------------------ RepoView */

RepoView::RepoView(const std::string& repo) : repo(repo) {
    getAppletFrameItem()->title = repo;
    onSelect = [this](int i) { this->present(new AssetsView(this->repo, releases[i])); };
    // R: la release selezionata è quella installata (come "Cambia release" negli Installati)
    registerAction("Cambia release", brls::BUTTON_RB, [this](brls::View*) {
        retagFocused();
        return true;
    }, true);
    store::listen(alive, [this]() { refresh(); });
    media::requestNow(repo);
    media::listen(alive, [this]() { updateHeader(); });
    updateHeader();
    load();
}

void RepoView::updateHeader() {
    std::string text;
    if (!media::ready(repo)) {
        text = "Carico la descrizione...";
    } else {
        std::string d = media::description(repo), s = media::summary(repo);
        text = d;
        if (!s.empty() && s != d) text += (text.empty() ? "" : "\n\n") + s;
        if (text.empty()) text = "Nessuna descrizione.";
    }
    setHeader(repo, text);
}

void RepoView::load() {
    setLoading("Carico le release...");
    struct R {
        gh::Status st;
        std::vector<gh::Release> list;
    };
    std::string r = repo;
    runAsync<R>(
        alive,
        [r]() {
            R res;
            res.st = gh::releases(r, res.list);
            return res;
        },
        [this](R& res) {
            if (!res.st.ok) {
                setEmpty(res.st.error);
                return;
            }
            releases = res.list;
            refresh();
            store::adoptExisting(alive, repo, releases);
        });
}

void RepoView::retagFocused() {
    int row = focusedRow();
    if (row < 0 || row >= (int)releases.size()) return;
    std::string tag = releases[row].tag;
    // voci tracciate di questo repo (.nro, .nsp, ...)
    std::vector<std::string> exts;
    for (int i = 0; i < g_inst_count; i++)
        if (!strcasecmp(g_inst[i].repo, repo.c_str())) exts.push_back(g_inst[i].ext);
    if (exts.empty()) return;
    std::string r = repo;
    if (exts.size() == 1) {
        installed_t* it = inst_find(r.c_str(), exts[0].c_str());
        if (!it || tag == it->tag) return;
        std::string ext = exts[0];
        showConfirm("Segnare " + tag + " come release installata di " + r + " (." + ext + ")?\n\nAdesso: " + it->tag,
                    "Conferma", [r, ext, tag]() { store::retag(r, ext, tag); });
        return;
    }
    // più voci: si sceglie quale (la scelta stessa fa da conferma)
    std::vector<std::string> labels;
    for (auto& e : exts) {
        installed_t* it = inst_find(r.c_str(), e.c_str());
        labels.push_back("." + e + "   adesso " + std::string(it ? it->tag : "?"));
    }
    Alive a = alive;
    auto* dd = new brls::Dropdown(
        "Installata " + tag + ": quale file?", labels, [](int) {}, 0,
        [a, exts, r, tag](int sel) {
            if (!*a || sel < 0 || sel >= (int)exts.size()) return;
            store::retag(r, exts[sel], tag);
        });
    brls::Application::pushActivity(new brls::Activity(dd));
}

void RepoView::refresh() {
    if (releases.empty()) {
        setEmpty("Questo repository non ha release pubblicate.");
        return;
    }
    std::vector<Row> rows;
    for (auto& r : releases) {
        int wanted = 0;
        for (auto& a : r.assets) wanted += gh::isWanted(a.name);
        bool inst = inst_has_tag(repo.c_str(), r.tag.c_str());
        Row row;
        row.title = r.tag + (r.name.empty() || r.name == r.tag ? "" : "  -  " + r.name);
        row.subtitle = r.date + "   " + std::to_string(r.assets.size()) + " file, " + std::to_string(wanted) +
                       " nro/nsp";
        if (inst) { row.detail = "installata"; row.tone = Tone::OK; }
        else if (r.prerelease) { row.detail = "prerelease"; row.tone = Tone::WARN; }
        rows.push_back(row);
    }
    bool tracked = false;
    for (int i = 0; i < g_inst_count && !tracked; i++) tracked = !strcasecmp(g_inst[i].repo, repo.c_str());
    setStatus(std::to_string(releases.size()) + " release" +
              (tracked ? "   R: segna la selezionata come installata" : ""));
    setRows(rows);
}

/* ------------------------------------------------------------------ AssetsView */

// nome senza numeri di versione: "app-v1.2.3.nro" e "app-v1.3.0.nro" diventano uguali
static std::string nameKey(const std::string& name) {
    std::string s, out;
    for (char c : name) s += (char)std::tolower((unsigned char)c);
    for (size_t i = 0; i < s.size();) {
        bool v = s[i] == 'v' && i + 1 < s.size() && std::isdigit((unsigned char)s[i + 1]) &&
                 (i == 0 || !std::isalpha((unsigned char)s[i - 1]));
        if (v || std::isdigit((unsigned char)s[i])) {
            i += v ? 1 : 0;
            while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
            continue;
        }
        if (std::isalnum((unsigned char)s[i])) out += s[i];
        i++;
    }
    return out;
}

// 2 = stesso nome, 1 = stesso nome a meno della versione, 0 = diverso
static int sameAsInstalled(const std::string& asset, const std::string& installed) {
    if (installed.empty()) return 0;
    if (!strcasecmp(asset.c_str(), installed.c_str())) return 2;
    return nameKey(asset) == nameKey(installed) ? 1 : 0;
}

AssetsView::AssetsView(const std::string& repo, const gh::Release& release, const std::string& preferName)
    : repo(repo), release(release), preferName(preferName) {
    getAppletFrameItem()->title = repo + "  " + release.tag;
    onSelect = [this](int i) {
        if (visible.empty()) return;
        store::download(this->repo, this->release.tag, this->release.assets[visible[i]]);
    };
    registerAction("Tutti i file", brls::BUTTON_Y, [this](brls::View*) {
        showAll = !showAll;
        refresh();
        return true;
    });
    store::listen(alive, [this]() { refresh(); });
    refresh();
}

void AssetsView::refresh() {
    visible.clear();
    for (size_t i = 0; i < release.assets.size(); i++)
        if (showAll || gh::isWanted(release.assets[i].name)) visible.push_back((int)i);
    // il file corrispondente all'installato in cima
    std::stable_sort(visible.begin(), visible.end(), [this](int a, int b) {
        return sameAsInstalled(release.assets[a].name, preferName) > sameAsInstalled(release.assets[b].name, preferName);
    });

    std::string notes = firstLines(release.body, 3, 110);
    setStatus((showAll ? "Tutti i file" : "Solo .nro / .nsp (Y per vedere tutti i file)") +
              (notes.empty() ? "" : "\n\n" + notes));

    if (visible.empty()) {
        setEmpty(showAll ? "Nessun file in questa release." : "Nessun .nro/.nsp: premi Y per vedere tutti i file.");
        return;
    }
    std::vector<Row> rows;
    for (int i : visible) {
        const gh::Asset& a = release.assets[i];
        std::string ext = gh::fileExt(a.name);
        installed_t* it = inst_find(repo.c_str(), ext.c_str());
        bool inst = it && release.tag == it->tag && a.name == it->asset;
        Row row;
        row.title = a.name;
        row.subtitle = gh::humanSize(a.size) + "   " + std::to_string(a.downloads) + " download   -> " +
                       gh::destDir(repo, a.name) + "/";
        if (inst) { row.detail = "installato"; row.tone = Tone::OK; }
        else if (sameAsInstalled(a.name, preferName)) { row.detail = "come l'installato"; row.tone = Tone::OK; }
        rows.push_back(row);
    }
    setRows(rows);
}

/* ------------------------------------------------------------------ PopularTab */

namespace {
std::vector<gh::RepoHit> g_pop;
std::vector<gh::RepoHit> g_popLive;  // ricerca in corso: i repo già verificati, in ordine
bool g_popLoading = false, g_popLoaded = false;
std::string g_popProgress;
std::string g_popSaved;  // quando è stata fatta l'ultima ricerca ("" se mai)
PopularTab* g_popTab = nullptr;
Alive g_popForever = makeAlive();

// Quello che la lista mostra: durante una ricerca i repo nuovi appena ce n'è almeno
// uno, altrimenti l'ultima lista completa.
const std::vector<gh::RepoHit>& popShown() { return g_popLoading && !g_popLive.empty() ? g_popLive : g_pop; }

// L'ultima lista dei popolari resta su file: si rifà la ricerca solo con X.
const char* POP_CACHE = GHB_DATA_DIR "/popular.json";

bool loadPopCache() {
    FILE* f = fopen(POP_CACHE, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string buf(len > 0 ? len : 0, '\0');
    buf.resize(fread(&buf[0], 1, buf.size(), f));
    fclose(f);

    json* root = json_parse(buf.c_str());
    if (!root) return false;
    std::vector<gh::RepoHit> hits;
    json* arr = json_get(root, "repos");
    for (json* e = arr ? arr->child : nullptr; e; e = e->next) {
        gh::RepoHit h;
        h.fullName = json_str(e, "name");
        h.description = json_str(e, "description");
        h.language = json_str(e, "language");
        h.url = json_str(e, "url");
        h.stars = (int)json_num(e, "stars");
        h.relTag = json_str(e, "relTag");
        h.relDate = json_str(e, "relDate");
        h.relState = (int)json_num(e, "relState");
        if (!h.fullName.empty()) hits.push_back(h);
    }
    std::string saved = json_str(root, "saved");
    int version = (int)json_num(root, "version");
    json_free(root);
    // versione 2: solo repo con .nro/.nsp nell'ultima release; le liste vecchie si rifanno
    if (version != 2) return false;
    if (hits.empty()) return false;
    g_pop = hits;
    g_popSaved = saved;
    return true;
}

void writeKey(FILE* f, const char* key, const std::string& value, bool first = false) {
    fprintf(f, "%s\"%s\":", first ? "" : ",", key);
    json_write_str(f, value.c_str());
}

void savePopCache() {
    std::string tmp = std::string(POP_CACHE) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    fputs("{\"version\":2", f);
    writeKey(f, "saved", g_popSaved);
    fputs(",\"repos\":[\n", f);
    for (size_t i = 0; i < g_pop.size(); i++) {
        const gh::RepoHit& h = g_pop[i];
        fputs("  {", f);
        writeKey(f, "name", h.fullName, true);
        writeKey(f, "description", h.description);
        writeKey(f, "language", h.language);
        writeKey(f, "url", h.url);
        writeKey(f, "relTag", h.relTag);
        writeKey(f, "relDate", h.relDate);
        fprintf(f, ",\"stars\":%d,\"relState\":%d}%s\n", h.stars, h.relState, i + 1 < g_pop.size() ? "," : "");
    }
    fputs("]}\n", f);
    if (fclose(f) == 0) {
        remove(POP_CACHE);
        rename(tmp.c_str(), POP_CACHE);
    } else {
        remove(tmp.c_str());
    }
}

std::string nowText() {
    time_t t = time(nullptr);
    struct tm* lt = localtime(&t);
    char b[32] = "";
    if (lt) strftime(b, sizeof b, "%d/%m/%Y %H:%M", lt);
    return b;
}
}  // namespace

PopularTab::PopularTab() {
    g_popTab = this;
    store::listen(alive, [this]() { refresh(); });
    onSelect = [this](int i) {
        const auto& list = popShown();
        if (i >= 0 && i < (int)list.size()) this->present(new RepoView(list[i].fullName));
    };
    registerAction("Aggiorna", brls::BUTTON_X, [this](brls::View*) {
        load();
        return true;
    });
    if (!g_popLoaded && !g_popLoading) {
        // prima volta in questa sessione: l'ultima lista salvata, altrimenti la ricerca
        if (loadPopCache()) {
            g_popLoaded = true;
            refresh();
        } else {
            load();
        }
    } else {
        refresh();
    }
}

PopularTab::~PopularTab() {
    if (g_popTab == this) g_popTab = nullptr;
}

void PopularTab::load() {
    if (g_popLoading) return;
    g_popLoading = true;
    g_popLive.clear();
    g_popProgress = "Cerco gli homebrew più popolari su GitHub...";
    refresh();
    struct R {
        gh::Status st;
        std::vector<gh::RepoHit> hits;
    };
    runAsync<R>(
        g_popForever,
        []() {
            R r;
            r.st = gh::popular(r.hits, [](int i, int n, const std::string& name) {
                std::string p = "Ultima release " + std::to_string(i) + "/" + std::to_string(n) + ": " + name;
                brls::sync([p]() {
                    g_popProgress = p;
                    if (g_popTab) g_popTab->refresh();
                });
            }, [](const gh::RepoHit& h) {
                brls::sync([h]() {
                    g_popLive.push_back(h);
                    if (g_popTab) g_popTab->refresh();
                });
            });
            return r;
        },
        [](R& r) {
            g_popLoading = false;
            g_popLive.clear();
            if (r.st.ok) {
                g_popLoaded = true;
                g_pop = r.hits;
                g_popSaved = nowText();
                savePopCache();
            }
            if (!r.st.ok) showMessage(r.st.error);
            else if (!r.st.error.empty()) showMessage(r.st.error + "\nAlcuni repository non hanno l'ultima release.");
            if (g_popTab) g_popTab->refresh();
        });
}

void PopularTab::refresh() {
    const auto& list = popShown();
    if (list.empty()) {
        setStatus("");
        setLoading(g_popLoading ? g_popProgress : "Nessun risultato. Premi X per riprovare.");
        return;
    }
    std::vector<Row> rows;
    for (auto& h : list) {
        Row r;
        r.title = h.fullName;
        r.media = h.fullName;
        r.subtitle = h.description.empty() ? h.language : h.description;
        r.detail = std::to_string(h.stars) + " stelle";
        // già tracciato? (una qualunque voce del repo: .nro, .nsp, ...)
        const installed_t* mine = nullptr;
        for (int i = 0; i < g_inst_count && !mine; i++)
            if (!strcasecmp(g_inst[i].repo, h.fullName.c_str())) mine = &g_inst[i];
        if (mine) {
            r.detail += "   installato " + std::string(mine->tag);
            if (h.relState == 1 && h.relTag != mine->tag) {
                r.detail += " -> " + h.relTag;
                r.tone = Tone::WARN;
            } else {
                r.tone = Tone::OK;
            }
        } else if (h.relState == 1) {
            r.detail += "   " + h.relTag + "   " + h.relDate;
        } else if (h.relState == 2) {
            r.detail += "   nessuna release";
            r.tone = Tone::DIM;
        }
        rows.push_back(r);
    }
    setStatus(g_popLoading ? g_popProgress
                           : "Homebrew Switch per stelle" +
                                 (g_popSaved.empty() ? std::string() : ", aggiornati il " + g_popSaved) +
                                 ".   X: aggiorna");
    setRows(rows);
}

/* ------------------------------------------------------------------ SearchTab */

// lo stato della ricerca sopravvive alla tab (borealis può ricrearla)
namespace {
std::string g_query, g_progress;
std::vector<gh::RepoHit> g_hits;
int g_total = 0;
bool g_searching = false;
SearchTab* g_searchTab = nullptr;
Alive g_forever = makeAlive();
}  // namespace

SearchTab::SearchTab() {
    g_searchTab = this;
    onSelect = [this](int i) {
        if (i == 0) ask();
        else this->present(new RepoView(g_hits[i - 1].fullName));
    };
    registerAction("Cerca", brls::BUTTON_Y, [this](brls::View*) {
        ask();
        return true;
    });
    refresh();
}

SearchTab::~SearchTab() {
    if (g_searchTab == this) g_searchTab = nullptr;
}

void SearchTab::ask() {
    if (g_searching) return;
    askText("Nome del repository, owner/repo o link github.com", g_query, [](std::string q) {
        if (!g_searchTab) return;
        // con una "/" è un repository preciso: lo apre direttamente
        std::string repo;
        if (q.find('/') != std::string::npos) {
            if (!gh::normalizeRepo(q, repo)) {
                showMessage("Scrivi il repository come owner/repo,\nper esempio switchbrew/nx-hbmenu.");
                return;
            }
            g_query = repo;
            g_searchTab->refresh();
            g_searchTab->present(new RepoView(repo));
            return;
        }
        g_searchTab->run(q);
    });
}

void SearchTab::run(const std::string& query) {
    g_query = query;
    g_hits.clear();
    g_searching = true;
    g_progress = "Cerco \"" + query + "\" su GitHub...";
    refresh();

    struct R {
        gh::Status st;
        std::vector<gh::RepoHit> hits;
        int total = 0;
    };
    runAsync<R>(
        g_forever,
        [query]() {
            R r;
            r.st = gh::search(query, r.hits, r.total, [](int i, int n, const std::string& name) {
                std::string p = "Ultima release " + std::to_string(i) + "/" + std::to_string(n) + ": " + name;
                brls::sync([p]() {
                    g_progress = p;
                    if (g_searchTab) g_searchTab->refresh();
                });
            });
            return r;
        },
        [](R& r) {
            g_searching = false;
            g_hits = r.hits;
            g_total = r.total;
            g_progress.clear();
            if (!r.st.ok) showMessage(r.st.error);
            else if (!r.st.error.empty())
                showMessage(r.st.error + "\nAlcuni risultati non hanno la data dell'ultima release e sono in fondo.");
            if (g_searchTab) g_searchTab->refresh();
        });
}

void SearchTab::refresh() {
    std::vector<Row> rows;
    Row head;
    head.title = g_searching ? "Ricerca in corso..." : "Cerca o apri un repository";
    head.subtitle = g_query.empty() ? "Un nome da cercare, oppure owner/repo o un link github.com da aprire"
                                    : "Ultima: " + g_query;
    rows.push_back(head);

    for (auto& h : g_hits) {
        Row r;
        r.title = h.fullName;
        r.media = h.fullName;
        r.subtitle = h.description.empty() ? h.language : h.description;
        if (h.relState == 1) r.detail = h.relTag + "   " + h.relDate;
        else if (h.relState == 2) { r.detail = "nessuna release"; r.tone = Tone::DIM; }
        else { r.detail = "?"; r.tone = Tone::DIM; }
        r.detail += "   " + std::to_string(h.stars) + " stelle";
        rows.push_back(r);
    }
    if (g_searching) setStatus(g_progress);
    else if (!g_query.empty())
        setStatus(std::to_string(g_total) + " risultati, " + std::to_string(g_hits.size()) +
                  " con .nro/.nsp tra i primi 50, ordinati per data dell'ultima release");
    else setStatus("");
    setRows(rows);
}

/* ------------------------------------------------------------------ InstalledTab */

InstalledTab::InstalledTab() {
    onSelect = [this](int row) {
        if (row == 0) { this->present(new ScanView()); return; }
        if (row == 1) { checkUpdates(); return; }
        if (row == 2 && hasDownloadRow) { store::showDownload(); return; }
        int i = entryAt(row);
        if (i < 0) return;
        if (g_inst[i].status == 2) {
            std::string installedName = g_inst[i].asset;
            store::updateEntry(alive, i, [this, installedName](const std::string& repo, const gh::Release& rel) {
                this->present(new AssetsView(repo, rel, installedName));
            });
        } else {
            this->present(new RepoView(g_inst[i].repo));
        }
    };
    registerAction("Aggiornamenti", brls::BUTTON_X, [this](brls::View*) {
        checkUpdates();
        return true;
    });
    registerAction("Azioni", brls::BUTTON_Y, [this](brls::View*) {
        showActions();
        return true;
    });
    // scorciatoie: attive ma non mostrate nella barra (non ci starebbero)
    registerAction("Cambia release", brls::BUTTON_RB, [this](brls::View*) {
        runAction(ACT_RETAG, entryAt(focusedRow()));
        return true;
    }, true);
    registerAction("Avvia", brls::BUTTON_RT, [this](brls::View*) {
        runAction(ACT_LAUNCH, entryAt(focusedRow()));
        return true;
    }, true);
    registerAction("Rimuovi", brls::BUTTON_BACK, [this](brls::View*) {
        runAction(ACT_REMOVE, entryAt(focusedRow()));
        return true;
    }, true);
    store::listen(alive, [this]() { refresh(); });
    store::listenDownloads(alive, [this]() { updateDownloadRow(); });
    refresh();
}

bool InstalledTab::canLaunch() {
#ifdef __SWITCH__
    return envHasNextLoad();  // solo se lanciati da hbmenu
#else
    return false;
#endif
}

// menu delle azioni sulla voce selezionata
void InstalledTab::showActions() {
    int i = entryAt(focusedRow());
    if (i < 0) return;
    std::vector<std::string> labels;
    std::vector<int> ids;
    if (canLaunch() && !strcasecmp(g_inst[i].ext, "nro")) { labels.push_back("Avvia"); ids.push_back(ACT_LAUNCH); }
    labels.push_back("Release");
    ids.push_back(ACT_RELEASES);
    labels.push_back("Cambia release");
    ids.push_back(ACT_RETAG);
    labels.push_back("Rimuovi dal tracking");
    ids.push_back(ACT_REMOVE);

    // la voce si ritrova per nome: la lista può cambiare mentre il menu è aperto
    std::string repo = g_inst[i].repo, ext = g_inst[i].ext;
    Alive a = alive;
    auto* dd = new brls::Dropdown(
        repo + " (." + ext + ")", labels, [](int) {}, 0,
        // eseguita a menu chiuso, così dialog e pagine nuove non si incrociano con la sua chiusura
        [this, a, ids, repo, ext](int sel) {
            if (!*a || sel < 0 || sel >= (int)ids.size()) return;
            installed_t* it = inst_find(repo.c_str(), ext.c_str());
            if (it) runAction(ids[sel], (int)(it - g_inst));
        });
    brls::Application::pushActivity(new brls::Activity(dd));
}

void InstalledTab::runAction(int action, int i) {
    if (i < 0 || i >= g_inst_count) return;
    std::string repo = g_inst[i].repo, ext = g_inst[i].ext, path = g_inst[i].path;
    switch (action) {
        case ACT_RELEASES:
            this->present(new RepoView(repo));
            break;

        case ACT_RETAG: {
            auto* picker = new ReleasePickerView(repo, path, nullptr);
            Alive pa = picker->alive;
            picker->setOnPick([repo, ext, picker, pa](const std::string& tag) {
                store::retag(repo, ext, tag);
                if (*pa) picker->dismiss();
            });
            this->present(picker);
            break;
        }

        case ACT_LAUNCH: {
#ifdef __SWITCH__
            // si chiude l'app e l'hbloader carica il file scelto
            if (!canLaunch()) return;
            if (strcasecmp(ext.c_str(), "nro") != 0) {
                showMessage("Si possono avviare solo gli .nro.");
                return;
            }
            struct stat stt;
            if (stat(path.c_str(), &stt) != 0) {
                showMessage("Il file non c'è più:\n" + path);
                return;
            }
            std::string warn = store::downloadsPending() ? "\n\nI download in corso verranno interrotti." : "";
            showConfirm("Chiudere GH Browser e avviare " + repo + "?\n\n" + path + warn, "Avvia", [path]() {
                std::string argv = "\"" + path + "\"";
                Result rc = envSetNextLoad(path.c_str(), argv.c_str());
                if (R_FAILED(rc)) {
                    showMessage("Avvio non riuscito (errore " + std::to_string(R_DESCRIPTION(rc)) + ").");
                    return;
                }
                dlog("avvio %s", path.c_str());
                brls::Application::quit();
            });
#endif
            break;
        }

        case ACT_REMOVE:
            showConfirm("Smettere di tracciare " + repo + " (." + ext + ")?\n\nIl file sulla SD non viene cancellato:\n" +
                            path,
                        "Rimuovi", [repo, ext]() {
                            for (int j = 0; j < g_inst_count; j++)
                                if (repo == g_inst[j].repo && ext == g_inst[j].ext) { inst_remove(j); break; }
                            store::changed();
                        });
            break;
    }
}

// "   ultimo controllo GG/MM/AAAA HH:MM" (il più recente tra le voci), vuoto se mai controllato
std::string InstalledTab::lastCheckText() {
    std::string last;
    for (int i = 0; i < g_inst_count; i++)
        if (strcmp(g_inst[i].checked, last.c_str()) > 0) last = g_inst[i].checked;
    if (last.size() < 16) return "";
    // AAAA-MM-GG HH:MM -> GG/MM/AAAA HH:MM
    return "   ultimo controllo " + last.substr(8, 2) + "/" + last.substr(5, 2) + "/" + last.substr(0, 4) + " " +
           last.substr(11, 5);
}

int InstalledTab::entryAt(int row) const {
    int i = row - actionRows;
    return (row >= actionRows && i < g_inst_count) ? i : -1;
}

bool InstalledTab::downloadRow(Row& out) const {
    store::DownloadInfo d;
    if (!store::downloadStatus(d)) return false;
    out.title = "Download: " + d.name;
    out.subtitle = d.text + (d.queued ? "   (altri " + std::to_string(d.queued) + " in coda)" : "");
    out.media = d.repo;
    out.tone = Tone::OK;
    return true;
}

void InstalledTab::updateDownloadRow() {
    Row r;
    if (hasDownloadRow && downloadRow(r)) setRow(2, r);
}

void InstalledTab::checkUpdates() {
    if (checking || !g_inst_count) return;
    checking = true;
    setStatus("Controllo aggiornamenti...");
    store::checkUpdates(
        alive, [this](int i, int n, const std::string& repo) {
            setStatus("Controllo " + std::to_string(i) + "/" + std::to_string(n) + ": " + repo);
        },
        [this](const std::string& error) {
            checking = false;
            refresh();
            if (!error.empty()) showMessage(error + "\nControllo interrotto.");
        });
}

void InstalledTab::refresh() {
    std::vector<Row> rows;
    Row scan;
    scan.title = "Scansiona la SD";
    scan.subtitle = "Cerca su GitHub il repository degli .nro già presenti in sdmc:/switch";
    rows.push_back(scan);

    int updates = 0;
    for (int i = 0; i < g_inst_count; i++) updates += g_inst[i].status == 2;
    Row check;
    check.title = "Controlla aggiornamenti";
    check.subtitle = updates ? std::to_string(updates) + " aggiornament" + (updates == 1 ? "o" : "i") +
                                   " disponibil" + (updates == 1 ? "e" : "i")
                             : "Confronta le versioni tracciate con l'ultima release";
    check.tone = Tone::WARN;
    if (updates) check.detail = std::to_string(updates);
    rows.push_back(check);

    Row dl;
    hasDownloadRow = downloadRow(dl);
    if (hasDownloadRow) rows.push_back(dl);
    actionRows = (int)rows.size();

    for (int i = 0; i < g_inst_count; i++) {
        installed_t* it = &g_inst[i];
        Row r;
        r.title = it->repo;
        r.subtitle = std::string(".") + it->ext + "   " + it->tag + "   " + it->path;
        r.media = it->repo;
        switch (it->status) {
            case 2: r.detail = "aggiorna a " + std::string(it->latest); r.tone = Tone::WARN; break;
            case 1: r.detail = "aggiornato"; r.tone = Tone::OK; break;
            case -1: r.detail = "errore"; r.tone = Tone::ERR; break;
            default: break;
        }
        rows.push_back(r);
    }
    if (!checking)
        setStatus(g_inst_count ? std::to_string(g_inst_count) + " tracciati" + lastCheckText()
                               : "Niente di tracciato: scarica qualcosa o scansiona la SD.");
    // la riga del download che compare o sparisce sposta le voci: il focus resta sulla stessa
    int focused = focusedRow(), keep = -1;
    if (focused >= 0 && focused < (int)this->rows.size()) {
        const Row& was = this->rows[focused];
        for (size_t k = 0; k < rows.size(); k++)
            if (rows[k].title == was.title && rows[k].subtitle == was.subtitle) { keep = (int)k; break; }
    }
    setRows(rows);
    if (keep >= 0 && keep != focused && keep < (int)cells.size()) brls::Application::giveFocus(cells[keep]);
}

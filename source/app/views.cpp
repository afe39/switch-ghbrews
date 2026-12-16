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

/* ------------------------------------------------------------------ helpers */

// "YYYY-MM-DD HH:MM" in the format of the current language; any other text as is
static std::string showStamp(const std::string& s) {
    if (s.size() < 16 || s[4] != '-' || s[7] != '-') return s;
    return tr("common/datetime", s.substr(0, 4), s.substr(5, 2), s.substr(8, 2), s.substr(11, 5));
}

/* ------------------------------------------------------------------ launching .nro */

// only when started from hbmenu: other loaders cannot be asked for the next .nro
static bool canLaunchNro() {
#ifdef __SWITCH__
    return envHasNextLoad();
#else
    return false;
#endif
}

// closes the app and has hbloader load the chosen file (after confirmation)
static void launchNro(const std::string& repo, const std::string& ext, const std::string& path) {
#ifdef __SWITCH__
    if (!canLaunchNro()) return;
    if (strcasecmp(ext.c_str(), "nro") != 0) {
        showMessage(tr("launch/only_nro"));
        return;
    }
    struct stat stt;
    if (stat(path.c_str(), &stt) != 0) {
        showMessage(tr("launch/file_gone", path));
        return;
    }
    std::string warn = store::downloadsPending() ? tr("launch/downloads_stop") : "";
    showConfirm(tr("launch/confirm", repo, path, warn), tr("common/launch"), [path]() {
        std::string argv = "\"" + path + "\"";
        Result rc = envSetNextLoad(path.c_str(), argv.c_str());
        if (R_FAILED(rc)) {
            showMessage(tr("launch/failed", R_DESCRIPTION(rc)));
            return;
        }
        dlog("launching %s", path.c_str());
        brls::Application::quit();
    });
#else
    (void)repo; (void)ext; (void)path;
#endif
}

// asks for confirmation, then deletes the file from the SD and the entry from tracking
static void confirmDelete(const std::string& repo, const std::string& ext, const std::string& path) {
    if (!store::selfPath.empty() && !strcasecmp(path.c_str(), store::selfPath.c_str())) {
        showMessage(tr("delete/self"));
        return;
    }
    bool exists = store::fileExists(path);
    showConfirm(tr("delete/confirm", repo, ext,
                   exists ? tr("delete/file_removed", path) : tr("delete/file_missing")),
                tr("common/delete"), [repo, ext, path]() {
                    if (store::fileExists(path) && remove(path.c_str()) != 0) {
                        showMessage(tr("delete/failed", path));
                        return;
                    }
                    // folder of the .nro (sdmc:/switch/<repo>/): remove it if empty
                    size_t slash = path.rfind('/');
                    std::string dir = slash == std::string::npos ? "" : path.substr(0, slash);
                    if (dir.rfind("sdmc:/switch/", 0) == 0) rmdir(dir.c_str());  // fails if not empty
                    for (int j = 0; j < g_inst_count; j++)
                        if (repo == g_inst[j].repo && ext == g_inst[j].ext) { inst_remove(j); break; }
                    dlog("deleted %s", path.c_str());
                    store::changed();
                });
}

/* ------------------------------------------------------------------ RepoView */

RepoView::RepoView(const std::string& repo) : repo(repo) {
    getAppletFrameItem()->title = repo;
    onSelect = [this](int i) { this->present(new AssetsView(this->repo, releases[i])); };
    // R: the selected release is the installed one (like "Change release" in Installed)
    registerAction(tr("common/change_release"), brls::BUTTON_RB, [this](brls::View*) {
        retagFocused();
        return true;
    }, true);
    // -: deletes the installed file of this repository (if more than one, the user picks which)
    registerAction(tr("common/delete"), brls::BUTTON_BACK, [this](brls::View*) {
        deleteInstalled();
        return true;
    }, true);
    // ZR: launches the installed .nro of this repository
    registerAction(tr("common/launch"), brls::BUTTON_RT, [this](brls::View*) {
        installed_t* it = inst_find(this->repo.c_str(), "nro");
        if (it) launchNro(this->repo, it->ext, it->path);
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
        text = tr("repo/loading_desc");
    } else {
        std::string d = media::description(repo), s = media::summary(repo);
        text = d;
        if (!s.empty() && s != d) text += (text.empty() ? "" : "\n\n") + s;
        if (text.empty()) text = tr("repo/no_desc");
    }
    setHeader(repo, text);
}

void RepoView::load() {
    setLoading(tr("repo/loading_releases"));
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
    // tracked entries of this repo (.nro, .nsp, ...)
    std::vector<std::string> exts;
    for (int i = 0; i < g_inst_count; i++)
        if (!strcasecmp(g_inst[i].repo, repo.c_str())) exts.push_back(g_inst[i].ext);
    if (exts.empty()) return;
    std::string r = repo;
    if (exts.size() == 1) {
        installed_t* it = inst_find(r.c_str(), exts[0].c_str());
        if (!it || tag == it->tag) return;
        std::string ext = exts[0];
        showConfirm(tr("repo/retag_confirm", tag, r, ext, it->tag),
                    tr("common/confirm"), [r, ext, tag]() { store::retag(r, ext, tag); });
        return;
    }
    // several entries: the user picks one (the choice itself is the confirmation)
    std::vector<std::string> labels;
    for (auto& e : exts) {
        installed_t* it = inst_find(r.c_str(), e.c_str());
        labels.push_back(tr("repo/retag_item", e, it ? it->tag : "?"));
    }
    Alive a = alive;
    auto* dd = new brls::Dropdown(
        tr("repo/retag_which", tag), labels, [](int) {}, 0,
        [a, exts, r, tag](int sel) {
            if (!*a || sel < 0 || sel >= (int)exts.size()) return;
            store::retag(r, exts[sel], tag);
        });
    brls::Application::pushActivity(new brls::Activity(dd));
}

void RepoView::deleteInstalled() {
    std::vector<std::string> exts;
    for (int i = 0; i < g_inst_count; i++)
        if (!strcasecmp(g_inst[i].repo, repo.c_str())) exts.push_back(g_inst[i].ext);
    if (exts.empty()) return;
    std::string r = repo;
    if (exts.size() == 1) {
        if (installed_t* it = inst_find(r.c_str(), exts[0].c_str())) confirmDelete(r, it->ext, it->path);
        return;
    }
    std::vector<std::string> labels;
    for (auto& e : exts) {
        installed_t* it = inst_find(r.c_str(), e.c_str());
        labels.push_back("." + e + "   " + std::string(it ? it->path : "?"));
    }
    Alive a = alive;
    auto* dd = new brls::Dropdown(
        tr("repo/delete_which"), labels, [](int) {}, 0,
        [a, exts, r](int sel) {
            if (!*a || sel < 0 || sel >= (int)exts.size()) return;
            if (installed_t* it = inst_find(r.c_str(), exts[sel].c_str())) confirmDelete(r, it->ext, it->path);
        });
    brls::Application::pushActivity(new brls::Activity(dd));
}

void RepoView::refresh() {
    if (releases.empty()) {
        setEmpty(tr("repo/no_releases"));
        return;
    }
    std::vector<Row> rows;
    for (auto& r : releases) {
        int wanted = 0;
        for (auto& a : r.assets) wanted += gh::isWanted(a.name);
        bool inst = inst_has_tag(repo.c_str(), r.tag.c_str());
        Row row;
        row.title = r.tag + (r.name.empty() || r.name == r.tag ? "" : "  -  " + r.name);
        row.subtitle = tr("repo/release_sub", r.date, r.assets.size(), wanted);
        if (inst) { row.detail = tr("repo/installed"); row.tone = Tone::OK; }
        else if (r.prerelease) { row.detail = tr("repo/prerelease"); row.tone = Tone::WARN; }
        rows.push_back(row);
    }
    bool tracked = false;
    for (int i = 0; i < g_inst_count && !tracked; i++) tracked = !strcasecmp(g_inst[i].repo, repo.c_str());
    bool launch = canLaunchNro() && inst_find(repo.c_str(), "nro");
    setStatus(tr("repo/status", releases.size()) + (tracked ? tr("repo/status_retag") : "") +
              (launch ? tr("repo/status_launch") : "") + (tracked ? tr("repo/status_delete") : ""));
    setRows(rows);
}

/* ------------------------------------------------------------------ AssetsView */

// name without version numbers: "app-v1.2.3.nro" and "app-v1.3.0.nro" become equal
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

// 2 = same name, 1 = same name except for the version, 0 = different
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
    registerAction(tr("assets/all_files"), brls::BUTTON_Y, [this](brls::View*) {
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
    // the file matching the installed one goes on top
    std::stable_sort(visible.begin(), visible.end(), [this](int a, int b) {
        return sameAsInstalled(release.assets[a].name, preferName) > sameAsInstalled(release.assets[b].name, preferName);
    });

    std::string notes = firstLines(release.body, 3, 110);
    setStatus((showAll ? tr("assets/all_files") : tr("assets/only_wanted")) +
              (notes.empty() ? "" : "\n\n" + notes));

    if (visible.empty()) {
        setEmpty(showAll ? tr("assets/empty_all") : tr("assets/empty_wanted"));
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
        row.subtitle = tr("assets/asset_sub", gh::humanSize(a.size), a.downloads, gh::destDir(repo, a.name));
        if (inst) { row.detail = tr("assets/installed"); row.tone = Tone::OK; }
        else if (sameAsInstalled(a.name, preferName)) { row.detail = tr("assets/like_installed"); row.tone = Tone::OK; }
        rows.push_back(row);
    }
    setRows(rows);
}

/* ------------------------------------------------------------------ PopularTab */

namespace {
std::vector<gh::RepoHit> g_pop;
std::vector<gh::RepoHit> g_popLive;  // search in progress: the repos checked so far, in order
bool g_popLoading = false, g_popLoaded = false;
std::string g_popProgress;
std::string g_popSaved;  // when the last search was made, "YYYY-MM-DD HH:MM" ("" if never)
PopularTab* g_popTab = nullptr;
Alive g_popForever = makeAlive();

// What the list shows: during a search the new repos as soon as there is at least
// one, otherwise the last complete list.
const std::vector<gh::RepoHit>& popShown() { return g_popLoading && !g_popLive.empty() ? g_popLive : g_pop; }

// The last Popular list is kept on file: the search is redone only with X.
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
    // version 2: only repos with .nro/.nsp in the latest release; older lists are rebuilt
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
    if (lt) strftime(b, sizeof b, "%Y-%m-%d %H:%M", lt);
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
    registerAction(tr("popular/refresh"), brls::BUTTON_X, [this](brls::View*) {
        load();
        return true;
    });
    if (!g_popLoaded && !g_popLoading) {
        // first time in this session: the last saved list, otherwise the search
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
    g_popProgress = tr("popular/searching");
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
                std::string p = tr("common/latest_release_progress", i, n, name);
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
            else if (!r.st.error.empty()) showMessage(r.st.error + tr("popular/partial"));
            if (g_popTab) g_popTab->refresh();
        });
}

void PopularTab::refresh() {
    const auto& list = popShown();
    if (list.empty()) {
        setStatus("");
        setLoading(g_popLoading ? g_popProgress : tr("popular/empty"));
        return;
    }
    std::vector<Row> rows;
    for (auto& h : list) {
        Row r;
        r.title = h.fullName;
        r.media = h.fullName;
        r.subtitle = h.description.empty() ? h.language : h.description;
        r.detail = tr("common/stars", h.stars);
        // already tracked? (any entry of the repo: .nro, .nsp, ...)
        const installed_t* mine = nullptr;
        for (int i = 0; i < g_inst_count && !mine; i++)
            if (!strcasecmp(g_inst[i].repo, h.fullName.c_str())) mine = &g_inst[i];
        if (mine) {
            r.detail += tr("popular/installed", mine->tag);
            if (h.relState == 1 && h.relTag != mine->tag) {
                r.detail += " -> " + h.relTag;
                r.tone = Tone::WARN;
            } else {
                r.tone = Tone::OK;
            }
        } else if (h.relState == 1) {
            r.detail += "   " + h.relTag + "   " + h.relDate;
        } else if (h.relState == 2) {
            r.detail += "   " + tr("common/no_release");
            r.tone = Tone::DIM;
        }
        rows.push_back(r);
    }
    setStatus(g_popLoading ? g_popProgress
                           : tr("popular/status", g_popSaved.empty() ? std::string()
                                                                    : tr("popular/status_saved", showStamp(g_popSaved))));
    setRows(rows);
}

/* ------------------------------------------------------------------ SearchTab */

// the search state outlives the tab (borealis may recreate it)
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
    registerAction(tr("search/search"), brls::BUTTON_Y, [this](brls::View*) {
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
    askText(tr("search/prompt"), g_query, [](std::string q) {
        if (!g_searchTab) return;
        // with a "/" it is a specific repository: open it directly
        std::string repo;
        if (q.find('/') != std::string::npos) {
            if (!gh::normalizeRepo(q, repo)) {
                showMessage(tr("search/bad_repo"));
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
    g_progress = tr("search/searching", query);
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
                std::string p = tr("common/latest_release_progress", i, n, name);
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
                showMessage(r.st.error + tr("search/partial"));
            if (g_searchTab) g_searchTab->refresh();
        });
}

void SearchTab::refresh() {
    std::vector<Row> rows;
    Row head;
    head.title = g_searching ? tr("search/in_progress") : tr("search/head");
    head.subtitle = g_query.empty() ? tr("search/head_sub") : tr("search/last", g_query);
    rows.push_back(head);

    for (auto& h : g_hits) {
        Row r;
        r.title = h.fullName;
        r.media = h.fullName;
        r.subtitle = h.description.empty() ? h.language : h.description;
        if (h.relState == 1) r.detail = h.relTag + "   " + h.relDate;
        else if (h.relState == 2) { r.detail = tr("common/no_release"); r.tone = Tone::DIM; }
        else { r.detail = "?"; r.tone = Tone::DIM; }
        r.detail += "   " + tr("common/stars", h.stars);
        rows.push_back(r);
    }
    if (g_searching) setStatus(g_progress);
    else if (!g_query.empty())
        setStatus(tr("search/status", g_total, g_hits.size()));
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
    registerAction(tr("installed/updates"), brls::BUTTON_X, [this](brls::View*) {
        checkUpdates();
        return true;
    });
    registerAction(tr("installed/actions"), brls::BUTTON_Y, [this](brls::View*) {
        showActions();
        return true;
    });
    // shortcuts: active but not shown in the bottom bar (they would not fit)
    registerAction(tr("common/change_release"), brls::BUTTON_RB, [this](brls::View*) {
        runAction(ACT_RETAG, entryAt(focusedRow()));
        return true;
    }, true);
    registerAction(tr("common/launch"), brls::BUTTON_RT, [this](brls::View*) {
        runAction(ACT_LAUNCH, entryAt(focusedRow()));
        return true;
    }, true);
    registerAction(tr("common/delete"), brls::BUTTON_BACK, [this](brls::View*) {
        runAction(ACT_REMOVE, entryAt(focusedRow()));
        return true;
    }, true);
    store::listen(alive, [this]() { refresh(); });
    store::listenDownloads(alive, [this]() { updateDownloadRow(); });
    refresh();
}

bool InstalledTab::canLaunch() { return canLaunchNro(); }

// action menu for the selected entry
void InstalledTab::showActions() {
    int i = entryAt(focusedRow());
    if (i < 0) return;
    std::vector<std::string> labels;
    std::vector<int> ids;
    if (canLaunch() && !strcasecmp(g_inst[i].ext, "nro")) { labels.push_back(tr("common/launch")); ids.push_back(ACT_LAUNCH); }
    labels.push_back(tr("installed/releases"));
    ids.push_back(ACT_RELEASES);
    labels.push_back(tr("common/change_release"));
    ids.push_back(ACT_RETAG);
    labels.push_back(tr("common/delete"));
    ids.push_back(ACT_REMOVE);

    // the entry is looked up again by name: the list may change while the menu is open
    std::string repo = g_inst[i].repo, ext = g_inst[i].ext;
    Alive a = alive;
    auto* dd = new brls::Dropdown(
        repo + " (." + ext + ")", labels, [](int) {}, 0,
        // runs once the menu is closed, so new dialogs and pages do not clash with its closing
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

        case ACT_LAUNCH:
            launchNro(repo, ext, path);
            break;

        case ACT_REMOVE:
            confirmDelete(repo, ext, path);
            break;
    }
}

// "   last check <date>" (the most recent among the entries), empty if never checked
std::string InstalledTab::lastCheckText() {
    std::string last;
    for (int i = 0; i < g_inst_count; i++)
        if (strcmp(g_inst[i].checked, last.c_str()) > 0) last = g_inst[i].checked;
    if (last.size() < 16) return "";
    return tr("installed/last_check", showStamp(last));
}

int InstalledTab::entryAt(int row) const {
    int i = row - actionRows;
    return (row >= actionRows && i < g_inst_count) ? i : -1;
}

bool InstalledTab::downloadRow(Row& out) const {
    store::DownloadInfo d;
    if (!store::downloadStatus(d)) return false;
    out.title = tr("installed/download_row", d.name);
    out.subtitle = d.text + (d.queued ? tr("installed/download_queued", d.queued) : "");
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
    setStatus(tr("installed/checking"));
    store::checkUpdates(
        alive, [this](int i, int n, const std::string& repo) {
            setStatus(tr("installed/checking_n", i, n, repo));
        },
        [this](const std::string& error) {
            checking = false;
            refresh();
            if (!error.empty()) showMessage(error + tr("installed/check_stopped"));
        });
}

void InstalledTab::refresh() {
    std::vector<Row> rows;
    Row scan;
    scan.title = tr("installed/scan");
    scan.subtitle = tr("installed/scan_sub");
    rows.push_back(scan);

    int updates = 0;
    for (int i = 0; i < g_inst_count; i++) updates += g_inst[i].status == 2;
    Row check;
    check.title = tr("installed/check");
    check.subtitle = updates == 1 ? tr("installed/updates_one")
                     : updates    ? tr("installed/updates_many", updates)
                                  : tr("installed/check_sub");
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
            case 2: r.detail = tr("installed/update_to", it->latest); r.tone = Tone::WARN; break;
            case 1: r.detail = tr("installed/up_to_date"); r.tone = Tone::OK; break;
            case -1: r.detail = tr("installed/error"); r.tone = Tone::ERR; break;
            default: r.detail = tr("installed/unchecked"); r.tone = Tone::DIM; break;
        }
        rows.push_back(r);
    }
    if (!checking)
        setStatus(g_inst_count ? tr("installed/tracked", g_inst_count) + lastCheckText() : tr("installed/nothing"));
    // the download row appearing or disappearing shifts the entries: focus stays on the same one
    int focused = focusedRow(), keep = -1;
    if (focused >= 0 && focused < (int)this->rows.size()) {
        const Row& was = this->rows[focused];
        for (size_t k = 0; k < rows.size(); k++)
            if (rows[k].title == was.title && rows[k].subtitle == was.subtitle) { keep = (int)k; break; }
    }
    setRows(rows);
    if (keep >= 0 && keep != focused && keep < (int)cells.size()) brls::Application::giveFocus(cells[keep]);
}

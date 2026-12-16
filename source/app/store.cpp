#include "store.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <strings.h>

#include "dlog.h"
#include "http.h"
#include "nro.h"

using namespace brls::literals;

namespace store {

static std::vector<std::pair<Alive, std::function<void()>>> listeners;

void init() {
    inst_load();
}

void changed() {
    auto copy = listeners;
    listeners.clear();
    for (auto& l : copy) {
        if (!*l.first) continue;  // view distrutta: la tolgo
        listeners.push_back(l);
        l.second();
    }
}

void listen(Alive alive, std::function<void()> cb) { listeners.push_back({alive, cb}); }

void mkdirs(const std::string& path) {
    size_t start = path.find(":/");
    start = start == std::string::npos ? 1 : start + 2;
    for (size_t i = start; i <= path.size(); i++) {
        if (i == path.size() || path[i] == '/') mkdir(path.substr(0, i).c_str(), 0777);
    }
}

bool fileExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

std::string safeFilename(const std::string& name) {
    std::string s = name;
    for (char& c : s)
        if (strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20) c = '_';
    return s;
}

void track(const std::string& repo, const std::string& tag, const std::string& file, const std::string& path,
           const std::string& ext) {
    inst_record(repo.c_str(), tag.c_str(), file.c_str(), path.c_str(), ext.c_str());
    changed();
}

void retag(const std::string& repo, const std::string& ext, const std::string& tag) {
    installed_t* it = inst_find(repo.c_str(), ext.c_str());
    if (!it) return;
    std::string asset = it->asset, path = it->path;
    inst_record(repo.c_str(), tag.c_str(), asset.c_str(), path.c_str(), ext.c_str());
    changed();
}

/* ------------------------------------------------------------------ download */

// Download in background: un thread loro (il thread dei lavori resta libero per ricerche,
// icone, controllo aggiornamenti) e una coda, uno alla volta. Lo stato della coda vive
// sul thread UI; il thread dei download tocca solo i campi atomici di Dl.

struct Dl {
    std::string repo, tag, name, url, dir, path, ext;
    std::atomic<bool> cancel{false}, started{false};
    std::atomic<long long> now{0}, total{0}, startMs{0};
    std::chrono::steady_clock::time_point lastTick;  // solo thread download
    int result = 0;                                  // scritti dal thread download prima del sync
    std::string error;
    class ProgressDialog* dialog = nullptr;  // solo thread UI
    Alive dialogAlive;
};

class ProgressDialog : public brls::Dialog {
  public:
    ProgressDialog(brls::Box* content, brls::Label* info, brls::Rectangle* bar)
        : brls::Dialog(content), info(info), bar(bar) {}
    ~ProgressDialog() override { *alive = false; }
    brls::Label* info;
    brls::Rectangle* bar;
    Alive alive = makeAlive();
};

static std::deque<std::shared_ptr<Dl>> g_dls;  // thread UI: il primo è quello in corso
static std::vector<std::pair<Alive, std::function<void()>>> dlListeners;

static std::mutex dlMtx;
static std::condition_variable dlCv;
static std::deque<std::shared_ptr<Dl>> dlWork;
static std::thread dlThread;
static std::atomic<bool> dlStop{false};

static long long msNow() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// avanzamento (thread UI): solo le view che mostrano il download, niente refresh generale
static void dlNotify() {
    auto copy = dlListeners;
    dlListeners.clear();
    for (auto& l : copy) {
        if (!*l.first) continue;
        dlListeners.push_back(l);
        l.second();
    }
}

static float dlPercent(const Dl& d) {
    long long t = d.total;
    return t > 0 ? 100.0f * d.now / t : 0;
}

static std::string dlText(const Dl& d) {
    if (!d.started) return "In attesa...";
    long long now = d.now, total = d.total;
    if (now == 0) return "Connessione...";
    double secs = (msNow() - d.startMs) / 1000.0;
    double speed = secs > 0 ? now / secs : 0;
    std::string text = gh::humanSize((double)now) + " / " + (total > 0 ? gh::humanSize((double)total) : "?") +
                       "   " + gh::humanSize(speed) + "/s";
    if (total > 0) text = std::to_string((int)dlPercent(d)) + "%   " + text;
    return text;
}

static int onProgress(void* ud, int64_t now, int64_t total) {
    auto* d = (Dl*)ud;
    d->now = now;
    d->total = total;
    if (d->cancel || dlStop) return 1;
    auto t = std::chrono::steady_clock::now();
    if (t - d->lastTick < std::chrono::milliseconds(250)) return 0;
    d->lastTick = t;
    brls::sync([]() { dlNotify(); });
    return 0;
}

static void finishDl(std::shared_ptr<Dl> d) {
    for (auto it = g_dls.begin(); it != g_dls.end(); ++it)
        if (*it == d) { g_dls.erase(it); break; }

    auto report = [d]() {
        if (d->result == 1) {
            brls::Application::notify("Download annullato: " + d->name);
        } else if (d->result < 0) {
            showMessage("Download fallito:\n" + d->name + "\n\n" + d->error);
        } else {
            // aggiornamento: tolgo il file della versione precedente se aveva un altro nome
            if (installed_t* old = inst_find(d->repo.c_str(), d->ext.c_str())) {
                std::string oldPath = old->path, oldTag = old->tag;
                if (!oldPath.empty() && oldTag != d->tag && oldPath != d->path && fileExists(oldPath))
                    remove(oldPath.c_str());
            }
            inst_record(d->repo.c_str(), d->tag.c_str(), d->name.c_str(), d->path.c_str(), d->ext.c_str());
            brls::Application::notify(d->name + " scaricato");
        }
        changed();  // la riga del download sparisce, il tracking è aggiornato
    };
    if (d->dialog && *d->dialogAlive) d->dialog->close(report);
    else report();
}

static void dlLoop() {
    dlog("thread download partito");
    for (;;) {
        std::shared_ptr<Dl> d;
        {
            std::unique_lock<std::mutex> lk(dlMtx);
            dlCv.wait(lk, [] { return !dlWork.empty() || dlStop; });
            if (dlStop) break;
            d = dlWork.front();
            dlWork.pop_front();
        }
        if (d->cancel) {
            d->result = 1;
        } else {
            mkdirs(d->dir);
            d->startMs = msNow();
            d->started = true;
            brls::sync([]() { dlNotify(); });
            d->result = http_download(d->url.c_str(), d->path.c_str(), onProgress, d.get());
            if (d->result < 0) d->error = http_error();
        }
        if (dlStop) break;
        brls::sync([d]() { finishDl(d); });
    }
    dlog("thread download fermato");
}

static void dlPost(std::shared_ptr<Dl> d) {
    std::lock_guard<std::mutex> lock(dlMtx);
    if (dlStop) return;
    dlWork.push_back(d);
    if (!dlThread.joinable()) dlThread = std::thread(dlLoop);
    dlCv.notify_one();
}

static void openDialog(std::shared_ptr<Dl> d) {
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setPadding(40, 50, 40, 50);

    auto* title = new brls::Label();
    title->setText(d->name);
    title->setFontSize(24);
    box->addView(title);

    auto* track = new brls::Box(brls::Axis::ROW);
    track->setHeight(10);
    track->setMargins(30, 0, 20, 0);
    track->setBackgroundColor(brls::Application::getTheme()["brls/slider/line_empty"]);
    auto* bar = new brls::Rectangle(brls::Application::getTheme()["brls/slider/line_filled"]);
    bar->setHeight(10);
    bar->setWidthPercentage(dlPercent(*d));
    track->addView(bar);
    box->addView(track);

    auto* info = new brls::Label();
    info->setText(dlText(*d));
    info->setFontSize(18);
    box->addView(info);

    auto* dialog = new ProgressDialog(box, info, bar);
    dialog->setCancelable(true);  // B = nascondi: il download continua
    d->dialog = dialog;
    d->dialogAlive = dialog->alive;
    dialog->addButton("Nascondi", []() {});
    dialog->addButton("hints/cancel"_i18n, [d]() { d->cancel = true; });
    dlListeners.push_back({dialog->alive, [d, dialog]() {
                               dialog->info->setText(dlText(*d));
                               dialog->bar->setWidthPercentage(dlPercent(*d));
                           }});
    dialog->open();
}

static void enqueue(const std::string& repo, const std::string& tag, const gh::Asset& asset, const std::string& dir,
                    const std::string& path, const std::string& ext) {
    auto d = std::make_shared<Dl>();
    d->repo = repo;
    d->tag = tag;
    d->name = asset.name;
    d->url = asset.url;
    d->dir = dir;
    d->path = path;
    d->ext = ext;
    d->total = (long long)asset.size;
    g_dls.push_back(d);
    dlPost(d);
    if (g_dls.size() == 1) openDialog(d);
    else brls::Application::notify("In coda: " + asset.name);
    changed();
}

bool downloadStatus(DownloadInfo& out) {
    if (g_dls.empty()) return false;
    const Dl& d = *g_dls.front();
    out.name = d.name;
    out.repo = d.repo;
    out.text = dlText(d);
    out.queued = (int)g_dls.size() - 1;
    return true;
}

void listenDownloads(Alive alive, std::function<void()> cb) { dlListeners.push_back({alive, cb}); }

void showDownload() {
    if (g_dls.empty()) return;
    auto d = g_dls.front();
    if (d->dialog && *d->dialogAlive) return;
    openDialog(d);
}

int downloadsPending() { return (int)g_dls.size(); }

void stopDownloads() {
    {
        std::lock_guard<std::mutex> lock(dlMtx);
        dlStop = true;
        dlWork.clear();
    }
    dlCv.notify_all();
    if (dlThread.joinable() && dlThread.get_id() != std::this_thread::get_id()) dlThread.join();
}

void download(const std::string& repo, const std::string& tag, const gh::Asset& asset) {
    std::string ext = gh::fileExt(asset.name);
    std::string dir = gh::destDir(repo, asset.name);
    std::string path = dir + "/" + safeFilename(asset.name);
    std::string oldPath, oldTag;
    if (installed_t* old = inst_find(repo.c_str(), ext.c_str())) {
        oldPath = old->path;
        oldTag = old->tag;
    }
    std::string text = asset.name + "  (" + gh::humanSize(asset.size) + ")\nrelease " + tag + " di " + repo +
                       "\n\nVerrà salvato in:\n" + path;
    if (!oldTag.empty()) text += "\n\nSostituisce la versione tracciata " + oldTag;
    if (!g_dls.empty()) text += "\n\nVa in coda dopo " + std::to_string(g_dls.size()) + " download.";
    showConfirm(text, "Scarica", [=]() { enqueue(repo, tag, asset, dir, path, ext); });
}

/* ------------------------------------------------------------------ nro già presenti */

static bool isReleaseNro(const std::string& fname, const std::vector<gh::Release>& rels) {
    if (gh::fileExt(fname) != "nro") return false;
    for (auto& r : rels)
        for (auto& a : r.assets)
            if (!strcasecmp(a.name.c_str(), fname.c_str())) return true;
    return false;
}

static bool findNro(const std::string& dir, int depth, const std::vector<gh::Release>& rels, std::string& path,
                    std::string& fname) {
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    bool found = false;
    while (!found) {
        struct dirent* e = readdir(d);
        if (!e) break;
        if (e->d_name[0] == '.') continue;
        std::string full = dir + "/" + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0) found = findNro(full, depth - 1, rels, path, fname);
        } else if (isReleaseNro(e->d_name, rels)) {
            path = full;
            fname = e->d_name;
            found = true;
        }
    }
    closedir(d);
    return found;
}

struct Adopted {
    bool found = false;
    std::string path, fname, version, tag;
};

void adoptExisting(Alive alive, const std::string& repo, const std::vector<gh::Release>& releases) {
    if (inst_find(repo.c_str(), "nro")) return;
    runAsync<Adopted>(
        alive,
        [repo, releases]() {
            Adopted a;
            a.found = findNro("sdmc:/switch", 1, releases, a.path, a.fname);
            if (!a.found) return a;
            char ver[32];
            if (nro_read_version(a.path.c_str(), ver, sizeof ver)) a.version = ver;
            for (auto& r : releases)
                if (!a.version.empty() && version_eq(r.tag.c_str(), a.version.c_str())) {
                    a.tag = r.tag;
                    break;
                }
            return a;
        },
        [repo](Adopted& a) {
            if (!a.found || inst_find(repo.c_str(), "nro")) return;
            std::string tag = !a.tag.empty() ? a.tag : !a.version.empty() ? a.version : "?";
            track(repo, tag, a.fname, a.path, "nro");
            std::string msg = "Trovato " + a.path + "\n";
            if (!a.tag.empty())
                msg += "versione " + a.version + ", corrisponde alla release " + a.tag + ".";
            else if (!a.version.empty())
                msg += "versione " + a.version +
                       ", che non corrisponde a nessun tag delle release: il controllo aggiornamenti lo segnalerà "
                       "da aggiornare.";
            else
                msg += "senza versione nel NACP: tracciato come versione sconosciuta.";
            showMessage(msg + "\n\nAggiunto al tracking.");
        });
}

/* ------------------------------------------------------------------ aggiornamenti */

struct CheckResult {
    std::string error;
};

// Esito di un repo, sul thread UI: aggiorna subito le voci così la lista si riempie
// man mano invece che tutta alla fine. ok=false: controllo fallito.
static void applyCheck(const std::string& repo, bool ok, const std::string& tag, const char* now) {
    for (int i = 0; i < g_inst_count; i++) {
        installed_t* it = &g_inst[i];
        if (strcasecmp(it->repo, repo.c_str())) continue;
        if (ok) {
            snprintf(it->latest, sizeof it->latest, "%s", tag.c_str());
            snprintf(it->checked, sizeof it->checked, "%s", now);
            it->status = version_eq(it->latest, it->tag) ? 1 : 2;
        } else {
            it->status = -1;
        }
    }
    changed();
}

void checkUpdates(Alive alive, std::function<void(int, int, const std::string&)> progress,
                  std::function<void(const std::string&)> done) {
    std::vector<std::string> repos;
    for (int i = 0; i < g_inst_count; i++) {
        std::string r = g_inst[i].repo;
        bool dup = false;
        for (auto& x : repos) dup |= !strcasecmp(x.c_str(), r.c_str());
        if (!dup) repos.push_back(r);
    }
    runAsync<CheckResult>(
        alive,
        [alive, repos, progress]() {
            CheckResult res;
            for (size_t i = 0; i < repos.size() && *alive && !jobs::stopping(); i++) {
                int n = (int)repos.size(), idx = (int)i + 1;
                std::string repo = repos[i];
                brls::sync([alive, progress, idx, n, repo]() {
                    if (*alive) progress(idx, n, repo);
                });
                dlog("check %s", repo.c_str());
                gh::Release rel;
                bool none = false;
                gh::Status st = gh::latestRelease(repo, rel, none);
                dlog("check %s -> http %ld", repo.c_str(), st.http);
                bool ok = st.ok && !none;
                std::string tag = ok ? rel.tag : std::string();
                char now[20] = "";
                time_t t = time(nullptr);
                if (struct tm* lt = localtime(&t)) strftime(now, sizeof now, "%Y-%m-%d %H:%M", lt);
                std::string nowStr = now;
                brls::sync([alive, repo, ok, tag, nowStr]() {
                    if (*alive) applyCheck(repo, ok, tag, nowStr.c_str());
                });
                if (!ok && st.rateLimited()) {
                    res.error = st.error;
                    break;
                }
            }
            return res;
        },
        [done](CheckResult& res) {
            inst_save();  // l'esito resta per le prossime sessioni
            done(res.error);
        });
}

struct UpdateFetch {
    gh::Status st;
    gh::Release rel;
};

void updateEntry(Alive alive, int index, std::function<void(const std::string&, const gh::Release&)> chooseFrom) {
    if (index < 0 || index >= g_inst_count) return;
    std::string repo = g_inst[index].repo, ext = g_inst[index].ext, latest = g_inst[index].latest;
    runAsync<UpdateFetch>(
        alive,
        [repo, latest]() {
            UpdateFetch f;
            f.st = gh::releaseByTag(repo, latest, f.rel);
            return f;
        },
        [repo, ext, chooseFrom](UpdateFetch& f) {
            if (!f.st.ok) {
                showMessage(f.st.error);
                return;
            }
            std::vector<gh::Asset> match;
            for (auto& a : f.rel.assets)
                if (gh::fileExt(a.name) == ext) match.push_back(a);
            if (match.size() == 1) download(repo, f.rel.tag, match[0]);
            else if (match.size() > 1) chooseFrom(repo, f.rel);
            else showMessage("La release " + f.rel.tag + " non contiene file ." + ext + ".");
        });
}

}  // namespace store

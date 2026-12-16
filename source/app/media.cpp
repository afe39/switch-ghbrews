#include "media.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <memory>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

#include "dlog.h"
#include "http.h"
#include "installed.h"
#include "json.h"
#include "nro.h"
#include "readme.hpp"

// decodifica immagini: stb_image è già compilato dentro nanovg (borealis)
extern "C" {
unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp, int req_comp);
int stbi_info_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp);
void stbi_image_free(void* retval_from_stbi_load);
}

namespace media {

namespace {

const char* DIR = GHB_DATA_DIR "/media";
const size_t PIXELS = (size_t)ICON_SIZE * ICON_SIZE * 4;
const int MAX_TEXTURES = 800;  // il renderer ne regge 4096: margine per il resto dell'interfaccia

struct RepoData {
    int tex = 0;
    std::string desc, summary;
    bool asked = false, done = false;
};

struct Task {
    bool nro = false;
    std::string key;   // repo minuscolo, oppure percorso|tag per gli .nro
    std::string repo;  // per i repo
    std::string path;  // per gli .nro
};

struct Result {
    Task task;
    std::vector<unsigned char> rgba;  // ICON_SIZE x ICON_SIZE, vuoto se nessuna immagine
    std::string desc, summary;
};

// solo thread della UI
std::map<std::string, RepoData> g_repos;
std::map<std::string, int> g_nroTex;  // 0 = .nro senza icona leggibile
std::map<std::string, bool> g_nroAsked;
std::vector<std::pair<Alive, std::function<void()>>> g_listeners;
int g_textures = 0;

// condivisi col thread di lavoro
std::mutex g_mtx;
std::deque<Task> g_pending;
bool g_pumping = false;

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string cacheName(const std::string& key) {
    std::string o;
    for (unsigned char c : key) {
        if (c == '/') o += "__";
        else if (std::isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)std::tolower(c);
        else o += '_';
    }
    return std::string(DIR) + "/" + o;
}

bool readFile(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.assign(len > 0 ? (size_t)len : 0, '\0');
    out.resize(fread(&out[0], 1, out.size(), f));
    fclose(f);
    return true;
}

bool writeFile(const std::string& path, const void* data, size_t n) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path.c_str());
        ok = rename(tmp.c_str(), path.c_str()) == 0;
    }
    if (!ok) remove(tmp.c_str());
    return ok;
}

// immagine compressa (PNG/JPEG/GIF/BMP) -> quadrato RGBA; vuoto se non è un'immagine adatta
std::vector<unsigned char> decodeIcon(const unsigned char* data, size_t n, bool allowWide) {
    int w = 0, h = 0, comp = 0;
    if (!data || n == 0 || n > 0x7fffffff || !stbi_info_from_memory(data, (int)n, &w, &h, &comp)) return {};
    if (w < 16 || h < 16 || (long long)w * h > 4096LL * 4096LL) return {};
    // strisce molto larghe o alte (separatori, banner) in una casella quadrata non si leggono
    if (!allowWide && (w > h * 4 || h > w * 4)) return {};
    unsigned char* px = stbi_load_from_memory(data, (int)n, &w, &h, &comp, 4);
    if (!px) return {};
    std::vector<unsigned char> out = readme::fitSquare(px, w, h, ICON_SIZE);
    stbi_image_free(px);
    return out;
}

/* ------------------------------------------------------------------ sul thread di lavoro */

void loadNro(Result& r) {
    size_t n = 0;
    unsigned char* buf = nro_read_icon(r.task.path.c_str(), &n, 512 * 1024);
    r.rgba = decodeIcon(buf, n, true);
    free(buf);
}

// API GitHub in JSON; status HTTP (-1 errore di rete)
long apiJson(const std::string& url, json** out) {
    membuf m;
    long st = http_get(url.c_str(), &m);
    *out = st == 200 && m.data ? json_parse(m.data) : nullptr;
    free(m.data);
    return st;
}

bool tryImage(const std::string& url, std::vector<unsigned char>& rgba) {
    membuf m;
    long st = http_fetch(url.c_str(), &m, 3 * 1024 * 1024);
    if (st == 200) rgba = decodeIcon((const unsigned char*)m.data, m.size, false);
    free(m.data);
    return !rgba.empty();
}

void loadRepo(Result& r) {
    std::string base = cacheName(r.task.key);

    // già in cache?
    std::string txt;
    if (readFile(base + ".json", txt)) {
        json* root = json_parse(txt.c_str());
        r.desc = json_str(root, "description");
        r.summary = json_str(root, "summary");
        json_free(root);
        std::string px;
        if (readFile(base + ".rgba", px) && px.size() == PIXELS) r.rgba.assign(px.begin(), px.end());
        return;
    }

    const std::string& repo = r.task.repo;
    bool complete = true;  // false se la rete o il limite API hanno impedito di finire: niente cache

    json* info = nullptr;
    long st = apiJson("https://api.github.com/repos/" + repo, &info);
    if (info) r.desc = json_str(info, "description");
    json_free(info);
    if (st != 200 && st != 404) complete = false;

    json* rd = nullptr;
    st = apiJson("https://api.github.com/repos/" + repo + "/readme", &rd);
    if (st != 200 && st != 404) complete = false;
    if (rd) {
        std::string md = readme::base64Decode(json_str(rd, "content"));
        std::string dl = json_str(rd, "download_url");
        std::string rawBase = dl.substr(0, dl.rfind('/') + 1);
        json_free(rd);
        r.summary = readme::summary(md, 420);
        for (auto& url : readme::images(md, rawBase, repo, 4)) {
            if (jobs::stopping()) return;
            if (tryImage(url, r.rgba)) break;
        }
    }

    if (r.rgba.empty() && !jobs::stopping()) {
        std::string owner = repo.substr(0, repo.find('/'));
        if (!tryImage("https://github.com/" + owner + ".png?size=" + std::to_string(ICON_SIZE), r.rgba))
            complete = false;  // l'avatar c'è sempre: se manca è un problema di rete
    }

    if (!complete || jobs::stopping()) return;
    mkdir(DIR, 0777);
    if (!r.rgba.empty()) writeFile(base + ".rgba", r.rgba.data(), r.rgba.size());
    FILE* f = fopen((base + ".json.tmp").c_str(), "wb");
    if (!f) return;
    fputs("{\"description\":", f);
    json_write_str(f, r.desc.c_str());
    fputs(",\"summary\":", f);
    json_write_str(f, r.summary.c_str());
    fputs("}\n", f);
    if (fclose(f) == 0) {
        remove((base + ".json").c_str());
        rename((base + ".json.tmp").c_str(), (base + ".json").c_str());
    }
}

/* ------------------------------------------------------------------ sul thread della UI */

int makeTexture(const std::vector<unsigned char>& rgba) {
    if (rgba.size() != PIXELS || g_textures >= MAX_TEXTURES) return 0;
    int tex = nvgCreateImageRGBA(brls::Application::getNVGContext(), ICON_SIZE, ICON_SIZE, 0, rgba.data());
    if (tex > 0) g_textures++;
    return tex > 0 ? tex : 0;
}

void notify() {
    auto list = g_listeners;  // una callback può registrarne altre
    for (auto& l : list)
        if (*l.first) l.second();
    g_listeners.erase(std::remove_if(g_listeners.begin(), g_listeners.end(),
                                     [](const std::pair<Alive, std::function<void()>>& l) { return !*l.first; }),
                      g_listeners.end());
}

void deliver(Result& r) {
    int tex = makeTexture(r.rgba);
    if (r.task.nro) {
        g_nroTex[r.task.key] = tex;
        g_nroAsked.erase(r.task.key);
    } else {
        RepoData& d = g_repos[r.task.key];
        d.tex = tex;
        d.desc = r.desc;
        d.summary = r.summary;
        d.done = true;
    }
    notify();
}

void pump();

void enqueue(Task t, bool urgent) {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (urgent) g_pending.push_front(std::move(t));
    else g_pending.push_back(std::move(t));
    if (!g_pumping) {
        g_pumping = true;
        jobs::post(pump);
    }
}

// un elemento per job; poi si rimette in coda dietro agli altri lavori
void pump() {
    Task t;
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        if (g_pending.empty() || jobs::stopping()) {
            g_pumping = false;
            return;
        }
        t = std::move(g_pending.front());
        g_pending.pop_front();
    }
    auto r = std::make_shared<Result>();
    r->task = t;
    if (t.nro) loadNro(*r);
    else loadRepo(*r);
    if (jobs::stopping()) return;
    brls::sync([r]() { deliver(*r); });

    std::lock_guard<std::mutex> lock(g_mtx);
    if (g_pending.empty()) g_pumping = false;
    else jobs::post(pump);
}

RepoData& repoData(const std::string& repo, bool urgent) {
    std::string key = lower(repo);
    RepoData& d = g_repos[key];
    if (!d.asked) {
        d.asked = true;
        Task t;
        t.key = key;
        t.repo = repo;
        enqueue(t, urgent);
    }
    return d;
}

}  // namespace

int repoIcon(const std::string& repo) {
    // 1. l'icona dell'.nro installato, se c'è
    if (installed_t* it = inst_find(repo.c_str(), "nro")) {
        std::string key = std::string(it->path) + "|" + it->tag;
        auto f = g_nroTex.find(key);
        if (f == g_nroTex.end()) {
            if (!g_nroAsked[key]) {
                g_nroAsked[key] = true;
                Task t;
                t.nro = true;
                t.key = key;
                t.path = it->path;
                enqueue(t, false);
            }
            return 0;  // si decide quando l'icona dell'.nro è stata letta
        }
        if (f->second > 0) return f->second;
    }
    // 2-3. immagine del README o avatar dell'owner
    return repoData(repo, false).tex;
}

void requestNow(const std::string& repo) { repoData(repo, true); }

bool ready(const std::string& repo) { return repoData(repo, false).done; }
std::string description(const std::string& repo) { return repoData(repo, false).desc; }
std::string summary(const std::string& repo) { return repoData(repo, false).summary; }

void listen(Alive alive, std::function<void()> cb) { g_listeners.push_back({alive, cb}); }

}  // namespace media

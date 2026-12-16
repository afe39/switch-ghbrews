#include "github.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "http.h"
#include "json.h"

namespace gh {

static const char* API = "https://api.github.com";

static Status fetch(const std::string& url, json** out) {
    Status st;
    membuf m;
    st.http = http_get(url.c_str(), &m);
    *out = nullptr;
    if (st.http == 200) {
        *out = json_parse(m.data);
        if (!*out) { st.ok = false; st.error = "Risposta di GitHub non valida."; }
    } else {
        st.ok = false;
        if (st.http < 0) st.error = std::string("Errore di rete: ") + http_error();
        else if (st.http == 404) st.error = "Repository o release non trovati (404).";
        else if (st.rateLimited()) st.error = "Limite di richieste API GitHub raggiunto. Riprova più tardi.";
        else st.error = "GitHub ha risposto HTTP " + std::to_string(st.http) + ".";
    }
    free(m.data);
    return st;
}

static std::string escape(const std::string& s) {
    char* e = http_escape(s.c_str());
    std::string r = e ? e : "";
    free(e);
    return r;
}

static Release parseRelease(const json* r) {
    Release rel;
    rel.tag = json_str(r, "tag_name");
    rel.name = json_str(r, "name");
    rel.date = std::string(json_str(r, "published_at")).substr(0, 10);
    rel.body = json_str(r, "body");
    rel.prerelease = json_bool(r, "prerelease");
    json* assets = json_get(r, "assets");
    for (json* a = assets ? assets->child : nullptr; a; a = a->next) {
        Asset as;
        as.name = json_str(a, "name");
        as.url = json_str(a, "browser_download_url");
        as.size = json_num(a, "size");
        as.downloads = (int)json_num(a, "download_count");
        rel.assets.push_back(as);
    }
    return rel;
}

Status releases(const std::string& repo, std::vector<Release>& out, int perPage) {
    json* root;
    Status st = fetch(std::string(API) + "/repos/" + repo + "/releases?per_page=" + std::to_string(perPage), &root);
    out.clear();
    if (root && root->type == JSON_ARRAY)
        for (json* r = root->child; r; r = r->next) out.push_back(parseRelease(r));
    json_free(root);
    return st;
}

Status releaseByTag(const std::string& repo, const std::string& tag, Release& out) {
    json* root;
    Status st = fetch(std::string(API) + "/repos/" + repo + "/releases/tags/" + escape(tag), &root);
    if (root) out = parseRelease(root);
    json_free(root);
    return st;
}

Status latestRelease(const std::string& repo, Release& out, bool& none) {
    std::vector<Release> list;
    Status st = releases(repo, list, 1);
    none = st.ok && list.empty();
    if (!list.empty()) out = list[0];
    return st;
}

static RepoHit parseHit(const json* r) {
    RepoHit h;
    h.fullName = json_str(r, "full_name");
    h.description = json_str(r, "description");
    h.language = json_str(r, "language");
    h.url = json_str(r, "html_url");
    h.stars = (int)json_num(r, "stargazers_count");
    return h;
}

Status searchRaw(const std::string& query, std::vector<RepoHit>& out, int perPage) {
    json* root;
    Status st = fetch(std::string(API) + "/search/repositories?q=" + escape(query) + "+in:name&per_page=" +
                          std::to_string(perPage), &root);
    out.clear();
    json* items = json_get(root, "items");
    for (json* it = items ? items->child : nullptr; it; it = it->next) out.push_back(parseHit(it));
    json_free(root);
    return st;
}

// ultima release di ogni risultato; si ferma al limite API (st resta ok: risultati parziali)
static void fillLatest(std::vector<RepoHit>& out, Status& st,
                       const std::function<void(int, int, const std::string&)>& progress) {
    for (size_t i = 0; i < out.size(); i++) {
        if (progress) progress((int)i + 1, (int)out.size(), out[i].fullName);
        Release rel;
        bool none = false;
        Status rs = latestRelease(out[i].fullName, rel, none);
        if (rs.ok && !none) {
            out[i].relTag = rel.tag;
            out[i].relDate = rel.date;
            out[i].relState = 1;
            for (auto& a : rel.assets) out[i].relWanted += isWanted(a.name);
        }
        else if (rs.ok) out[i].relState = 2;
        else {
            out[i].relState = -1;
            if (rs.rateLimited()) { st.http = rs.http; st.error = rs.error; break; }
        }
    }
}

Status popular(std::vector<RepoHit>& out, const std::function<void(int, int, const std::string&)>& progress,
               const std::function<void(const RepoHit&)>& onHit) {
    static const char* topics[] = {"nintendo-switch-homebrew", "switch-homebrew"};
    Status st;
    out.clear();
    for (const char* t : topics) {
        json* root;
        Status s = fetch(std::string(API) + "/search/repositories?q=" + escape(std::string("topic:") + t) +
                             "&sort=stars&order=desc&per_page=50", &root);
        json* items = json_get(root, "items");
        for (json* it = items ? items->child : nullptr; it; it = it->next) {
            RepoHit h = parseHit(it);
            bool dup = false;
            for (auto& o : out) dup |= o.fullName == h.fullName;
            if (!dup) out.push_back(h);
        }
        json_free(root);
        if (!s.ok) {
            st = s;
            if (out.empty()) return st;
            break;
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const RepoHit& a, const RepoHit& b) { return a.stars > b.stars; });
    st.ok = true;
    // Ultima release in ordine di stelle: tengo solo gli homebrew eseguibili (un .nro o
    // un .nsp nell'ultima release; via librerie, pacchetti zip, tool per PC, ...) e
    // passo ognuno a onHit appena verificato. Ci si ferma a 40 o al limite API.
    std::vector<RepoHit> cand;
    cand.swap(out);
    for (size_t i = 0; i < cand.size() && out.size() < 40; i++) {
        if (progress) progress((int)i + 1, (int)cand.size(), cand[i].fullName);
        Release rel;
        bool none = false;
        Status rs = latestRelease(cand[i].fullName, rel, none);
        if (!rs.ok) {
            if (rs.rateLimited()) { st.http = rs.http; st.error = rs.error; break; }
            continue;
        }
        if (none) continue;
        RepoHit h = cand[i];
        h.relTag = rel.tag;
        h.relDate = rel.date;
        h.relState = 1;
        for (auto& a : rel.assets) h.relWanted += isWanted(a.name);
        if (h.relWanted == 0) continue;
        out.push_back(h);
        if (onHit) onHit(h);
    }
    return st;
}

Status search(const std::string& query, std::vector<RepoHit>& out, int& totalCount,
              const std::function<void(int, int, const std::string&)>& progress) {
    json* root;
    Status st = fetch(std::string(API) + "/search/repositories?q=" + escape(query) +
                          "+in:name&sort=updated&order=desc&per_page=50", &root);
    out.clear();
    totalCount = (int)json_num(root, "total_count");
    json* items = json_get(root, "items");
    for (json* it = items ? items->child : nullptr; it; it = it->next) out.push_back(parseHit(it));
    json_free(root);
    if (!st.ok) return st;

    fillLatest(out, st, progress);
    // solo homebrew eseguibili, come nei popolari: un .nro o un .nsp nell'ultima release
    out.erase(std::remove_if(out.begin(), out.end(), [](const RepoHit& h) { return h.relWanted == 0; }), out.end());
    // più recente prima; senza data in fondo; a parità resta l'ordine di GitHub
    std::stable_sort(out.begin(), out.end(), [](const RepoHit& a, const RepoHit& b) { return a.relDate > b.relDate; });
    return st;
}

bool normalizeRepo(const std::string& in, std::string& out) {
    std::string s = in;
    size_t g = s.find("github.com/");
    if (g != std::string::npos) s = s.substr(g + 11);
    while (!s.empty() && (s[0] == ' ' || s[0] == '/')) s.erase(0, 1);
    size_t slash = s.find('/');
    if (slash == std::string::npos || slash == 0) return false;
    size_t end = s.find_first_of("/ ?#", slash + 1);
    std::string repo = s.substr(slash + 1, end == std::string::npos ? std::string::npos : end - slash - 1);
    if (repo.size() > 4 && repo.compare(repo.size() - 4, 4, ".git") == 0) repo.resize(repo.size() - 4);
    if (repo.empty()) return false;
    out = s.substr(0, slash) + "/" + repo;
    return true;
}

std::string fileExt(const std::string& name) {
    size_t d = name.rfind('.');
    std::string e = d == std::string::npos ? "" : name.substr(d + 1);
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return std::tolower(c); });
    return e;
}

bool isWanted(const std::string& name) {
    std::string e = fileExt(name);
    return e == "nro" || e == "nsp";
}

std::string humanSize(double bytes) {
    char b[32];
    if (bytes >= 1024 * 1024) snprintf(b, sizeof b, "%.1f MB", bytes / (1024 * 1024));
    else snprintf(b, sizeof b, "%.0f KB", bytes / 1024);
    return b;
}

std::string destDir(const std::string& repo, const std::string& assetName) {
    std::string ext = fileExt(assetName);
    if (ext == "nro") return "sdmc:/switch/" + repo.substr(repo.find('/') + 1);
    if (ext == "nsp") return "sdmc:/ghbrowser/nsp";
    return "sdmc:/ghbrowser/downloads";
}

}  // namespace gh

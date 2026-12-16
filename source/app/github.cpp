#include "github.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "http.h"
#include "json.h"
#include "ui.hpp"

namespace gh {

static const char* API = "https://api.github.com";

static Status fetch(const std::string& url, json** out) {
    Status st;
    membuf m;
    char err[HTTP_ERR_SIZE];  // per call: fetch also runs on several threads at once
    st.http = http_get_err(url.c_str(), &m, err);
    *out = nullptr;
    if (st.http == 200) {
        *out = json_parse(m.data);
        if (!*out) { st.ok = false; st.error = tr("gh/bad_response"); }
    } else {
        st.ok = false;
        if (st.http < 0) st.error = tr("gh/network_error", err);
        else if (st.http == 404) st.error = tr("gh/not_found");
        else if (st.rateLimited()) st.error = tr("gh/rate_limited");
        else st.error = tr("gh/http_error", st.http);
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

// latest release of every result, 4 at a time; stops at the API limit
// (st stays ok: partial results). progress is called from the worker threads.
static void fillLatest(std::vector<RepoHit>& out, Status& st,
                       const std::function<void(int, int, const std::string&)>& progress) {
    std::mutex mtx;
    int done = 0;
    jobs::parallel(out.size(), [&](size_t i) {
        Release rel;
        bool none = false;
        Status rs = latestRelease(out[i].fullName, rel, none);
        std::lock_guard<std::mutex> lock(mtx);
        if (rs.ok && !none) {
            out[i].relTag = rel.tag;
            out[i].relDate = rel.date;
            out[i].relState = 1;
            for (auto& a : rel.assets) out[i].relWanted += isWanted(a.name);
        } else if (rs.ok) {
            out[i].relState = 2;
        } else {
            out[i].relState = -1;
        }
        if (progress) progress(++done, (int)out.size(), out[i].fullName);
        if (!rs.ok && rs.rateLimited()) {
            st.http = rs.http;
            st.error = rs.error;
            return false;
        }
        return true;
    });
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
    // Latest release in star order, 4 at a time: keep only runnable homebrew
    // (an .nro or .nsp in the latest release; drop libraries, zip bundles, PC tools, ...).
    // Results go to onHit in star order, as soon as a candidate and all the ones
    // before it are checked. Stops at 40 or at the API limit.
    std::vector<RepoHit> cand;
    cand.swap(out);
    std::vector<int> state(cand.size(), 0);  // 0 pending, 1 kept, 2 dropped
    size_t emit = 0;                         // first candidate not yet passed to onHit
    int done = 0;
    std::mutex mtx;
    jobs::parallel(cand.size(), [&](size_t i) {
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (out.size() >= 40) return false;
        }
        Release rel;
        bool none = false;
        Status rs = latestRelease(cand[i].fullName, rel, none);
        std::lock_guard<std::mutex> lock(mtx);
        if (progress) progress(++done, (int)cand.size(), cand[i].fullName);
        if (!rs.ok && rs.rateLimited()) {
            st.http = rs.http;
            st.error = rs.error;
            return false;
        }
        state[i] = 2;
        if (rs.ok && !none) {
            RepoHit& h = cand[i];
            h.relTag = rel.tag;
            h.relDate = rel.date;
            h.relState = 1;
            for (auto& a : rel.assets) h.relWanted += isWanted(a.name);
            if (h.relWanted > 0) state[i] = 1;
        }
        while (emit < cand.size() && state[emit] != 0 && out.size() < 40) {
            if (state[emit] == 1) {
                out.push_back(cand[emit]);
                if (onHit) onHit(cand[emit]);
            }
            emit++;
        }
        return out.size() < 40;
    });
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
    // runnable homebrew only, as in Popular: an .nro or .nsp in the latest release
    out.erase(std::remove_if(out.begin(), out.end(), [](const RepoHit& h) { return h.relWanted == 0; }), out.end());
    // newest first; undated last; ties keep GitHub's order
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
    if (ext == "nsp") return "sdmc:/ghbrews/nsp";
    return "sdmc:/ghbrews/downloads";
}

}  // namespace gh

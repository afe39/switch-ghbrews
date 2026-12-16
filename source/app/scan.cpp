// SD scan: for every .nro in sdmc:/switch reads name, author and version from the NACP,
// looks up the repository on GitHub and confirms it by finding an .nro with the same file name
// in its releases. Results are kept in scan.json, so coming back does not redo everything.

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <strings.h>
#include <thread>

#include "dlog.h"
#include "http.h"
#include "installed.h"
#include "json.h"
#include "nro.h"
#include "store.hpp"
#include "views.hpp"

using Item = ScanView::Item;
using Candidate = ScanView::Candidate;

static const char* CACHE_PATH = GHB_DATA_DIR "/scan.json";

static std::string norm(const std::string& s) {
    std::string o;
    for (unsigned char c : s)
        if (std::isalnum(c)) o += (char)std::tolower(c);
    return o;
}

static std::string stem(const std::string& file) {
    size_t d = file.rfind('.');
    return d == std::string::npos ? file : file.substr(0, d);
}

/* ------------------------------------------------------------------ cache */

static std::map<std::string, Item> loadCache() {
    std::map<std::string, Item> out;
    FILE* f = fopen(CACHE_PATH, "rb");
    if (!f) return out;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string buf(len > 0 ? len : 0, '\0');
    buf.resize(fread(&buf[0], 1, buf.size(), f));
    fclose(f);

    json* root = json_parse(buf.c_str());
    json* arr = json_get(root, "items");
    for (json* e = arr ? arr->child : nullptr; e; e = e->next) {
        Item it;
        it.path = json_str(e, "path");
        it.file = json_str(e, "file");
        it.name = json_str(e, "name");
        it.author = json_str(e, "author");
        it.version = json_str(e, "version");
        it.size = (long long)json_num(e, "size");
        it.state = (int)json_num(e, "state");
        it.repo = json_str(e, "repo");
        it.tag = json_str(e, "tag");
        it.note = json_str(e, "note");
        json* cs = json_get(e, "candidates");
        for (json* c = cs ? cs->child : nullptr; c; c = c->next)
            it.candidates.push_back({json_str(c, "repo"), json_str(c, "reason")});
        if (!it.path.empty()) out[it.path] = it;
    }
    json_free(root);
    return out;
}

static void writeField(FILE* f, const char* key, const std::string& value, bool first = false) {
    fprintf(f, "%s\"%s\":", first ? "" : ",", key);
    json_write_str(f, value.c_str());
}

static void saveCache(const std::vector<Item>& items) {
    std::string tmp = std::string(CACHE_PATH) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    fputs("{\"items\":[\n", f);
    for (size_t i = 0; i < items.size(); i++) {
        const Item& it = items[i];
        fputs("  {", f);
        writeField(f, "path", it.path, true);
        writeField(f, "file", it.file);
        writeField(f, "name", it.name);
        writeField(f, "author", it.author);
        writeField(f, "version", it.version);
        writeField(f, "repo", it.repo);
        writeField(f, "tag", it.tag);
        writeField(f, "note", it.note);
        fprintf(f, ",\"size\":%lld,\"state\":%d,\"candidates\":[", it.size, it.state);
        for (size_t j = 0; j < it.candidates.size(); j++) {
            fputs(j ? ",{" : "{", f);
            writeField(f, "repo", it.candidates[j].repo, true);
            writeField(f, "reason", it.candidates[j].reason);
            fputs("}", f);
        }
        fputs(i + 1 < items.size() ? "]},\n" : "]}\n", f);
    }
    fputs("]}\n", f);
    if (fclose(f) == 0) {
        remove(CACHE_PATH);
        rename(tmp.c_str(), CACHE_PATH);
    } else {
        remove(tmp.c_str());
    }
}

/* ------------------------------------------------------------------ reading the SD */

static void readInfo(Item& it) {
    nro_info info;
    if (nro_read_info(it.path.c_str(), &info)) {
        it.name = info.name;
        it.author = info.author;
        it.version = info.version;
    }
    if (it.name.empty()) it.name = stem(it.file);
}

static void listNro(const std::string& dir, int depth, std::vector<Item>& out) {
    dlog("listNro %s", dir.c_str());
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string full = dir + "/" + e->d_name;
        struct stat st;
        if (stat(full.c_str(), &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0) listNro(full, depth - 1, out);
        } else if (gh::fileExt(e->d_name) == "nro") {
            Item it;
            it.path = full;
            it.file = e->d_name;
            it.size = (long long)st.st_size;
            readInfo(it);
            out.push_back(it);
        }
    }
    closedir(d);
}

/* ------------------------------------------------------------------ matching */

// tag of the release matching the version, otherwise the version itself
static std::string tagFor(const std::vector<gh::Release>& rels, const std::string& version) {
    for (auto& r : rels)
        if (!version.empty() && version_eq(r.tag.c_str(), version.c_str())) return r.tag;
    return version.empty() ? "?" : version;
}

static bool releaseHasFile(const gh::Release& r, const std::string& file) {
    for (auto& a : r.assets)
        if (!strcasecmp(a.name.c_str(), file.c_str())) return true;
    return false;
}

static bool hasFile(const std::vector<gh::Release>& rels, const std::string& file) {
    for (auto& r : rels)
        if (releaseHasFile(r, file)) return true;
    return false;
}

// Matches one item. Returns false if it must stop (API limit or exit).
static bool match(Item& it) {
    // GitHub search allows 10 requests per minute without a token, 30 with one
    static std::chrono::steady_clock::time_point lastSearch;
    auto until = lastSearch + std::chrono::milliseconds(http_has_token() ? 2100 : 6500);
    while (std::chrono::steady_clock::now() < until && !jobs::stopping())
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (jobs::stopping()) return false;
    lastSearch = std::chrono::steady_clock::now();

    it.candidates.clear();
    dlog("match %s (%s)", it.path.c_str(), it.name.c_str());
    std::vector<gh::RepoHit> hits;
    gh::Status st = gh::searchRaw(it.name, hits, 10);
    dlog("match search http %ld, %d results", st.http, (int)hits.size());
    if (!st.ok) {
        it.state = 4;
        it.note = st.error;
        return !st.rateLimited();
    }
    if (hits.empty()) {
        it.state = 3;
        return true;
    }

    std::string nName = norm(it.name), nStem = norm(stem(it.file)), nAuthor = norm(it.author);
    struct Scored {
        int score;
        Candidate c;
    };
    std::vector<Scored> scored;
    for (auto& h : hits) {
        std::string owner = h.fullName.substr(0, h.fullName.find('/'));
        std::string rname = norm(h.fullName.substr(h.fullName.find('/') + 1));
        int s = 0;
        std::string why;
        if (!nAuthor.empty() && norm(owner) == nAuthor) { s += 3; why = tr("scan/author_match"); }
        if (rname == nName || rname == nStem) { s += 2; why += (why.empty() ? "" : ", ") + tr("scan/name_match"); }
        else if (!rname.empty() && (nName.find(rname) != std::string::npos || rname.find(nName) != std::string::npos)) {
            s += 1;
            why += (why.empty() ? "" : ", ") + tr("scan/name_similar");
        }
        if (why.empty()) why = tr("common/stars", h.stars);
        scored.push_back({s, {h.fullName, why}});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) { return a.score > b.score; });

    // confirmation: an .nro with the same name in the releases (at most 3 candidates)
    int checked = 0;
    for (auto& sc : scored) {
        if (sc.score <= 0 || checked >= 3) break;
        checked++;
        std::vector<gh::Release> rels;
        gh::Status rs = gh::releases(sc.c.repo, rels, 30);
        if (!rs.ok) {
            if (rs.rateLimited()) {
                it.state = 4;
                it.note = rs.error;
                return false;
            }
            continue;
        }
        if (hasFile(rels, it.file)) {
            it.state = 1;
            it.repo = sc.c.repo;
            it.tag = tagFor(rels, it.version);
            return true;
        }
    }
    for (size_t i = 0; i < scored.size() && i < 5; i++) it.candidates.push_back(scored[i].c);
    it.state = 2;
    return true;
}

/* ------------------------------------------------------------------ release picker */

ReleasePickerView::ReleasePickerView(const std::string& repo, const std::string& path,
                                     std::function<void(const std::string&)> onPick)
    : repo(repo), file(path.substr(path.rfind('/') + 1)), onPick(onPick) {
    getAppletFrameItem()->title = repo;
    onSelect = [this](int i) { pick(i); };
    setLoading(tr("repo/loading_releases"));
    struct R {
        gh::Status st;
        std::vector<gh::Release> rels;
        std::string name, version;
    };
    runAsync<R>(
        alive, [repo, path]() {
            R r;
            if (gh::fileExt(path) == "nro") {
                nro_info info;
                if (nro_read_info(path.c_str(), &info)) {
                    r.name = info.name;
                    r.version = info.version;
                }
            }
            r.st = gh::releases(repo, r.rels, 30);
            return r;
        },
        [this](R& r) {
            version = r.version;
            setStatus(tr("scan/installed_as", r.name.empty() ? file : r.name + "  (" + file + ")",
                         version.empty() ? tr("scan/unknown_version") : version));
            show(r.st, r.rels);
        });
}

void ReleasePickerView::show(const gh::Status& st, const std::vector<gh::Release>& rels) {
    if (!st.ok) {
        setEmpty(st.error);
        return;
    }
    releases = rels;
    if (releases.empty()) {
        setEmpty(tr("scan/no_releases"));
        return;
    }
    std::vector<Row> rows;
    for (auto& rel : releases) {
        Row row;
        row.title = rel.tag + (rel.name.empty() || rel.name == rel.tag ? "" : "  -  " + rel.name);
        std::string nros;
        for (auto& a : rel.assets)
            if (gh::fileExt(a.name) == gh::fileExt(file)) nros += (nros.empty() ? "" : ", ") + a.name;
        row.subtitle = rel.date + "   " + (nros.empty() ? tr("scan/no_ext", gh::fileExt(file)) : nros);
        bool same = !version.empty() && version_eq(rel.tag.c_str(), version.c_str());
        if (same) { row.detail = tr("scan/same_version"); row.tone = Tone::OK; }
        else if (releaseHasFile(rel, file)) { row.detail = tr("scan/same_file"); row.tone = Tone::WARN; }
        rows.push_back(row);
    }
    setRows(rows);
}

void ReleasePickerView::pick(int i) {
    std::string tag = releases[i].tag;
    Alive a = alive;
    std::string text = tr("scan/match_confirm", file, repo, tag);
    if (!version.empty() && !version_eq(tag.c_str(), version.c_str()))
        text += tr("scan/match_warn", version, tag);
    showConfirm(text, tr("scan/match"), [this, a, tag]() {
        if (*a && onPick) onPick(tag);
    });
}

// List of candidates for an unconfirmed .nro
class ChoiceView : public ListPage {
  public:
    ChoiceView(const Item& item, std::function<void(const std::string&, const std::string&)> onMatch)
        : item(item), onMatch(onMatch) {
        getAppletFrameItem()->title = item.name;
        setStatus(item.path + (item.author.empty() ? "" : tr("scan/by_author", item.author)) + tr("scan/choice_hint"));
        std::vector<Row> rows;
        for (auto& c : item.candidates) {
            Row r;
            r.title = c.repo;
            r.subtitle = c.reason;
            rows.push_back(r);
        }
        Row manual;
        manual.title = tr("scan/manual");
        rows.push_back(manual);
        setRows(rows);
        onSelect = [this](int i) {
            if (i < (int)this->item.candidates.size()) {
                open(this->item.candidates[i].repo);
                return;
            }
            Alive a = alive;
            askText("owner/repo", "", [this, a](std::string in) {
                if (!*a) return;
                std::string repo;
                if (!gh::normalizeRepo(in, repo)) {
                    showMessage(tr("scan/bad_format"));
                    return;
                }
                open(repo);
            });
        };
    }

  private:
    void open(const std::string& repo) {
        Alive a = alive;
        this->present(new ReleasePickerView(repo, item.path, [this, a, repo](const std::string& tag) {
            if (!*a) return;
            onMatch(repo, tag);
            // close the release list and then this one
            brls::AppletFrame* frame = this->getAppletFrame();
            if (!frame) return;
            frame->popContentView([frame]() { frame->popContentView(); });
        }));
    }

    Item item;
    std::function<void(const std::string&, const std::string&)> onMatch;
};

/* ------------------------------------------------------------------ ScanView */

ScanView::ScanView() : items(std::make_shared<std::vector<Item>>()) {
    getAppletFrameItem()->title = tr("scan/title");
    onSelect = [this](int i) {
        if (i >= (int)items->size()) return;
        Item& it = (*items)[i];
        if (it.state == 1 || it.state == 6) this->present(new RepoView(it.repo));
        else if (it.state == 2 || it.state == 3) choose(i);
    };
    registerAction(tr("scan/rescan"), brls::BUTTON_X, [this](brls::View*) {
        if (!running) start(true);
        return true;
    });
    start(false);
}

void ScanView::save() { saveCache(*items); }

void ScanView::start(bool full) {
    running = true;
    setStatus("");
    setLoading(tr("scan/reading"));
    auto list = items;
    Alive a = alive;
    runAsync<std::vector<Item>>(
        alive, []() {
            std::vector<Item> out;
            listNro("sdmc:/switch", 1, out);
            return out;
        },
        [this, list, a, full](std::vector<Item>& found) {
            // merge with tracking and with the results of previous visits
            std::map<std::string, Item> cache = full ? std::map<std::string, Item>() : loadCache();
            std::vector<size_t> pending;
            for (size_t i = 0; i < found.size(); i++) {
                Item& it = found[i];
                installed_t* tracked = nullptr;
                for (int j = 0; j < g_inst_count && !tracked; j++)
                    if (it.path == g_inst[j].path) tracked = &g_inst[j];
                if (tracked) {
                    it.state = 6;
                    it.repo = tracked->repo;
                    it.tag = tracked->tag;
                    continue;
                }
                auto c = cache.find(it.path);
                // cached and file unchanged: keep the result (pending choices or not found)
                if (c != cache.end() && c->second.size == it.size && (c->second.state == 2 || c->second.state == 3)) {
                    it.state = c->second.state;
                    it.candidates = c->second.candidates;
                    continue;
                }
                it.state = 0;  // new, changed, or removed from tracking: match it again
                pending.push_back(i);
            }
            *list = found;
            if (list->empty()) {
                running = false;
                setEmpty(tr("scan/none"));
                return;
            }
            save();
            if (pending.empty()) {
                running = false;
                refresh();
                return;
            }
            refresh();
            std::vector<Item> work;
            for (size_t i : pending) work.push_back((*list)[i]);
            jobs::post([this, list, a, work, pending]() mutable {
                for (size_t k = 0; k < work.size() && *a && !jobs::stopping(); k++) {
                    bool more = match(work[k]);
                    Item done = work[k];
                    size_t i = pending[k];
                    brls::sync([this, list, a, i, done]() {
                        if (!*a || i >= list->size()) return;
                        Item d = done;
                        if (d.state == 1) {
                            if (!inst_find(d.repo.c_str(), "nro")) store::track(d.repo, d.tag, d.file, d.path, "nro");
                            d.state = 6;
                        }
                        (*list)[i] = d;
                        save();
                        refresh();
                    });
                    if (!more) {
                        for (size_t j = k + 1; j < work.size(); j++) {
                            size_t idx = pending[j];
                            brls::sync([list, a, idx]() {
                                if (*a && idx < list->size()) (*list)[idx].state = 5;
                            });
                        }
                        break;
                    }
                }
                brls::sync([this, a]() {
                    if (!*a) return;
                    running = false;
                    save();
                    refresh();
                });
            });
        });
}

void ScanView::refresh() {
    int done = 0, todo = 0;
    std::vector<Row> rows;
    for (auto& it : *items) {
        Row r;
        r.title = it.name + (it.version.empty() ? "" : "  " + it.version);
        r.subtitle = it.path + (it.author.empty() ? "" : tr("scan/by_author", it.author));
        switch (it.state) {
            case 0: r.detail = tr("scan/pending"); r.tone = Tone::DIM; break;
            case 1:
            case 6: r.detail = it.repo; r.tone = Tone::OK; break;
            case 2:
                r.detail = it.candidates.size() == 1 ? tr("scan/to_confirm", it.candidates[0].repo)
                                                     : tr("scan/choose_among", it.candidates.size());
                r.tone = Tone::WARN;
                todo++;
                break;
            case 3: r.detail = tr("scan/not_found"); r.tone = Tone::DIM; todo++; break;
            case 4: r.detail = tr("scan/error"); r.tone = Tone::ERR; break;
            case 5: r.detail = tr("scan/skipped"); r.tone = Tone::DIM; break;
        }
        done += it.state != 0;
        rows.push_back(r);
    }
    if (running)
        setStatus(tr("scan/matching", done, items->size()) + (http_has_token() ? std::string() : tr("scan/no_token")));
    else
        setStatus(todo ? tr("scan/todo", todo) : tr("scan/rescan_all"));
    setRows(rows);
}

void ScanView::choose(int index) {
    Item it = (*items)[index];
    auto list = items;
    Alive a = alive;
    this->present(new ChoiceView(it, [this, list, a, index, it](const std::string& repo, const std::string& tag) {
        if (!*a || index >= (int)list->size()) return;
        Item upd = it;
        upd.state = 6;
        upd.repo = repo;
        upd.tag = tag;
        (*list)[index] = upd;
        store::track(repo, tag, it.file, it.path, "nro");
        save();
        refresh();
    }));
}

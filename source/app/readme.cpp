#include "readme.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace readme {

static std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

static bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }

/* ------------------------------------------------------------------ base64 */

std::string base64Decode(const std::string& in) {
    std::string out;
    unsigned val = 0;
    int bits = 0;
    for (unsigned char c : in) {
        int d;
        if (c >= 'A' && c <= 'Z') d = c - 'A';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
        else if (c >= '0' && c <= '9') d = c - '0' + 52;
        else if (c == '+') d = 62;
        else if (c == '/') d = 63;
        else continue;  // a capo, '=', spazi
        val = (val << 6) | (unsigned)d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += (char)((val >> bits) & 0xFF);
        }
    }
    return out;
}

/* ------------------------------------------------------------------ immagini */

static bool isNoise(const std::string& url) {
    static const char* bad[] = {"shields.io", "badge", "badgen", "travis-ci", "circleci", "appveyor", "codecov",
                                "coveralls", "/workflows/", "/actions/", "discord", "ko-fi", "paypal", "patreon",
                                "buymeacoffee", "liberapay", "opencollective", "sponsor", "donate", "star-history",
                                "contrib.rocks", "forthebadge", "visitor", "hits.seeyoufarm", "komarev", ".svg",
                                "readme-typing", "github-readme-stats", "trackgit", "flat-square"};
    std::string u = lower(url);
    for (const char* b : bad)
        if (u.find(b) != std::string::npos) return true;
    return false;
}

static std::string resolve(std::string url, const std::string& rawBase, const std::string& repo) {
    url = trim(url);
    if (!url.empty() && url.front() == '<' && url.back() == '>') url = url.substr(1, url.size() - 2);
    if (url.empty() || startsWith(url, "data:") || url[0] == '#') return "";
    if (startsWith(url, "//")) return "https:" + url;
    if (startsWith(url, "http://") || startsWith(url, "https://")) {
        // github.com/o/r/blob/<ref>/file -> raw.githubusercontent.com/o/r/<ref>/file
        static const std::string gh = "://github.com/";
        size_t p = url.find(gh);
        if (p != std::string::npos) {
            std::string rest = url.substr(p + gh.size());
            size_t s1 = rest.find('/'), s2 = s1 == std::string::npos ? s1 : rest.find('/', s1 + 1);
            if (s2 != std::string::npos && rest.compare(s2, 6, "/blob/") == 0) {
                std::string path = rest.substr(0, s2) + "/" + rest.substr(s2 + 6);
                size_t q = path.find('?');
                if (q != std::string::npos) path.resize(q);
                return "https://raw.githubusercontent.com/" + path;
            }
        }
        return url;
    }
    if (url[0] == '/') return "https://raw.githubusercontent.com/" + repo + "/HEAD" + url;
    while (startsWith(url, "./")) url = url.substr(2);
    return rawBase + url;
}

std::vector<std::string> images(const std::string& md, const std::string& rawBase, const std::string& repo,
                                size_t maxCount) {
    std::vector<std::pair<size_t, std::string>> found;
    // markdown: ![alt](url "titolo")
    for (size_t p = md.find("!["); p != std::string::npos; p = md.find("![", p + 2)) {
        size_t close = md.find("](", p + 2);
        size_t nl = md.find('\n', p);
        if (close == std::string::npos || (nl != std::string::npos && close > nl)) continue;
        size_t start = close + 2, end = start;
        while (end < md.size() && md[end] != ')' && md[end] != ' ' && md[end] != '\n') end++;
        found.push_back({p, md.substr(start, end - start)});
    }
    // HTML: <img ... src="url">
    std::string lmd = lower(md);
    for (size_t p = lmd.find("<img"); p != std::string::npos; p = lmd.find("<img", p + 4)) {
        size_t gt = lmd.find('>', p);
        size_t s = lmd.find("src", p);
        if (s == std::string::npos || (gt != std::string::npos && s > gt)) continue;
        s += 3;
        while (s < md.size() && (md[s] == ' ' || md[s] == '=')) s++;
        if (s >= md.size()) break;
        char q = md[s];
        size_t start = s, end;
        if (q == '"' || q == '\'') {
            start = s + 1;
            end = md.find(q, start);
        } else {
            end = start;
            while (end < md.size() && md[end] != ' ' && md[end] != '>') end++;
        }
        if (end == std::string::npos) continue;
        found.push_back({p, md.substr(start, end - start)});
    }
    std::sort(found.begin(), found.end(),
              [](const std::pair<size_t, std::string>& a, const std::pair<size_t, std::string>& b) {
                  return a.first < b.first;
              });

    std::vector<std::string> out;
    for (auto& f : found) {
        std::string u = resolve(f.second, rawBase, repo);
        if (u.empty() || isNoise(u) || std::find(out.begin(), out.end(), u) != out.end()) continue;
        out.push_back(u);
        if (out.size() >= maxCount) break;
    }
    return out;
}

/* ------------------------------------------------------------------ riassunto */

// testo leggibile da una riga di markdown/HTML
static std::string cleanInline(const std::string& in) {
    std::string s;
    // immagini via, link ridotti al testo
    for (size_t i = 0; i < in.size();) {
        if (in.compare(i, 2, "![") == 0) {
            size_t close = in.find("](", i);
            size_t end = close == std::string::npos ? close : in.find(')', close);
            if (end != std::string::npos) { i = end + 1; continue; }
        }
        if (in[i] == '[') {
            size_t close = in.find(']', i);
            if (close != std::string::npos && close + 1 < in.size() && (in[close + 1] == '(' || in[close + 1] == '[')) {
                size_t end = in.find(in[close + 1] == '(' ? ')' : ']', close + 1);
                if (end != std::string::npos) {
                    s += in.substr(i + 1, close - i - 1);
                    i = end + 1;
                    continue;
                }
            }
        }
        if (in[i] == '<') {
            size_t end = in.find('>', i);
            if (end != std::string::npos) { i = end + 1; s += ' '; continue; }
        }
        s += in[i++];
    }
    // enfasi e codice
    std::string t;
    for (size_t i = 0; i < s.size(); i++) {
        if (s.compare(i, 2, "**") == 0 || s.compare(i, 2, "__") == 0 || s.compare(i, 2, "~~") == 0) { i++; continue; }
        if (s[i] == '`' || s[i] == '*') continue;
        t += s[i];
    }
    // entità più comuni
    static const std::pair<const char*, const char*> ents[] = {
        {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&nbsp;", " "}};
    for (auto& e : ents)
        for (size_t p; (p = t.find(e.first)) != std::string::npos;) t.replace(p, std::string(e.first).size(), e.second);
    // spazi multipli
    std::string o;
    for (char c : t) {
        if (std::isspace((unsigned char)c)) {
            if (!o.empty() && o.back() != ' ') o += ' ';
        } else {
            o += c;
        }
    }
    return trim(o);
}

static bool allOf(const std::string& s, char c) {
    return s.size() >= 3 && std::all_of(s.begin(), s.end(), [c](char x) { return x == c || x == ' '; });
}

static bool isListItem(const std::string& s) {
    if (s.size() >= 2 && (s[0] == '-' || s[0] == '*' || s[0] == '+') && s[1] == ' ') return true;
    size_t i = 0;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) i++;
    return i > 0 && i + 1 < s.size() && (s[i] == '.' || s[i] == ')') && s[i + 1] == ' ';
}

std::string summary(const std::string& md, size_t maxChars) {
    std::vector<std::string> paras;
    std::string para;
    int paraLines = 0;
    bool fence = false;
    size_t total = 0;

    auto endPara = [&]() {
        std::string p = trim(para);
        // le frasi troppo corte sono quasi sempre titoli, firme o didascalie
        if (p.size() >= 40) {
            paras.push_back(p);
            total += p.size();
        }
        para.clear();
        paraLines = 0;
    };

    size_t pos = 0;
    while (pos <= md.size() && paras.size() < 2 && total < maxChars) {
        size_t nl = md.find('\n', pos);
        std::string raw = md.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? md.size() + 1 : nl + 1;
        std::string line = trim(raw);
        std::string ll = lower(line);

        if (startsWith(line, "```") || startsWith(line, "~~~")) {
            endPara();
            fence = !fence;
            continue;
        }
        if (fence) continue;
        if (line.empty() || line[0] == '#' || line[0] == '|' || isListItem(line) ||
            (ll.size() > 2 && ll[0] == '<' && ll[1] == 'h' && std::isdigit((unsigned char)ll[2]))) {
            endPara();
            continue;
        }
        if (allOf(line, '=') || allOf(line, '-') || allOf(line, '*') || allOf(line, '_')) {
            // sottolineatura di un titolo: il paragrafo di una riga sopra era il titolo
            if (paraLines <= 1) { para.clear(); paraLines = 0; }
            endPara();
            continue;
        }
        if (line[0] == '>') line = trim(line.substr(1));
        std::string text = cleanInline(line);
        if (text.empty()) {
            endPara();
            continue;
        }
        para += (para.empty() ? "" : " ") + text;
        paraLines++;
    }
    if (paras.size() < 2 && total < maxChars) endPara();

    std::string out;
    for (auto& p : paras) out += (out.empty() ? "" : "\n") + p;
    if (out.size() > maxChars) {
        size_t cut = out.rfind(' ', maxChars);
        out = out.substr(0, cut == std::string::npos || cut < maxChars / 2 ? maxChars : cut) + "...";
    }
    return out;
}

/* ------------------------------------------------------------------ ridimensionamento */

std::vector<unsigned char> fitSquare(const unsigned char* src, int w, int h, int size) {
    std::vector<unsigned char> dst((size_t)size * size * 4, 0);
    if (!src || w <= 0 || h <= 0 || size <= 0) return dst;
    float scale = std::min((float)size / w, (float)size / h);
    int dw = std::max(1, (int)std::lround(w * scale)), dh = std::max(1, (int)std::lround(h * scale));
    int ox = (size - dw) / 2, oy = (size - dh) / 2;
    for (int y = 0; y < dh; y++) {
        int sy0 = (int)((long long)y * h / dh), sy1 = std::max(sy0 + 1, (int)((long long)(y + 1) * h / dh));
        sy1 = std::min(sy1, h);
        for (int x = 0; x < dw; x++) {
            int sx0 = (int)((long long)x * w / dw), sx1 = std::max(sx0 + 1, (int)((long long)(x + 1) * w / dw));
            sx1 = std::min(sx1, w);
            // media pesata sull'alfa, così i bordi trasparenti non scuriscono il colore
            double r = 0, g = 0, b = 0, a = 0;
            int n = 0;
            for (int sy = sy0; sy < sy1; sy++)
                for (int sx = sx0; sx < sx1; sx++) {
                    const unsigned char* p = src + ((size_t)sy * w + sx) * 4;
                    double al = p[3];
                    r += p[0] * al;
                    g += p[1] * al;
                    b += p[2] * al;
                    a += al;
                    n++;
                }
            unsigned char* d = &dst[((size_t)(oy + y) * size + (ox + x)) * 4];
            if (a > 0) {
                d[0] = (unsigned char)std::lround(r / a);
                d[1] = (unsigned char)std::lround(g / a);
                d[2] = (unsigned char)std::lround(b / a);
            }
            d[3] = (unsigned char)std::lround(a / n);
        }
    }
    return dst;
}

}  // namespace readme

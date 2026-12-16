#pragma once
// GitHub API access. All functions block: call them from the
// worker thread (brls::async), never from the UI thread.

#include <functional>
#include <string>
#include <vector>

namespace gh {

struct Asset {
    std::string name, url;
    double size = 0;
    int downloads = 0;
};

struct Release {
    std::string tag, name, date, body;
    bool prerelease = false;
    std::vector<Asset> assets;
};

struct RepoHit {
    std::string fullName, description, language, url;
    int stars = 0;
    std::string relTag, relDate;  // latest release
    int relState = 0;             // 1 = ok, 2 = no release, -1 = error
    int relWanted = 0;            // .nro/.nsp files in the latest release
};

// Result of a call: ok, or a readable error message.
struct Status {
    bool ok = true;
    long http = 200;
    std::string error;
    bool rateLimited() const { return http == 403 || http == 429; }
};

Status releases(const std::string& repo, std::vector<Release>& out, int perPage = 50);
Status releaseByTag(const std::string& repo, const std::string& tag, Release& out);
// latest release, prereleases included
Status latestRelease(const std::string& repo, Release& out, bool& none);

// Search by name; then loads the latest release of every result and sorts
// newest first. progress(i, n, name) is called from the worker thread.
Status search(const std::string& query, std::vector<RepoHit>& out, int& totalCount,
              const std::function<void(int, int, const std::string&)>& progress);

// Most popular homebrew: repositories with the Switch homebrew topics, by stars,
// with the latest release of each. onHit receives every kept repo as soon as it is checked;
// progress and onHit are called from the worker thread.
Status popular(std::vector<RepoHit>& out, const std::function<void(int, int, const std::string&)>& progress,
               const std::function<void(const RepoHit&)>& onHit);

// Search only, without releases (for the SD scan)
Status searchRaw(const std::string& query, std::vector<RepoHit>& out, int perPage);

// "owner/repo" from free text or a github.com URL; false if invalid
bool normalizeRepo(const std::string& in, std::string& out);

std::string fileExt(const std::string& name);  // lowercase, without the dot
bool isWanted(const std::string& name);         // .nro / .nsp
std::string humanSize(double bytes);

// where to save an asset of a repo
std::string destDir(const std::string& repo, const std::string& assetName);

}  // namespace gh

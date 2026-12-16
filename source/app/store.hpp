#pragma once
// Shared app state (tracking of installed items) and the operations that change it.
// All functions here must be called from the UI thread.

#include <functional>
#include <string>
#include <vector>

#include "github.hpp"
#include "installed.h"
#include "ui.hpp"

namespace store {

void init();

// notifies the interested views that tracking changed
void changed();
void listen(Alive alive, std::function<void()> cb);

// asks for confirmation and downloads the asset, then updates tracking
void download(const std::string& repo, const std::string& tag, const gh::Asset& asset);

// background downloads (queued, one at a time)
struct DownloadInfo {
    std::string name, repo, text;  // the running one; text = progress
    int queued = 0;                // others queued
};
bool downloadStatus(DownloadInfo& out);                       // false if no download
void listenDownloads(Alive alive, std::function<void()> cb);  // progress, on the UI thread
void showDownload();                                          // reopens the dialog of the running one
int downloadsPending();
void stopDownloads();  // exit: stops and joins the download thread

// if the SD already has an untracked .nro of the repo, adds it to tracking
void adoptExisting(Alive alive, const std::string& repo, const std::vector<gh::Release>& releases);

// checks updates for all tracked items; progress(i, n, repo) on the UI thread
void checkUpdates(Alive alive, std::function<void(int, int, const std::string&)> progress,
                  std::function<void(const std::string& error)> done);

// updates an entry: if the new release has a single file with the same extension it downloads it,
// otherwise it calls chooseFrom with the release to let the user choose
void updateEntry(Alive alive, int index, std::function<void(const std::string&, const gh::Release&)> chooseFrom);

// adds an .nro found on the SD to tracking (called on the UI thread)
void track(const std::string& repo, const std::string& tag, const std::string& file, const std::string& path,
           const std::string& ext);

// changes the recorded release of an entry (repo, ext), leaving the rest as is
void retag(const std::string& repo, const std::string& ext, const std::string& tag);

// path of GHBrews' own .nro (argv[0]), empty if unknown
extern std::string selfPath;

// filesystem helpers (any thread)
void mkdirs(const std::string& path);
bool fileExists(const std::string& path);
std::string safeFilename(const std::string& name);

}  // namespace store

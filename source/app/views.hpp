#pragma once

#include <functional>
#include <string>
#include <vector>

#include "github.hpp"
#include "ui.hpp"

// Releases of a repository
class RepoView : public ListPage {
  public:
    explicit RepoView(const std::string& repo);

  private:
    void load();
    void refresh();
    void updateHeader();
    void retagFocused();
    void deleteInstalled();
    std::string repo;
    std::vector<gh::Release> releases;
};

// Files of a release
class AssetsView : public ListPage {
  public:
    // preferName: installed file; the matching one goes on top, highlighted
    AssetsView(const std::string& repo, const gh::Release& release, const std::string& preferName = "");

  private:
    void refresh();
    std::string repo;
    gh::Release release;
    std::string preferName;
    bool showAll = false;
    std::vector<int> visible;  // indices into release.assets
};

// Releases of a repository, to pick the one matching an installed file.
// Reads the version from the NACP (for .nro files) and highlights the matching release.
class ReleasePickerView : public ListPage {
  public:
    ReleasePickerView(const std::string& repo, const std::string& path, std::function<void(const std::string&)> onPick);
    void setOnPick(std::function<void(const std::string&)> cb) { onPick = cb; }

  private:
    void show(const gh::Status& st, const std::vector<gh::Release>& rels);
    void pick(int index);
    std::string repo, file, version;
    std::function<void(const std::string&)> onPick;
    std::vector<gh::Release> releases;
};

// "Popular" tab: most starred Switch homebrew on GitHub
class PopularTab : public ListPage {
  public:
    PopularTab();
    ~PopularTab() override;
    static brls::View* create() { return new PopularTab(); }
    void refresh();

  private:
    void load();
};

// "Search" tab
class SearchTab : public ListPage {
  public:
    SearchTab();
    ~SearchTab() override;
    static brls::View* create() { return new SearchTab(); }

  private:
    void ask();
    void run(const std::string& query);
    void refresh();
};

// "Installed" tab
class InstalledTab : public ListPage {
  public:
    InstalledTab();
    static brls::View* create() { return new InstalledTab(); }

  private:
    void refresh();
    void checkUpdates();
    enum { ACT_LAUNCH, ACT_RELEASES, ACT_RETAG, ACT_REMOVE };
    void showActions();
    void runAction(int action, int index);  // index in g_inst
    static bool canLaunch();
    static std::string lastCheckText();
    int entryAt(int row) const;  // index into g_inst, -1 if the row is an action
    bool downloadRow(Row& out) const;  // row of the running download, false if none
    void updateDownloadRow();
    bool checking = false;
    bool hasDownloadRow = false;
    int actionRows = 2;  // rows before the entries: scan, updates, [download]
};

// SD scan to match the .nro files on the card with GitHub repositories.
// Results are kept in sdmc:/config/ghbrews/scan.json between visits.
class ScanView : public ListPage {
  public:
    ScanView();

    struct Candidate {
        std::string repo, reason;
    };
    struct Item {
        std::string path, file, name, author, version;
        long long size = 0;
        int state = 0;  // 0 pending, 1 matched, 2 to choose, 3 not found, 4 error, 5 skipped, 6 tracked
        std::string repo, tag, note;
        std::vector<Candidate> candidates;
    };

  private:
    void start(bool full);
    void refresh();
    void choose(int index);
    void save();
    std::shared_ptr<std::vector<Item>> items;
    bool running = false;
};

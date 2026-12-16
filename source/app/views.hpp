#pragma once

#include <functional>
#include <string>
#include <vector>

#include "github.hpp"
#include "ui.hpp"

// Release di un repository
class RepoView : public ListPage {
  public:
    explicit RepoView(const std::string& repo);

  private:
    void load();
    void refresh();
    void updateHeader();
    void retagFocused();
    std::string repo;
    std::vector<gh::Release> releases;
};

// File di una release
class AssetsView : public ListPage {
  public:
    // preferName: file installato; quello corrispondente va in cima ed evidenziato
    AssetsView(const std::string& repo, const gh::Release& release, const std::string& preferName = "");

  private:
    void refresh();
    std::string repo;
    gh::Release release;
    std::string preferName;
    bool showAll = false;
    std::vector<int> visible;  // indici in release.assets
};

// Release di un repository per scegliere quella che corrisponde a un file installato.
// Legge la versione dal NACP (per gli .nro) ed evidenzia la release corrispondente.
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

// Tab "Popolari": homebrew Switch più stellati su GitHub
class PopularTab : public ListPage {
  public:
    PopularTab();
    ~PopularTab() override;
    static brls::View* create() { return new PopularTab(); }
    void refresh();

  private:
    void load();
};

// Tab "Cerca"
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

// Tab "Installati"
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
    int entryAt(int row) const;  // indice in g_inst, -1 se la riga è un'azione
    bool downloadRow(Row& out) const;  // riga del download in corso, false se nessuno
    void updateDownloadRow();
    bool checking = false;
    bool hasDownloadRow = false;
    int actionRows = 2;  // righe prima delle voci: scansione, aggiornamenti, [download]
};

// Scansione della SD per abbinare gli .nro presenti ai repository GitHub.
// I risultati restano in sdmc:/config/ghbrowser/scan.json tra una visita e l'altra.
class ScanView : public ListPage {
  public:
    ScanView();

    struct Candidate {
        std::string repo, reason;
    };
    struct Item {
        std::string path, file, name, author, version;
        long long size = 0;
        int state = 0;  // 0 in attesa, 1 abbinato, 2 da scegliere, 3 non trovato, 4 errore, 5 saltato, 6 tracciato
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

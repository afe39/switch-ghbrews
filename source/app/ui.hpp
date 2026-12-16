#pragma once
// Shared UI components: two-line cell, generic list, dialogs, background work, translations.

#include <atomic>
#include <borealis.hpp>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Translated UI text: key in resources/i18n/<locale>/app.json (en-US is the fallback),
// with fmt-style {} placeholders.
template <typename... Args>
std::string tr(const std::string& key, Args&&... args) {
    return brls::getStr("app/" + key, std::forward<Args>(args)...);
}

// Liveness flag of a view: async callbacks check it before touching the view.
using Alive = std::shared_ptr<std::atomic<bool>>;
inline Alive makeAlive() { return std::make_shared<std::atomic<bool>>(true); }

// Job queue on our own thread (network and SD calls are slow and must block
// neither the UI nor borealis' async thread). Jobs run one at a time.
namespace jobs {
void post(std::function<void()> job);
bool stopping();  // true while exiting: long jobs must finish
void shutdown();  // call before exiting: stops and joins the thread
bool onWorkerThread();
// From inside a job: runs fn(0..n-1) on `width` threads (this one included) and waits
// for the end. fn returning false stops everything (indices not yet started never run).
void parallel(size_t n, const std::function<bool(size_t)>& fn, int width = 4);
}

enum class Tone { NORMAL, DIM, OK, WARN, ERR };

struct Row {
    std::string title, subtitle, detail;
    Tone tone = Tone::NORMAL;
    bool placeholder = false;  // informational row (empty list, loading): not selectable
    std::string media;  // owner/repo repository: icon on the left (empty = no icon column)
};

class ItemCell : public brls::RecyclerCell {
  public:
    ItemCell();
    static ItemCell* create() { return new ItemCell(); }

    BRLS_BIND(brls::Label, title, "title");
    BRLS_BIND(brls::Label, subtitle, "subtitle");
    BRLS_BIND(brls::Label, detail, "detail");
    BRLS_BIND(brls::Image, icon, "icon");
};

// Page with a status line on top and a list below.
class ListPage : public brls::Box {
  public:
    ListPage();
    ~ListPage() override;

    void setStatus(const std::string& text);
    void setRows(std::vector<Row> rows);
    void setLoading(const std::string& text);  // a single placeholder row
    void setEmpty(const std::string& text);
    // box on top with the repository image and a text (empty = hidden)
    void setHeader(const std::string& repo, const std::string& text);

    // index of the focused row, -1 if none (or a placeholder)
    int focusedRow() const;

    std::function<void(int)> onSelect;
    Alive alive = makeAlive();

  protected:
    void setRow(size_t index, const Row& row);  // updates a single existing row
    void updateMedia();  // icons arrived: updates the cells without reloading the list

    brls::Box* header;
    brls::Image* headerIcon;
    brls::Label* headerText;
    std::string headerRepo;
    void onCellClick(size_t index);
    int cellIndexOf(brls::View* view) const;  // cell containing view, -1 if none

    brls::Label* status;
    brls::ScrollingFrame* scroll;
    brls::Box* content;
    std::vector<ItemCell*> cells;  // one per row, same order
    std::vector<Row> rows;
};

// Runs work() on the worker thread and then done() on the UI thread,
// only if the view is still alive.
template <typename T>
void runAsync(Alive alive, std::function<T()> work, std::function<void(T&)> done) {
    jobs::post([alive, work, done]() {
        if (!*alive) return;
        auto result = std::make_shared<T>(work());
        brls::sync([alive, done, result]() {
            if (*alive) done(*result);
        });
    });
}

void showMessage(const std::string& text);
void showConfirm(const std::string& text, const std::string& okLabel, std::function<void()> onOk);
// system keyboard; onText is called only if the text is not empty
void askText(const std::string& header, const std::string& initial, std::function<void(std::string)> onText);

// multi-line text cut down to the first non-empty lines
std::string firstLines(const std::string& text, int maxLines, size_t maxChars);

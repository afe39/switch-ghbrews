#include "ui.hpp"
#include "dlog.h"
#include "media.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace jobs {
static std::mutex mtx;
static std::condition_variable cv;
static std::deque<std::function<void()>> queue;
static std::thread worker;
static std::atomic<bool> stoppingFlag{false};

bool stopping() { return stoppingFlag; }

void post(std::function<void()> job) {
    std::lock_guard<std::mutex> lock(mtx);
    if (stoppingFlag) return;
    queue.push_back(std::move(job));
    if (!worker.joinable()) {
        dlog("starting jobs thread");
        worker = std::thread([]() {
            dlog("jobs thread started");
            for (;;) {
                std::function<void()> next;
                {
                    std::unique_lock<std::mutex> lk(mtx);
                    cv.wait(lk, [] { return !queue.empty() || stoppingFlag; });
                    if (stoppingFlag) break;
                    next = std::move(queue.front());
                    queue.pop_front();
                }
                dlog("job start");
                try {
                    next();
                } catch (const std::exception& e) {
                    dlog("EXCEPTION in job: %s", e.what());
                } catch (...) {
                    dlog("unknown EXCEPTION in job");
                }
                dlog("job end");
            }
            dlog("jobs thread stopped");
        });
    }
    cv.notify_one();
}

void parallel(size_t n, const std::function<bool(size_t)>& fn, int width) {
    std::atomic<size_t> next{0};
    std::atomic<bool> stop{false};
    auto work = [&]() {
        for (;;) {
            if (stop || stoppingFlag) return;
            size_t i = next++;
            if (i >= n) return;
            bool go = true;
            try {
                go = fn(i);
            } catch (const std::exception& e) {
                dlog("EXCEPTION in parallel: %s", e.what());
            } catch (...) {
                dlog("unknown EXCEPTION in parallel");
            }
            if (!go) stop = true;
        }
    };
    std::vector<std::thread> helpers;
    for (int k = 1; k < width && (size_t)k < n; k++) helpers.emplace_back(work);
    work();
    for (auto& t : helpers) t.join();
}

bool onWorkerThread() { return worker.joinable() && std::this_thread::get_id() == worker.get_id(); }

void shutdown() {
    {
        std::lock_guard<std::mutex> lock(mtx);
        stoppingFlag = true;
        queue.clear();
    }
    cv.notify_all();
    if (worker.joinable()) worker.join();
}
}  // namespace jobs

using namespace brls::literals;

ItemCell::ItemCell() {
    this->inflateFromXMLRes("xml/cells/item.xml");
    icon->setFreeTexture(false);  // icon textures are shared and stay alive
}

// shared texture (owned by media): 0 = empty box
static void showIcon(brls::Image* img, int tex) {
    if (tex > 0) {
        if (img->getTexture() != tex) img->innerSetImage(tex);
    } else {
        img->clear();
    }
}

static const float ROW_HEIGHT_SINGLE = 64;
static const float ROW_HEIGHT_DOUBLE = 88;

// Simple list: one cell per row inside a ScrollingFrame, updated in place.
// (borealis' RecyclerFrame, which recycles cells, left duplicate overlapping cells
// and removed the selected one while scrolling.)

static void fillCell(ItemCell* cell, const Row& r) {
    auto theme = brls::Application::getTheme();
    cell->title->setText(r.title);
    cell->subtitle->setText(r.subtitle);
    cell->subtitle->setVisibility(r.subtitle.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    cell->detail->setText(r.detail);
    // in borealis an empty Label takes all the free width and squeezes the title
    cell->detail->setVisibility(r.detail.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    NVGcolor c = theme["brls/text"];
    switch (r.tone) {
        case Tone::DIM: c = theme["brls/text_disabled"]; break;
        case Tone::OK: c = nvgRGB(80, 200, 120); break;
        case Tone::WARN: c = nvgRGB(240, 180, 40); break;
        case Tone::ERR: c = nvgRGB(230, 80, 80); break;
        default: break;
    }
    cell->detail->setTextColor(c);
    cell->title->setTextColor(r.placeholder ? theme["brls/text_disabled"] : theme["brls/text"]);
    if (r.media.empty()) {
        cell->icon->clear();
        cell->icon->setVisibility(brls::Visibility::GONE);
    } else {
        showIcon(cell->icon, media::repoIcon(r.media));
        cell->icon->setVisibility(brls::Visibility::VISIBLE);
    }
    cell->setHeight(r.subtitle.empty() ? ROW_HEIGHT_SINGLE : ROW_HEIGHT_DOUBLE);
}

ListPage::ListPage() {
    this->setAxis(brls::Axis::COLUMN);
    this->setGrow(1.0f);

    header = new brls::Box(brls::Axis::ROW);
    header->setAlignItems(brls::AlignItems::CENTER);
    header->setMargins(16, 40, 0, 40);
    header->setVisibility(brls::Visibility::GONE);
    headerIcon = new brls::Image();
    headerIcon->setFreeTexture(false);  // shared texture, media frees it
    headerIcon->setWidth(media::ICON_SIZE);
    headerIcon->setHeight(media::ICON_SIZE);
    headerIcon->setMarginRight(20);
    header->addView(headerIcon);
    headerText = new brls::Label();
    headerText->setFontSize(18);
    headerText->setGrow(1.0f);
    headerText->setShrink(1.0f);
    header->addView(headerText);
    this->addView(header);

    status = new brls::Label();
    status->setFontSize(18);
    status->setSingleLine(true);
    status->setTextColor(brls::Application::getTheme()["brls/text_disabled"]);
    status->setMargins(20, 40, 0, 40);
    status->setVisibility(brls::Visibility::GONE);
    this->addView(status);

    scroll = new brls::ScrollingFrame();
    scroll->setGrow(1.0f);
    content = new brls::Box(brls::Axis::COLUMN);
    content->setPadding(10, 40, 20, 40);
    scroll->setContentView(content);
    this->addView(scroll);

    media::listen(alive, [this]() { updateMedia(); });
}

void ListPage::setHeader(const std::string& repo, const std::string& text) {
    headerRepo = repo;
    headerText->setText(text);
    header->setVisibility(repo.empty() && text.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    headerIcon->setVisibility(repo.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    if (!repo.empty()) showIcon(headerIcon, media::repoIcon(repo));
}

void ListPage::updateMedia() {
    if (!headerRepo.empty()) showIcon(headerIcon, media::repoIcon(headerRepo));
    for (size_t i = 0; i < cells.size() && i < rows.size(); i++)
        if (!rows[i].media.empty()) showIcon(cells[i]->icon, media::repoIcon(rows[i].media));
}

ListPage::~ListPage() { *alive = false; }

void ListPage::setStatus(const std::string& text) {
    status->setText(text);
    status->setVisibility(text.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
}

void ListPage::onCellClick(size_t index) {
    if (index >= rows.size() || rows[index].placeholder) return;
    if (onSelect) onSelect((int)index);
}

void ListPage::setRows(std::vector<Row> newRows) {
    rows = std::move(newRows);
    // always at least one row: deleting the focused cell with no other one to move focus to
    // would leave borealis with a pointer to a destroyed view
    if (rows.empty()) {
        Row r;
        r.title = tr("ui/no_items");
        r.placeholder = true;
        rows.push_back(r);
    }

    // missing cells
    while (cells.size() < rows.size()) {
        size_t index = cells.size();
        ItemCell* cell = ItemCell::create();
        cell->registerClickAction([this, index](brls::View*) {
            onCellClick(index);
            return true;
        });
        content->addView(cell);
        cells.push_back(cell);
    }

    // extra cells: if one of them has focus, move it before deleting them
    if (cells.size() > rows.size()) {
        int focused = cellIndexOf(brls::Application::getCurrentFocus());
        if (focused >= (int)rows.size()) brls::Application::giveFocus(cells[rows.size() - 1]);
        while (cells.size() > rows.size()) {
            ItemCell* cell = cells.back();
            cells.pop_back();
            content->removeView(cell, true);
        }
    }

    for (size_t i = 0; i < rows.size(); i++) {
        cells[i]->setIndexPath(brls::IndexPath(0, (int)i));  // only for the separator line on top
        fillCell(cells[i], rows[i]);
    }
}

void ListPage::setRow(size_t index, const Row& row) {
    if (index >= rows.size() || index >= cells.size()) return;
    rows[index] = row;
    fillCell(cells[index], row);
}

void ListPage::setLoading(const std::string& text) {
    Row r;
    r.title = text;
    r.placeholder = true;
    setRows({r});
}

void ListPage::setEmpty(const std::string& text) { setLoading(text); }

int ListPage::cellIndexOf(brls::View* view) const {
    for (brls::View* v = view; v; v = v->hasParent() ? v->getParent() : nullptr)
        for (size_t i = 0; i < cells.size(); i++)
            if (cells[i] == v) return (int)i;
    return -1;
}

int ListPage::focusedRow() const {
    int i = cellIndexOf(brls::Application::getCurrentFocus());
    if (i < 0 || i >= (int)rows.size() || rows[i].placeholder) return -1;
    return i;
}

void showMessage(const std::string& text) {
    auto* d = new brls::Dialog(text);
    d->addButton("hints/ok"_i18n, []() {});
    d->open();
}

void showConfirm(const std::string& text, const std::string& okLabel, std::function<void()> onOk) {
    auto* d = new brls::Dialog(text);
    d->addButton("hints/cancel"_i18n, []() {});
    d->addButton(okLabel, onOk);
    d->open();
}

void askText(const std::string& header, const std::string& initial, std::function<void(std::string)> onText) {
    brls::Application::getImeManager()->openForText(
        [onText](std::string text) {
            if (!text.empty()) onText(text);
        },
        header, "", 200, initial);
}

std::string firstLines(const std::string& text, int maxLines, size_t maxChars) {
    std::string out, line;
    int lines = 0;
    for (size_t i = 0; i <= text.size() && lines < maxLines; i++) {
        char c = i < text.size() ? text[i] : '\n';
        if (c == '\r') continue;
        if (c == '\n') {
            if (!line.empty()) {
                if (line.size() > maxChars) line = line.substr(0, maxChars) + "...";
                out += (out.empty() ? "" : "\n") + line;
                lines++;
            }
            line.clear();
        } else {
            line += c;
        }
    }
    return out;
}

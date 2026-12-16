#pragma once
// Componenti UI condivisi: cella a due righe, lista generica, dialog, lavoro in background.

#include <atomic>
#include <borealis.hpp>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Flag di vita di una view: le callback asincrone lo controllano prima di toccarla.
using Alive = std::shared_ptr<std::atomic<bool>>;
inline Alive makeAlive() { return std::make_shared<std::atomic<bool>>(true); }

// Coda di lavoro su un thread nostro (le chiamate di rete e su SD sono lente e
// non devono bloccare né la UI né il thread async di borealis). I job girano uno alla volta.
namespace jobs {
void post(std::function<void()> job);
bool stopping();  // true durante l'uscita: i job lunghi devono terminare
void shutdown();  // da chiamare prima di uscire: ferma e attende il thread
bool onWorkerThread();
}

enum class Tone { NORMAL, DIM, OK, WARN, ERR };

struct Row {
    std::string title, subtitle, detail;
    Tone tone = Tone::NORMAL;
    bool placeholder = false;  // riga informativa (lista vuota, caricamento): non selezionabile
    std::string media;  // repository owner/repo: icona a sinistra (vuoto = nessuna colonna icona)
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

// Pagina con una riga di stato in alto e una lista sotto.
class ListPage : public brls::Box {
  public:
    ListPage();
    ~ListPage() override;

    void setStatus(const std::string& text);
    void setRows(std::vector<Row> rows);
    void setLoading(const std::string& text);  // una sola riga segnaposto
    void setEmpty(const std::string& text);
    // riquadro in alto con l'immagine del repository e un testo (vuoto = nascosto)
    void setHeader(const std::string& repo, const std::string& text);

    // indice della riga col focus, -1 se nessuna (o segnaposto)
    int focusedRow() const;

    std::function<void(int)> onSelect;
    Alive alive = makeAlive();

  protected:
    void setRow(size_t index, const Row& row);  // aggiorna una sola riga già presente
    void updateMedia();  // icone arrivate: aggiorna le celle senza ricaricare la lista

    brls::Box* header;
    brls::Image* headerIcon;
    brls::Label* headerText;
    std::string headerRepo;
    void onCellClick(size_t index);
    int cellIndexOf(brls::View* view) const;  // cella che contiene view, -1 se nessuna

    brls::Label* status;
    brls::ScrollingFrame* scroll;
    brls::Box* content;
    std::vector<ItemCell*> cells;  // una per riga, nello stesso ordine
    std::vector<Row> rows;
};

// Esegue work() sul thread di lavoro e poi done() sul thread della UI,
// solo se la view è ancora viva.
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
// tastiera di sistema; onText chiamata solo se il testo non è vuoto
void askText(const std::string& header, const std::string& initial, std::function<void(std::string)> onText);

// testo multilinea ridotto alle prime righe non vuote
std::string firstLines(const std::string& text, int maxLines, size_t maxChars);

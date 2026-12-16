#include <borealis.hpp>
#include <cstdlib>
#include <exception>
#include <typeinfo>

#include "dlog.h"
#include "http.h"
#include "installed.h"
#include "store.hpp"
#include "views.hpp"

// ferma il thread dei lavori: se sopravvive all'uscita fa crashare hbmenu
static void stopJobs() {
    http_set_abort(1);
    store::stopDownloads();
    if (!jobs::onWorkerThread()) jobs::shutdown();
}

static void logException(const char* where) {
    try {
        std::exception_ptr e = std::current_exception();
        if (e) std::rethrow_exception(e);
        dlog("%s: nessuna eccezione attiva", where);
    } catch (const std::exception& ex) {
        dlog("%s: %s (%s)", where, ex.what(), typeid(ex).name());
    } catch (...) {
        dlog("%s: eccezione di tipo sconosciuto", where);
    }
}

// Sotto le voci della barra laterale, in grigio, le scorciatoie che non stanno nella barra in basso.
static void addSidebarHints(brls::View* root) {
    try {
        auto* sidebar = dynamic_cast<brls::Sidebar*>(root->getView("brls/tab_frame/sidebar"));
        brls::SidebarItem* first = sidebar ? sidebar->getItem(0) : nullptr;
        auto* box = first && first->hasParent() ? dynamic_cast<brls::Box*>(first->getParent()) : nullptr;
        if (!box) return;
        auto* hints = new brls::Label();
        hints->setText("Scorciatoie negli Installati:\nR   cambia release\nZR   avvia\n-   rimuovi");
        hints->setFontSize(15);
        // grigio chiaro: leggibile sul tema scuro ma distinto dalle voci
        NVGcolor c = brls::Application::getTheme()["brls/text"];
        c.a = 0.7f;
        hints->setTextColor(c);
        hints->setMargins(30, 0, 0, 20);
        box->addView(hints);
    } catch (const std::exception& e) {
        dlog("scorciatoie nella barra laterale non aggiunte: %s", e.what());
    }
}

int main(int argc, char* argv[]) {
    data_migrate();
    dlog_open(GHB_DATA_DIR "/log.txt");
    dlog("avvio, build " __DATE__ " " __TIME__);
    std::set_terminate([]() {
        logException("std::terminate");
        stopJobs();
        std::abort();
    });
    brls::Platform::APP_LOCALE_DEFAULT = brls::LOCALE_AUTO;
    if (!brls::Application::init()) {
        brls::Logger::error("Impossibile inizializzare borealis");
        return EXIT_FAILURE;
    }
    brls::Application::createWindow("GH Browser");
    brls::Application::setGlobalQuit(true);

    dlog("borealis ok");
    http_init();
    dlog("curl ok");
    store::init();
    dlog("store ok, %d tracciati", g_inst_count);

    brls::Application::registerXMLView("PopularTab", PopularTab::create);
    brls::Application::registerXMLView("SearchTab", SearchTab::create);
    brls::Application::registerXMLView("InstalledTab", InstalledTab::create);

    try {
        brls::View* root = brls::View::createFromXMLResource("activity/main.xml");
        addSidebarHints(root);
        brls::Application::pushActivity(new brls::Activity(root));
        while (brls::Application::mainLoop())
            ;
    } catch (...) {
        logException("eccezione nel ciclo principale");
    }

    dlog("uscita: fermo i job");
    stopJobs();
    http_exit();
    dlog("uscita ok");
    return EXIT_SUCCESS;
}

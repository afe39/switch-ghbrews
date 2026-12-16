#include <borealis.hpp>
#ifdef __SWITCH__
#include <switch.h>
#endif
#include <cstdlib>
#include <exception>
#include <typeinfo>

#include "dlog.h"
#include "http.h"
#include "installed.h"
#include "store.hpp"
#include "views.hpp"

// stops the job thread: if it outlives the app, hbmenu crashes
static void stopJobs() {
    http_set_abort(1);
    store::stopDownloads();
    if (!jobs::onWorkerThread()) jobs::shutdown();
}

#ifdef __SWITCH__
// libnx exception handler: a crash (invalid memory access, etc.) does not end up
// in Atmosphère's fatal screen, which in applet mode forces a console reboot.
// Writes registers and backtrace to crash.txt and exits the process: back to Home.
// No locking newlib calls in here (fopen, dlog): the crash may have happened with a
// lock held. It writes with direct fs calls.
extern "C" {
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
void __libnx_exception_handler(ThreadExceptionDump* ctx);
}

static bool readable(u64 addr, u64 len) {
    MemoryInfo mi;
    u32 pi;
    if (R_FAILED(svcQueryMemory(&mi, &pi, addr))) return false;
    return (mi.perm & Perm_R) && addr + len <= mi.addr + mi.size;
}

static void writeCrashFile(const char* text, size_t len) {
    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    if (!fs) return;
    const char* path = "/config/ghbrews/crash.txt";
    fsFsDeleteFile(fs, path);
    if (R_FAILED(fsFsCreateFile(fs, path, len, 0))) return;
    FsFile f;
    if (R_FAILED(fsFsOpenFile(fs, path, FsOpenMode_Write, &f))) return;
    fsFileWrite(&f, 0, text, len, FsWriteOption_Flush);
    fsFileClose(&f);
}

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    static char buf[4096];
    size_t n = 0;
    auto add = [&](const char* fmt, auto... args) {
        if (n < sizeof buf) {
            int w = snprintf(buf + n, sizeof buf - n, fmt, args...);
            if (w > 0) n += (size_t)w;
            if (n > sizeof buf) n = sizeof buf;
        }
    };
    // module base: start of the code region containing this function;
    // feed the "+0x..." addresses to addr2line together with the elf
    u64 base = 0;
    {
        MemoryInfo mi;
        u32 pi;
        if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, (u64)&__libnx_exception_handler))) base = mi.addr;
    }
    auto off = [&](u64 a) { return a >= base ? a - base : 0; };
    add("CRASH build %s %s\n", __DATE__, __TIME__);
    add("type 0x%x  esr 0x%x  far 0x%lx\n", ctx->error_desc, ctx->esr, (unsigned long)ctx->far.x);
    add("base 0x%lx\n", (unsigned long)base);
    add("pc 0x%lx  +0x%lx\n", (unsigned long)ctx->pc.x, (unsigned long)off(ctx->pc.x));
    add("lr 0x%lx  +0x%lx\n", (unsigned long)ctx->lr.x, (unsigned long)off(ctx->lr.x));
    add("sp 0x%lx  fp 0x%lx\n", (unsigned long)ctx->sp.x, (unsigned long)ctx->fp.x);
    for (int i = 0; i < 29; i++) add("x%d 0x%lx%s", i, (unsigned long)ctx->cpu_gprs[i].x, i % 4 == 3 ? "\n" : "  ");
    add("\nbacktrace:\n");
    // frame pointer chain: [fp] = previous fp, [fp+8] = return address
    u64 fp = ctx->fp.x;
    for (int i = 0; i < 32 && fp && !(fp & 0xF) && readable(fp, 16); i++) {
        u64 next = ((u64*)fp)[0], ret = ((u64*)fp)[1];
        add("  0x%lx  +0x%lx\n", (unsigned long)ret, (unsigned long)off(ret));
        if (next <= fp) break;
        fp = next;
    }
    writeCrashFile(buf, n);
    svcExitProcess();
}
#endif

static void logException(const char* where) {
    try {
        std::exception_ptr e = std::current_exception();
        if (e) std::rethrow_exception(e);
        dlog("%s: no active exception", where);
    } catch (const std::exception& ex) {
        dlog("%s: %s (%s)", where, ex.what(), typeid(ex).name());
    } catch (...) {
        dlog("%s: exception of unknown type", where);
    }
}

// Below the sidebar items, in grey, the shortcuts that do not fit in the bottom bar.
static void addSidebarHints(brls::View* root) {
    try {
        auto* sidebar = dynamic_cast<brls::Sidebar*>(root->getView("brls/tab_frame/sidebar"));
        brls::SidebarItem* first = sidebar ? sidebar->getItem(0) : nullptr;
        auto* box = first && first->hasParent() ? dynamic_cast<brls::Box*>(first->getParent()) : nullptr;
        if (!box) return;
        auto* hints = new brls::Label();
        hints->setText(tr("main/sidebar_hints"));
        hints->setFontSize(15);
        // light grey: readable on the dark theme but distinct from the items
        NVGcolor c = brls::Application::getTheme()["brls/text"];
        c.a = 0.7f;
        hints->setTextColor(c);
        hints->setMargins(30, 0, 0, 20);
        box->addView(hints);
    } catch (const std::exception& e) {
        dlog("sidebar shortcuts not added: %s", e.what());
    }
}

int main(int argc, char* argv[]) {
    data_migrate();
    dlog_open(GHB_DATA_DIR "/log.txt");
    dlog("start, build " __DATE__ " " __TIME__);
    if (argc > 0 && argv[0]) store::selfPath = argv[0];
    std::set_terminate([]() {
        logException("std::terminate");
        stopJobs();
#ifdef __SWITCH__
        svcExitProcess();  // abort() would end up in Atmosphère's fatal screen
#else
        std::abort();
#endif
    });
    brls::Platform::APP_LOCALE_DEFAULT = brls::LOCALE_AUTO;
    if (!brls::Application::init()) {
        brls::Logger::error("Unable to initialize borealis");
        return EXIT_FAILURE;
    }
    brls::Application::createWindow("GHBrews");
    brls::Application::setGlobalQuit(true);

    dlog("borealis ok");
    http_init();
    dlog("curl ok");
    store::init();
    dlog("store ok, %d tracked", g_inst_count);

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
        logException("exception in main loop");
    }

    dlog("exit: stopping jobs");
    stopJobs();
    http_exit();
    dlog("exit ok");
    return EXIT_SUCCESS;
}

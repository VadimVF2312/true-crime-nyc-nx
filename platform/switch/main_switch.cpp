// Nintendo Switch entry point: libnx applet loop around the recompiled game. Replaces platform/linux/main_sdl.cpp.
//
// SD card layout (sdmc:/switch/TrueCrimeNYC/):
//   TrueCrimeNYC*.nro       this program
//   assets/ or assets-pal-eu/  the game's files from your own disc (default.xbe and data/), or a .iso
//   settings-*.toml         written on first start, with a comment on every setting
//   logs/, hdd-*/           log files and the emulated hard disk (saves)
#include <switch.h>

#include <cstdio>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <typeinfo>
#include <filesystem>
#include <string>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "image_symbols.h"
#include "kernel/kernel.h"

namespace app {
bool OpenDisplay();
void CloseDisplay();
void ShowFatal();
void UpdateWindow();
void SetSuspended(bool suspended);
bool QuitRequested();
void SetExeFolder(const std::filesystem::path& folder);
}  // namespace app
namespace audio {
void SetSuspended(bool suspended);
}

// Heap: leave everything to newlib's malloc, the guest memory pool and the per-thread stacks draw from it.
extern "C" {
u32 __nx_applet_exit_mode = 0;

// A crash in any thread lands here (Atmosphère passes user exceptions to the process): log where it happened as an
// offset into the NRO, so `aarch64-none-elf-addr2line -f -C -e <elf> 0x<offset>` names the function, then exit
// instead of the console's fatal error screen.
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    // the NRO's first byte: the start of the code mapping that holds this handler (crt0's __start__ resolved to 0)
    uint64_t base = 0;
    {
        MemoryInfo mi{};
        u32 page_info = 0;
        if (R_SUCCEEDED(svcQueryMemory(&mi, &page_info, reinterpret_cast<uint64_t>(&__libnx_exception_handler))))
            base = mi.addr;
    }
    const char* what = "unknown";
    switch (ctx->error_desc) {
        case ThreadExceptionDesc_InstructionAbort: what = "instruction abort"; break;
        case ThreadExceptionDesc_MisalignedPC: what = "misaligned PC"; break;
        case ThreadExceptionDesc_MisalignedSP: what = "misaligned SP"; break;
        case ThreadExceptionDesc_SError: what = "SError"; break;
        case ThreadExceptionDesc_BadSVC: what = "bad SVC"; break;
        case ThreadExceptionDesc_Trap: what = "trap"; break;
        case ThreadExceptionDesc_Other: what = "data abort or other (see esr)"; break;
        default: break;
    }
    auto off = [&](uint64_t a) { return a >= base ? a - base : 0; };
    logx::EnterCrashMode();  // the logger may be what crashed: do not wait on its lock forever
    LOGE("CRASH: %s (0x%X)", what, ctx->error_desc);
    LOGE("  pc  %016llX  = NRO+0x%llX", (unsigned long long)ctx->pc.x, (unsigned long long)off(ctx->pc.x));
    LOGE("  lr  %016llX  = NRO+0x%llX", (unsigned long long)ctx->lr.x, (unsigned long long)off(ctx->lr.x));
    LOGE("  far %016llX  (guest address %08llX if inside the guest window)", (unsigned long long)ctx->far.x,
         (unsigned long long)(ctx->far.x - reinterpret_cast<uint64_t>(kernel::g_base)));
    LOGE("  sp  %016llX  esr %08X", (unsigned long long)ctx->sp.x, ctx->esr);
    {
        MemoryInfo mi{};
        u32 pi = 0;
        if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, ctx->far.x)))
            LOGE("  far is in %016llX+%llX, type %X, perm %X, attr %X", (unsigned long long)mi.addr,
                 (unsigned long long)mi.size, mi.type, mi.perm, mi.attr);
    }
    // x0..x28 (cpu_gprs has 29 entries; reading past it let GCC drop the loop's bound)
    uint64_t r[32] = {};
    for (int i = 0; i < 29; i++) r[i] = ctx->cpu_gprs[i].x;
    for (int i = 0; i < 29; i += 4)
        LOGE("  x%-2d %016llX %016llX %016llX %016llX", i, (unsigned long long)r[i], (unsigned long long)r[i + 1],
             (unsigned long long)r[i + 2], (unsigned long long)r[i + 3]);
    // the backtrace through frame pointers, as far as it stays inside our own code
    uint64_t fp = ctx->fp.x;
    for (int i = 0; i < 24 && fp && (fp & 7) == 0; i++) {
        const uint64_t* frame = reinterpret_cast<const uint64_t*>(fp);
        const uint64_t ret = frame[1];
        if (ret < base) break;
        LOGE("  #%02d NRO+0x%llX", i, (unsigned long long)off(ret));
        fp = frame[0];
    }
    logx::Flush();
    svcExitProcess();
}
}

namespace {

std::filesystem::path FolderOf(int argc, char** argv) {
    if (argc > 0 && argv[0] && *argv[0]) {
        std::filesystem::path self(argv[0]);
        if (self.has_parent_path()) return self.parent_path();
    }
    return "sdmc:/switch/TrueCrimeNYC";
}

// waits for + on an error screen, so the message stays readable in the log path shown before
void WaitForExit() {
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & (HidNpadButton_Plus | HidNpadButton_B)) break;
        svcSleepThread(16'000'000);
    }
}

void OnFocus(AppletFocusState state) {
    const bool background = state != AppletFocusState_InFocus;
    app::SetSuspended(background);
    audio::SetSuspended(background);
    LOGR("switch: %s", background ? "HOME menu / sleep, game paused" : "back in focus");
}

}  // namespace

// std::terminate (an exception nobody caught, e.g. std::thread failing to start) and abort() end the process
// without passing through the exception handler: say so in the log first.
[[noreturn]] void OnTerminate() {
    logx::EnterCrashMode();
    const char* what = "no active exception";
    try {
        if (auto e = std::current_exception()) std::rethrow_exception(e);
    } catch (const std::exception& e) {
        LOGE("CRASH: uncaught %s: %s", typeid(e).name(), e.what());
        what = nullptr;
    } catch (...) {
        what = "uncaught non-std exception";
    }
    if (what) LOGE("CRASH: std::terminate (%s)", what);
    logx::Flush();
    svcExitProcess();
}

void OnAbortSignal(int) {
    logx::EnterCrashMode();
    LOGE("CRASH: abort()");
    logx::Flush();
    svcExitProcess();
}

int main(int argc, char** argv) {
    std::set_terminate(OnTerminate);
    std::signal(SIGABRT, OnAbortSignal);
    // started with `nxlink -s`: the log (stderr) also streams to the PC
    if (R_SUCCEEDED(socketInitializeDefault()) && nxlinkStdio() < 0) socketExit();

    const auto folder = FolderOf(argc, argv);
    app::SetExeFolder(folder);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);

    // keep the console awake while the game runs; it would otherwise dim and sleep mid-cutscene
    appletSetMediaPlaybackState(true);
    appletSetFocusHandlingMode(AppletFocusHandlingMode_SuspendHomeSleepNotify);

    logx::Init(app::DataDir() / "logs", app::kGame.log);
    app::SelectGameSettings(app::BuildRegion());
    app::Load();  // writes the commented settings file on first start
    if (app::kGame.init) app::kGame.init();
    app::LogSystem();
    app::LogSettings();

    if (!app::OpenDisplay()) {
        logx::Flush();
        return 1;
    }
    input::Init();

    app::GameFiles game;
    std::string error;
    if (!app::FindGame(game, &error)) {
        LOGE("switch: %s", error.c_str());
        LOGE("switch: put the game's files (default.xbe and data/) from your own disc in %s/assets or %s/assets-pal-eu",
             folder.string().c_str(), folder.string().c_str());
        logx::Flush();
        app::ShowFatal();
        WaitForExit();
        app::CloseDisplay();
        return 1;
    }

    if (app::kGame.window) app::kGame.window(app::Window());
    const auto hdd = app::HddName();
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir, app::DataDir() / hdd)) {
        logx::Flush();
        app::ShowFatal();
        WaitForExit();
        app::CloseDisplay();
        return 1;
    }
    LOGR("switch: booted, %s", game.dir.string().c_str());

    AppletFocusState focus = appletGetFocusState();
    while (appletMainLoop() && !app::QuitRequested()) {
        const AppletFocusState now = appletGetFocusState();
        if (now != focus) {
            focus = now;
            OnFocus(now);
        }
        app::UpdateWindow();
        svcSleepThread(2'000'000);  // the guest's swap paces the game; this loop only presents finished frames
    }

    app::Save();
    app::FlushSettings();
    app::CloseDisplay();
    kernel::Shutdown(0);
}

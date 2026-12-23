// Nintendo Switch host: the app layer on libnx. Mirrors platform/linux/app_sdl.cpp with the SDL window replaced by
// the default display window: the OpenGL renderer draws it through EGL (backend_gl.cpp), the software renderer
// through a libnx framebuffer. The output is 1280x720 or 1920x1080 (settings width and height); the compositor
// scales it to the screen (720p handheld, the TV docked).
#include <switch.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/game_source.h"
#include "core/log.h"

namespace app {

namespace {

uint32_t kFbWidth = 1280, kFbHeight = 720;  // set from the settings by OpenDisplay

std::recursive_mutex g_settings_lock;
Framebuffer g_fb{};
bool g_fb_ready = false;
std::atomic<bool> g_quit_requested{false};
std::filesystem::path g_exe_folder;

// the newest finished frame from the renderer, shown by UpdateWindow on the main thread
std::mutex g_frame_lock;
std::vector<uint8_t> g_frame;
int g_frame_w = 0, g_frame_h = 0;
bool g_frame_new = false;

// a bilinear-free, fixed-point nearest scale with the frame's aspect kept inside 16:9
void Blit(const uint8_t* src, int sw, int sh) {
    u32 stride = 0;
    auto* dst = static_cast<uint32_t*>(framebufferBegin(&g_fb, &stride));
    const uint32_t pitch = stride / 4;
    const Settings s = Snapshot();
    // a 4:3 console buffer is drawn wide when the aspect setting asks for it (RenderStretch); otherwise pillarbox
    uint32_t out_w = kFbWidth, out_h = kFbHeight;
    if (s.aspect && s.aspect < 1700) out_w = std::min<uint32_t>(kFbWidth, uint32_t(kFbHeight * s.aspect / 1000));
    const uint32_t x0 = (kFbWidth - out_w) / 2;
    for (uint32_t y = 0; y < kFbHeight; y++) {
        uint32_t* row = dst + size_t(y) * pitch;
        if (x0) {
            std::memset(row, 0, x0 * 4);
            std::memset(row + x0 + out_w, 0, (kFbWidth - x0 - out_w) * 4);
        }
        const uint32_t sy = uint32_t(uint64_t(y) * uint32_t(sh) / out_h);
        const uint32_t* srow = reinterpret_cast<const uint32_t*>(src) + size_t(sy) * uint32_t(sw);
        const uint32_t step = (uint32_t(sw) << 16) / out_w;
        uint32_t sx = step / 2;
        for (uint32_t x = 0; x < out_w; x++, sx += step) row[x0 + x] = srow[sx >> 16];
    }
    framebufferEnd(&g_fb);
}

}  // namespace

std::atomic<bool> g_suspended{false};

void SetSuspended(bool suspended) { g_suspended.store(suspended, std::memory_order_relaxed); }
bool Suspended() { return g_suspended.load(std::memory_order_relaxed); }

bool QuitRequested() { return g_quit_requested.load(std::memory_order_relaxed); }

void SetExeFolder(const std::filesystem::path& folder) { g_exe_folder = folder; }

namespace {

// the libnx framebuffer for the software renderer and the error screen; the OpenGL renderer draws the window through
// an EGL surface instead, and the two cannot share it
bool CreateFramebuffer() {
    if (g_fb_ready) return true;
    NWindow* win = nwindowGetDefault();
    if (R_FAILED(framebufferCreate(&g_fb, win, kFbWidth, kFbHeight, PIXEL_FORMAT_RGBA_8888, 2))) {
        LOGE("switch: framebufferCreate %ux%u failed", kFbWidth, kFbHeight);
        return false;
    }
    framebufferMakeLinear(&g_fb);
    g_fb_ready = true;
    // a black first frame, so the applet's last picture does not linger while the game boots
    u32 stride = 0;
    void* p = framebufferBegin(&g_fb, &stride);
    std::memset(p, 0, size_t(stride) * kFbHeight);
    framebufferEnd(&g_fb);
    return true;
}

std::atomic<bool> g_software_display{false};  // the software renderer presents: UpdateWindow makes the framebuffer

}  // namespace

bool OpenDisplay() {
    bool gl = false;
    {
        const Settings s = Snapshot();
        const bool full_hd = s.width >= 1920 && s.height >= 1080;
        kFbWidth = full_hd ? 1920 : 1280;
        kFbHeight = full_hd ? 1080 : 720;
#if TCNYC_SWITCH_GL
        gl = s.renderer == 0;
#endif
    }
    LOGR("switch: output %ux%u, %s", kFbWidth, kFbHeight, gl ? "OpenGL renderer" : "software renderer");
    if (gl) return true;  // backend_gl.cpp opens the window when the title creates its device
    g_software_display = true;
    return CreateFramebuffer();
}

void UseSoftwareDisplay() { g_software_display = true; }

void CloseDisplay() {
    if (g_fb_ready) framebufferClose(&g_fb);
    g_fb_ready = false;
}

// shows a line of text on a blank screen (errors before the game runs); the console's own font is not available
// without pl services here, so the message goes to the log and the screen just turns red
void ShowFatal() {
    if (!g_fb_ready && !CreateFramebuffer()) return;
    u32 stride = 0;
    auto* p = static_cast<uint32_t*>(framebufferBegin(&g_fb, &stride));
    for (uint32_t y = 0; y < kFbHeight; y++)
        std::fill_n(p + size_t(y) * (stride / 4), kFbWidth, 0xFF000060u);
    framebufferEnd(&g_fb);
}

void SubmitFrame(const uint8_t* rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return;
    std::lock_guard<std::mutex> lock(g_frame_lock);
    const size_t bytes = size_t(width) * size_t(height) * 4;
    g_frame.assign(rgba, rgba + bytes);
    g_frame_w = width;
    g_frame_h = height;
    g_frame_new = true;
}

// main thread: present the newest finished frame
void UpdateWindow() {
    std::vector<uint8_t> frame;
    int fw = 0, fh = 0;
    {
        std::lock_guard<std::mutex> lock(g_frame_lock);
        if (!g_frame_new) return;
        frame.swap(g_frame);
        fw = g_frame_w;
        fh = g_frame_h;
        g_frame_new = false;
    }
    if (!g_fb_ready && g_software_display) CreateFramebuffer();
    if (g_fb_ready) Blit(frame.data(), fw, fh);
}

Settings& Get() {
    static Settings s;
    return s;
}

Settings Snapshot() {
    std::lock_guard<std::recursive_mutex> guard(g_settings_lock);
    Settings& g = Get();
    Settings s = g;  // the city/LOD fields are written under the lock by the menus; this host has no F10 menu
    return s;
}

SettingsLock::SettingsLock() { g_settings_lock.lock(); }
SettingsLock::~SettingsLock() { g_settings_lock.unlock(); }

uint32_t FrameCap() {
    std::lock_guard<std::recursive_mutex> guard(g_settings_lock);
    return Get().fps_cap;
}

void SetFrameCap(uint32_t cap) {
    std::lock_guard<std::recursive_mutex> guard(g_settings_lock);
    Get().fps_cap = cap;
}

uint32_t MsaaSamples() {
    std::lock_guard<std::recursive_mutex> guard(g_settings_lock);
    return Get().msaa;
}

void SetMsaaSamples(uint32_t samples) {
    std::lock_guard<std::recursive_mutex> guard(g_settings_lock);
    Get().msaa = samples;
}

std::filesystem::path ExeFolder() {
    if (!g_exe_folder.empty()) return g_exe_folder;
    return "sdmc:/switch/TrueCrimeNYC";
}

std::filesystem::path ExeDir() { return InstallRootFor(ExeFolder()); }

int Instance() { return 0; }

void* Window() { return g_fb_ready ? static_cast<void*>(&g_fb) : static_cast<void*>(nwindowGetDefault()); }

bool RequestQuit() {
    g_quit_requested.store(true, std::memory_order_relaxed);
    return true;
}

Mode Desktop() { return {kFbWidth, kFbHeight}; }
Mode Output() { return Desktop(); }
std::vector<Mode> DisplayModes() { return {{1280, 720}, {1920, 1080}}; }
Mode WindowPixels() { return Desktop(); }

float RenderScale(uint32_t guest_height) {
    const Settings s = Snapshot();
    const float h = float(kFbHeight) * (float(s.render_percent) / 100.0f);
    return guest_height ? std::max(h / float(guest_height), 0.1f) : 1.0f;
}

float AspectRatio() {
    const Settings s = Snapshot();
    if (s.aspect) return float(s.aspect) / 1000.0f;
    return 16.0f / 9.0f;
}

float RenderStretch(uint32_t guest_width, uint32_t guest_height) {
    if (!guest_width || !guest_height) return 1.0f;
    return AspectRatio() * float(guest_height) / float(guest_width);
}

bool Widescreen() { return AspectRatio() >= 1.5f; }

bool OpenSplash() { return false; }
void SplashFirstFrame() {}
void CloseSplash() {}
void OpenGameWindow(bool) {}
void ApplyDisplay() {}

// the display is fixed on the Switch: every request is "applied" as is
uint64_t RequestDisplayApply(DisplayMode, uint32_t, uint32_t) {
    static std::atomic<uint64_t> next{0};
    return ++next;
}
bool DisplayApplyResult(uint64_t request, bool& ok) {
    if (!request) return false;
    ok = true;
    return true;
}

void CaptureMouse(bool) {}
bool StartHandover() { return false; }
bool HandingOver() { return false; }
void FinishHandover() {}
void InstallCrashHandler() {}
void InvalidateOutputCache() {}

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void Pace(uint32_t max_fps, uint32_t cap_override) {
    if (g_suspended.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return;
    }
    uint32_t cap = FrameCap();
    if (cap == kFpsCapRefresh) cap = 60;
    if (max_fps && (!cap || cap > max_fps)) cap = max_fps;
    if (cap_override) cap = cap_override;
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    const auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    next += std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / cap));
    if (next > now) std::this_thread::sleep_until(next);
    else next = now;
}

}  // namespace app

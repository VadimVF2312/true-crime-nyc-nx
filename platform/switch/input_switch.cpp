// Nintendo Switch input: replaces sdk/runtime/core/input.cpp (SDL3) with libnx's pad API. Joy-Cons (attached or
// held as a pair), the Pro Controller and handheld mode drive the console pad on ports 0-3; there is no keyboard or
// mouse, so the keyboard/mouse half of the input API answers as a host without them.
//
// Layout (positional, like an Xbox pad held the same way): the bottom face button is A, so on a Switch pad
//   Xbox A = B, Xbox B = A, Xbox X = Y, Xbox Y = X; Black = R, White = L; triggers = ZL / ZR; Start = +, Back = -.
// settings.toml switch_button_layout = 1 swaps to the labels instead (Xbox A = A, B = B, X = X, Y = Y).
#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"

namespace input {

uint32_t g_reload_key = 'R', g_heavy_attack_key = 0, g_use_key = 'E', g_climb_key = 'G';
uint32_t g_mouse_sensitivity_percent = 100;
uint32_t g_mouse_vertical_sensitivity_percent = 100;
uint32_t g_controller_aim_response = 0;
uint32_t g_controller_aim_sensitivity_percent = 100;
bool g_direct_mouse_aim = false;
uint32_t g_prompt_override = 0;
uint32_t g_switch_button_layout = 0;  // 0 positional, 1 by label

namespace {

std::mutex g_lock;
PadState g_pads[4];
bool g_ready = false;
std::atomic<bool> g_ui_active{false};
std::atomic<bool> g_lock_held{false};
std::atomic<bool> g_hud_hidden{false};
HidVibrationDeviceHandle g_vibration[4][2];
bool g_vibration_ok[4] = {};

// default pad bindings in the PadBinding vocabulary: sources are libnx HidNpadButton bit numbers
int Bit(uint64_t mask) { return __builtin_ctzll(mask); }

void Bindings(PadBinding (&out)[kPadBindingCount]) {
    const bool labels = g_switch_button_layout == 1;
    const PadBinding table[kPadBindingCount] = {
        {PadInput::Up, Bit(HidNpadButton_Up)},
        {PadInput::Down, Bit(HidNpadButton_Down)},
        {PadInput::Left, Bit(HidNpadButton_Left)},
        {PadInput::Right, Bit(HidNpadButton_Right)},
        {PadInput::Start, Bit(HidNpadButton_Plus)},
        {PadInput::Back, Bit(HidNpadButton_Minus)},
        {PadInput::LS, Bit(HidNpadButton_StickL)},
        {PadInput::RS, Bit(HidNpadButton_StickR)},
        {PadInput::A, Bit(labels ? HidNpadButton_A : HidNpadButton_B)},
        {PadInput::B, Bit(labels ? HidNpadButton_B : HidNpadButton_A)},
        {PadInput::X, Bit(labels ? HidNpadButton_X : HidNpadButton_Y)},
        {PadInput::Y, Bit(labels ? HidNpadButton_Y : HidNpadButton_X)},
        {PadInput::Black, Bit(HidNpadButton_R)},
        {PadInput::White, Bit(HidNpadButton_L)},
        {PadInput::LT, Bit(HidNpadButton_ZL)},
        {PadInput::RT, Bit(HidNpadButton_ZR)},
    };
    std::copy(std::begin(table), std::end(table), out);
}

void Press(Pad& p, PadInput target) {
    const int t = int(target);
    if (t < 8) p.buttons |= uint16_t(1u << t);
    else if (t < 16) p.analog[t - 8] = 255;
}

void InitLocked() {
    if (g_ready) return;
    padConfigureInput(4, HidNpadStyleSet_NpadStandard);
    // port 0 also takes the handheld (attached Joy-Con) controller
    padInitialize(&g_pads[0], HidNpadIdType_No1, HidNpadIdType_Handheld);
    padInitialize(&g_pads[1], HidNpadIdType_No2);
    padInitialize(&g_pads[2], HidNpadIdType_No3);
    padInitialize(&g_pads[3], HidNpadIdType_No4);
    const HidNpadIdType ids[4] = {HidNpadIdType_No1, HidNpadIdType_No2, HidNpadIdType_No3, HidNpadIdType_No4};
    for (int i = 0; i < 4; i++)
        g_vibration_ok[i] = R_SUCCEEDED(hidInitializeVibrationDevices(g_vibration[i], 2, ids[i],
                                                                     HidNpadStyleTag_NpadFullKey));
    g_ready = true;
    LOGI("input: libnx pads, %s layout", g_switch_button_layout == 1 ? "label" : "positional");
}

}  // namespace

void Init() {
    std::lock_guard lock(g_lock);
    InitLocked();
}

// used by the settings screen before the game starts: the buttons pressed since the last call on any pad
uint64_t MenuButtonsDown() {
    std::lock_guard lock(g_lock);
    InitLocked();
    uint64_t down = 0;
    for (PadState& pad : g_pads) {
        padUpdate(&pad);
        down |= padGetButtonsDown(&pad);
    }
    return down;
}

Pad Poll(int port) {
    Pad p;
    {
        std::lock_guard lock(g_lock);
        InitLocked();
        if (port >= 0 && port < 4) {
            PadState& pad = g_pads[port];
            padUpdate(&pad);
            if (padIsConnected(&pad)) {
                p.connected = true;
                const uint64_t held = padGetButtons(&pad);
                PadBinding bindings[kPadBindingCount];
                Bindings(bindings);
                for (const auto& b : bindings)
                    if (held & (1ull << b.source)) Press(p, b.target);
                const HidAnalogStickState l = padGetStickPos(&pad, 0), r = padGetStickPos(&pad, 1);
                // libnx: +-32767 with y up, the console's convention too
                p.lx = int16_t(std::clamp(l.x, -32768, 32767));
                p.ly = int16_t(std::clamp(l.y, -32768, 32767));
                p.rx = int16_t(std::clamp(r.x, -32768, 32767));
                p.ry = int16_t(std::clamp(r.y, -32768, 32767));
            }
        }
    }
    if (port == 0) {
        g_lock_held.store(p.analog[6] > 32, std::memory_order_relaxed);
        p.connected = true;  // the title wants a controller in port 0 before it shows the menus
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

bool Connected(int port) {
    if (port == 0) return true;
    std::lock_guard lock(g_lock);
    InitLocked();
    if (port < 0 || port > 3) return false;
    padUpdate(&g_pads[port]);
    return padIsConnected(&g_pads[port]);
}

uint16_t HeldOnAnyController() {
    std::lock_guard lock(g_lock);
    InitLocked();
    const bool labels = g_switch_button_layout == 1;
    uint16_t held = 0;
    for (PadState& pad : g_pads) {
        padUpdate(&pad);
        const uint64_t b = padGetButtons(&pad);
        if (b & (labels ? HidNpadButton_A : HidNpadButton_B)) held |= 0x1000;
        if (b & (labels ? HidNpadButton_B : HidNpadButton_A)) held |= 0x2000;
        if (b & (labels ? HidNpadButton_X : HidNpadButton_Y)) held |= 0x4000;
        if (b & (labels ? HidNpadButton_Y : HidNpadButton_X)) held |= 0x8000;
    }
    return held;
}

void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    if (port < 0 || port > 3 || !g_vibration_ok[port]) return;
    HidVibrationValue v[2];
    for (int i = 0; i < 2; i++) {
        const float amp = float(i == 0 ? left : right) / 65535.0f;
        v[i].amp_low = amp;
        v[i].freq_low = 160.0f;
        v[i].amp_high = amp * 0.5f;
        v[i].freq_high = 320.0f;
    }
    hidSendVibrationValues(g_vibration[port], v, 2);
}

// prompts: the console's own glyphs (coloured A/B/X/Y) match the positional layout best
PromptStyle ControllerPromptStyle() {
    switch (g_prompt_override) {
        case 2: return PromptStyle::Xbox;
        case 3: return PromptStyle::PlayStation;
        case 4: return PromptStyle::SteamDeck;
        default: return PromptStyle::Original;
    }
}

bool LockOnHeld() { return g_lock_held.load(std::memory_order_relaxed); }
void SetLockOnStick(int16_t, int16_t) {}
bool KeyboardMouseActive() { return false; }

void SetUiActive(bool active) { g_ui_active.store(active, std::memory_order_relaxed); }
bool UiActive() { return g_ui_active.load(std::memory_order_relaxed); }

// no mouse on this host
bool ConsumeMouseAim(float&, float&) { return false; }
void UseDirectMouseAim() {}
bool DirectAimRecent() { return false; }
bool MouseLookStickActive() { return false; }
bool MouseMovedRecently() { return false; }
void RegisterMouse(void*) {}
void ReadMouse(void*) {}
void ReadMouseMotion(float, float) {}
void ReadMouseWheel(float) {}
void SetHints() {}
void GamepadAdded(int32_t) {}
void GamepadRemoved(int32_t) {}

// bindings: fixed on this host (the layout setting picks between the two tables)
void KeyBindings(KeyBinding (&out)[kKeyBindingCount]) { std::memset(out, 0, sizeof(out)); }
void DefaultKeys(KeyBinding (&out)[kKeyBindingCount]) { std::memset(out, 0, sizeof(out)); }
void PadBindings(PadBinding (&out)[kPadBindingCount]) { Bindings(out); }
void DefaultPadBindings(PadBinding (&out)[kPadBindingCount]) { Bindings(out); }
void SetBindings(const KeyBinding (&)[kKeyBindingCount], const PadBinding (&)[kPadBindingCount]) {}
uint32_t BindingGeneration() { return 1 + g_switch_button_layout; }
void KeyDisplayName(uint32_t, char (&out)[32]) { out[0] = 0; }
void PadSourceDisplayName(int, char (&out)[32]) { out[0] = 0; }
int HeldPadSource() { return -1; }
bool PadRemapped() { return g_switch_button_layout != 0; }
void PromptLabel(PadInput, bool, char (&out)[8]) { out[0] = '-', out[1] = 0; }
bool CanBindKey(uint32_t) { return false; }
uint32_t HudToggleKey() { return 0; }
void SetHudToggleKey(uint32_t) {}
bool HudHidden() { return g_hud_hidden.load(std::memory_order_relaxed); }
void ToggleHudHidden() { g_hud_hidden.store(!HudHidden(), std::memory_order_relaxed); }
void LoadBindings(const void*) {}
void SaveBindings(void*) {}

}  // namespace input

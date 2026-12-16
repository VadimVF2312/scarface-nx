// The Switch's pads through libnx: one polled PadState, read under a lock because guest threads call input::Poll
// from several host threads. Buttons are mapped by position, not by their printed label: the Switch's bottom face
// button is the Xbox A, the right one is B, the left one X and the top one Y.
#include <switch.h>

#include <array>
#include <mutex>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"

namespace input {

namespace {

std::mutex g_lock;
PadState g_pad;
bool g_initialized = false;
std::array<Pad, 4> g_snapshot{};

Pad ReadPad() {
    Pad p;
    p.connected = padIsConnected(&g_pad);
    if (!p.connected) return p;
    const u64 b = padGetButtons(&g_pad);
    if (b & HidNpadButton_Up) p.buttons |= 1 << 0;
    if (b & HidNpadButton_Down) p.buttons |= 1 << 1;
    if (b & HidNpadButton_Left) p.buttons |= 1 << 2;
    if (b & HidNpadButton_Right) p.buttons |= 1 << 3;
    if (b & HidNpadButton_Plus) p.buttons |= 1 << 4;
    if (b & HidNpadButton_Minus) p.buttons |= 1 << 5;
    if (b & HidNpadButton_StickL) p.buttons |= 1 << 6;
    if (b & HidNpadButton_StickR) p.buttons |= 1 << 7;
    // Xbox face order: A bottom, B right, X left, Y top
    if (b & HidNpadButton_B) p.analog[0] = 0xFF;
    if (b & HidNpadButton_A) p.analog[1] = 0xFF;
    if (b & HidNpadButton_Y) p.analog[2] = 0xFF;
    if (b & HidNpadButton_X) p.analog[3] = 0xFF;
    if (b & HidNpadButton_R) p.analog[4] = 0xFF;   // black
    if (b & HidNpadButton_L) p.analog[5] = 0xFF;   // white
    if (b & HidNpadButton_ZL) p.analog[6] = 0xFF;
    if (b & HidNpadButton_ZR) p.analog[7] = 0xFF;
    HidAnalogStickState l = padGetStickPos(&g_pad, 0);
    HidAnalogStickState r = padGetStickPos(&g_pad, 1);
    p.lx = int16_t(l.x);
    p.ly = int16_t(l.y);
    p.rx = int16_t(r.x);
    p.ry = int16_t(r.y);
    return p;
}

}  // namespace

void Init() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_initialized) return;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
    g_initialized = true;
    LOGI("input: libnx pad ready");
}

Pad Poll(int port) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_initialized) {
        padConfigureInput(1, HidNpadStyleSet_NpadStandard);
        padInitializeDefault(&g_pad);
        g_initialized = true;
    }
    padUpdate(&g_pad);
    g_snapshot[0] = ReadPad();
    Pad p = (port >= 0 && port < 4) ? g_snapshot[size_t(port)] : Pad{};
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

uint16_t HeldOnAnyController() {
    std::lock_guard<std::mutex> lock(g_lock);
    const Pad& p = g_snapshot[0];
    uint16_t held = 0;
    if (p.analog[0] > 128) held |= 0x1000;
    if (p.analog[1] > 128) held |= 0x2000;
    if (p.analog[2] > 128) held |= 0x4000;
    if (p.analog[3] > 128) held |= 0x8000;
    return held;
}

void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    // libnx vibration is left to a later step: the first build only needs the pad's buttons and sticks.
}

}  // namespace input

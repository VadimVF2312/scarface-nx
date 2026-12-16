#include "app/app.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>

#include "android_app.h"
#include "core/log.h"
#include "settings_default.h"

namespace app {

namespace {
std::filesystem::path g_exe_dir = "sdmc:/switch/scarfacenx";
float g_render_scale = 1.0f;

std::string Trim(std::string text) {
    const auto not_space = [](unsigned char c) { return !std::isspace(c); };
    text.erase(text.begin(), std::find_if(text.begin(), text.end(), not_space));
    text.erase(std::find_if(text.rbegin(), text.rend(), not_space).base(), text.end());
    return text;
}

std::string StripComment(std::string line) {
    bool single = false, double_quote = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '\'' && !double_quote) single = !single;
        else if (c == '"' && !single) double_quote = !double_quote;
        else if (c == '#' && !single && !double_quote) {
            line.resize(i);
            break;
        }
    }
    return line;
}

std::string StripQuotes(std::string value) {
    if (value.size() >= 2) {
        const char first = value.front(), last = value.back();
        if ((first == '"' && last == '"') || (first == '\'' && last == '\'')) return value.substr(1, value.size() - 2);
    }
    return value;
}

bool ParseBool(const std::string& value, bool& out) {
    std::string lower;
    lower.reserve(value.size());
    for (char c : value) lower.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") {
        out = true;
        return true;
    }
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off") {
        out = false;
        return true;
    }
    return false;
}

bool ParseU32(const std::string& value, uint32_t& out) {
    if (value.empty() || value.front() == '-') return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long parsed = std::strtoul(value.c_str(), &end, 10);
    if (errno || !end || *end || parsed > 0xFFFFFFFFul) return false;
    out = uint32_t(parsed);
    return true;
}

bool ParseFloat(const std::string& value, float& out) {
    if (value.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const double parsed = std::strtod(value.c_str(), &end);
    if (errno || !end || *end || !std::isfinite(parsed)) return false;
    out = float(parsed);
    return true;
}

// One flat TOML key per line. Sections are ignored so a copied PC settings file still loads.
bool Apply(Settings& s, const std::string& key, const std::string& raw, int line) {
    const std::string value = StripQuotes(raw);
    bool ok = false;
    if (key == "output_width" || key == "width") {
        uint32_t v = 0;
        ok = ParseU32(value, v) && v >= 320 && v <= 1920 && (v % 2) == 0;
        if (ok) s.width = v;
    } else if (key == "output_height" || key == "height") {
        uint32_t v = 0;
        ok = ParseU32(value, v) && v >= 240 && v <= 1080 && (v % 2) == 0;
        if (ok) s.height = v;
    } else if (key == "render_scale") {
        float v = 0.0f;
        ok = ParseFloat(value, v) && v >= 0.5f && v <= 2.0f;
        if (ok) g_render_scale = v;
    } else if (key == "aniso" || key == "anisotropic_filtering") {
        uint32_t v = 0;
        ok = ParseU32(value, v) && v <= 16;
        if (ok) s.aniso = v;
    } else if (key == "experimental_60fps") {
        ok = ParseBool(value, s.experimental_60fps);
    } else if (key == "skip_intro") {
        ok = ParseBool(value, s.skip_intro);
    } else if (key == "all_cheats_unlocked") {
        ok = ParseBool(value, s.all_cheats_unlocked);
    } else {
        LOGW("settings: line %d: unknown key '%s'", line, key.c_str());
        return true;
    }
    if (!ok) LOGW("settings: line %d: invalid value for %s: %s", line, key.c_str(), raw.c_str());
    return ok;
}

}  // namespace

void SetExeDir(const std::filesystem::path& dir) { g_exe_dir = dir; }

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    s.width = 1280;
    s.height = 720;
    s.render_percent = 100;
    s.fps_cap = 60;
    s.vsync = true;
    s.aniso = 0;
    s.skip_intro = false;
    s.all_cheats_unlocked = false;
    s.experimental_60fps = false;
    g_render_scale = 1.0f;

    // A settings.toml next to default.xbe travels with the game folder and wins; otherwise the copy beside the NRO
    // is used. If neither exists, the copy beside the NRO is created from the defaults embedded in the binary.
    const std::filesystem::path game_path = ExeDir() / "game" / "settings.toml";
    const std::filesystem::path root_path = ExeDir() / "settings.toml";
    std::error_code ec;
    std::filesystem::path path;
    if (std::filesystem::exists(game_path, ec)) {
        path = game_path;
    } else if (std::filesystem::exists(root_path, ec)) {
        path = root_path;
    } else {
        path = root_path;
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (out) {
            out.write(kDefaultSettings, std::string_view(kDefaultSettings).size());
            out.close();
            LOGR("settings: created %s", path.string().c_str());
        } else {
            LOGE("settings: could not create %s; using defaults", path.string().c_str());
        }
    }

    std::ifstream in(path, std::ios::binary);
    if (in) {
        LOGR("settings: using %s", path.string().c_str());
        std::string line;
        int line_no = 0;
        while (std::getline(in, line)) {
            ++line_no;
            if (line_no == 1 && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
            line = Trim(StripComment(line));
            if (line.empty() || line.front() == '[') continue;
            const size_t equals = line.find('=');
            if (equals == std::string::npos) {
                LOGW("settings: line %d: expected key = value", line_no);
                continue;
            }
            const std::string key = Trim(line.substr(0, equals));
            const std::string value = Trim(line.substr(equals + 1));
            if (key.empty()) {
                LOGW("settings: line %d: empty key", line_no);
                continue;
            }
            Apply(s, key, value, line_no);
        }
    } else {
        LOGE("settings: could not open %s; using defaults", path.string().c_str());
    }

    AndroidSettings().render_scale = g_render_scale;
    LogSettings();
}

void Save() {}

void LogSettings() {
    const Settings& s = Get();
    LOGR("settings: output=%ux%u render_scale=%.2f aniso=%u skip_intro=%d cheats=%d 60fps=%d",
         s.width, s.height, AndroidSettings().render_scale, s.aniso, int(s.skip_intro),
         int(s.all_cheats_unlocked), int(s.experimental_60fps));
}

void LogSystem() {
    LOGR("system: Nintendo Switch, output %ux%u, render scale %.2f", Output().width, Output().height,
         AndroidSettings().render_scale);
}

void ApplyDisplay() {}

Mode Output() {
    const Settings& s = Get();
    return {s.width ? s.width : 1280u, s.height ? s.height : 720u};
}

Mode Desktop() { return Output(); }

float RenderScale(uint32_t) { return AndroidSettings().render_scale; }

bool Widescreen() { return true; }

std::filesystem::path ExeDir() { return g_exe_dir; }

int Instance() { return 0; }

void* Window() { return nullptr; }

bool OpenSplash() { return false; }
void SplashFirstFrame() {}
void CloseSplash() {}
void OpenGameWindow(bool) {}
bool StartHandover() { return false; }
bool HandingOver() { return false; }
void FinishHandover() {}

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void Pace() {}
void Overlay(double) {}
bool OverlayOpen() { return false; }
void ToggleOverlay() {}

AndroidExtras& AndroidSettings() {
    // The shared struct carries Android's launcher options; these are the values the Switch front end wants:
    // no touch overlay, plain bilinear present, 16:9. render_scale is replaced by settings.toml in Load().
    static AndroidExtras extras = [] {
        AndroidExtras e;
        e.touch_controls = false;
        e.render_scale = 1.0f;
        e.upscaler = 0;
        e.aspect_mode = 2;
        e.pin_big_cores = false;
        e.hud_mode = 0;
        e.native_aux_rt = false;
        e.half_aux_rt = false;
        e.thermal_drs = false;
        e.low_vram_tex = false;
        return e;
    }();
    return extras;
}

// The battery temperature only feeds Android's thermal throttling; the Switch path does not use it.
float CachedBatteryTempC() { return 0.0f; }

}  // namespace app

namespace cpu_affinity {
void PinGuestMainThreadFromRuntime() {}
void PinRenderThreadFromRuntime() {}
void PinBackgroundThreadFromRuntime(const char*) {}
void PollRenderThreadPin() {}
}  // namespace cpu_affinity

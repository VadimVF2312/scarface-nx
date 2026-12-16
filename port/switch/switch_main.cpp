// scarface-nx: the Switch front end. It reads the extracted Xbox image from the data root's game folder, boots
// the recompiled title through the shared runtime, and keeps the applet alive while the game's threads run.
#include <switch.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "image_symbols.h"
#include "kernel/kernel.h"
#include "switch_platform.h"
#ifdef SCARFACE_SWITCH_VULKAN
#include "vk_context.h"
#endif

namespace app {
void SetExeDir(const std::filesystem::path& dir);
}

// libnx's weak symbol (nv.o): the bookkeeping area handed to nvdrv when nvInitialize() runs. 8 MB fits about 4,000
// live GPU allocations, and Scarface creates thousands of textures.
extern "C" u32 __nx_nv_transfermem_size;

namespace {

std::filesystem::path DetectRoot(int argc, char** argv) {
    const std::filesystem::path fallback = "sdmc:/switch/scarfacenx";
    if (argc <= 0 || !argv || !argv[0] || !argv[0][0]) return fallback;
    const std::filesystem::path arg(argv[0]);
    std::error_code ec;
    if (!arg.has_parent_path()) return fallback;
    const std::filesystem::path parent = arg.parent_path();

    // Preferred/portable: the NRO lives inside the data folder (sdmc:/switch/scarfacenx/scarfacenx.nro) or the
    // game files are already next to it.
    const bool parent_has_game = std::filesystem::exists(parent / "game" / "default.xbe", ec) ||
                                 std::filesystem::exists(parent / "default.xbe", ec) ||
                                 std::filesystem::exists(parent / "game", ec);
    if (parent.filename() == "scarfacenx" || parent_has_game) return parent;

    // Legacy layout: sdmc:/switch/scarfacenx.nro with data in sdmc:/switch/scarfacenx/.
    const std::filesystem::path sibling = parent / "scarfacenx";
    if (std::filesystem::is_directory(sibling, ec) || parent.filename() == "switch") return sibling;

    // Old "NRO anywhere, fixed data dir" case.
    const bool fallback_has_game = std::filesystem::exists(fallback / "game" / "default.xbe", ec) ||
                                   std::filesystem::exists(fallback / "default.xbe", ec);
    if (fallback_has_game) return fallback;

    // Portable fallback: keep data next to the NRO.
    return parent;
}

std::filesystem::path FindFileIgnoreCase(const std::filesystem::path& dir, const char* target) {
    std::error_code ec;
    std::filesystem::path direct = dir / target;
    if (std::filesystem::exists(direct, ec)) return direct;
    auto lower = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string want = lower(target);
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (lower(entry.path().filename().string()) == want) return entry.path();
    }
    return {};
}

bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return !out.empty();
}

#ifdef SCARFACE_SWITCH_VULKAN
// settings.toml can change the buffer handed to the Switch compositor. nwindowSetDimensions has to run before Mesa
// registers any buffers with the default NWindow, so this is called between app::Load() and vk::Context::Init().
void ApplyOutputResolution() {
    app::Settings& s = app::Get();
    NWindow* window = nwindowGetDefault();
    u32 current_w = 0, current_h = 0;
    if (R_FAILED(nwindowGetDimensions(window, &current_w, &current_h))) {
        LOGW("display: nwindowGetDimensions failed; keeping %ux%u", s.width, s.height);
        return;
    }
    if (s.width == current_w && s.height == current_h) {
        LOGI("display: output buffer %ux%u (window default)", current_w, current_h);
        return;
    }
    const u32 requested_w = s.width, requested_h = s.height;
    if (appletGetOperationMode() != AppletOperationMode_Console && (requested_w > 1280 || requested_h > 720)) {
        LOGW("display: handheld panel is 1280x720; requested %ux%u will be scaled by the compositor", requested_w,
             requested_h);
    }
    const Result rc = nwindowSetDimensions(window, requested_w, requested_h);
    if (R_FAILED(rc)) {
        LOGW("display: nwindowSetDimensions(%ux%u) failed: 0x%08x; keeping %ux%u", requested_w, requested_h,
             unsigned(rc), current_w, current_h);
        s.width = current_w;
        s.height = current_h;
        return;
    }
    u32 applied_w = 0, applied_h = 0;
    if (R_SUCCEEDED(nwindowGetDimensions(window, &applied_w, &applied_h))) {
        s.width = applied_w;
        s.height = applied_h;
    }
    LOGI("display: output buffer %ux%u (requested %ux%u)", s.width, s.height, requested_w, requested_h);
}
#endif

}  // namespace

int main(int argc, char** argv) {
    const std::filesystem::path root = DetectRoot(argc, argv);
    port::SetRoot(root.string());
    std::error_code ec;
    std::filesystem::create_directories(root / "logs", ec);
    std::filesystem::create_directories(root / "hdd", ec);
    app::SetExeDir(root);
    logx::Init((root / "logs").string(), app::kGame.log);
    LOGR("scarface-nx: Switch build starting (root=%s)", root.string().c_str());
    port::Breadcrumb("main");

    port::Init(argc, argv);
    app::Load();
#ifdef SCARFACE_SWITCH_VULKAN
    ApplyOutputResolution();
#endif
    if (app::kGame.init) app::kGame.init();
    input::Init();

    std::filesystem::path game_dir = root / "game";
    std::filesystem::path xbe_path = FindFileIgnoreCase(game_dir, IMAGE_XBE);
    if (xbe_path.empty()) {
        game_dir = root;
        xbe_path = FindFileIgnoreCase(game_dir, IMAGE_XBE);
    }
    if (xbe_path.empty()) {
        const std::string text = std::string("default.xbe was not found in ") + (root / "game").string() +
                                 " (and not beside the NRO). Copy the extracted disc there.";
        port::Fatal("Scarface: The World Is Yours", text);
        port::Exit(1);
    }
    std::vector<uint8_t> xbe;
    if (!ReadFile(xbe_path, xbe)) {
        port::Fatal("Scarface: The World Is Yours", "default.xbe could not be read.");
        port::Exit(1);
    }
    LOGI("boot: game %s (%zu bytes), data %s", xbe_path.string().c_str(), xbe.size(),
         (root / "hdd").string().c_str());

#ifdef SCARFACE_SWITCH_VULKAN
    // The render thread the game starts during boot asks vk::ActiveContext() for its device, so the context (instance,
    // NVK device, vi surface and swapchain) has to exist first. There is no SDL window on the Switch: the surface is
    // the default nwindow. Mesa calls nvInitialize() while the instance is created, so the nvdrv area is sized first;
    // Mesa's own on-disk shader cache is redundant with the pipeline and shader caches kept under cache/.
    __nx_nv_transfermem_size = 32u << 20;
    setenv("MESA_SHADER_CACHE_DISABLE", "true", 1);
    port::Breadcrumb("vk init");
    static vk::Context vk_context;
    if (!vk_context.Init(nullptr, root / "cache")) {
        port::Fatal("Scarface: The World Is Yours",
                    "The Vulkan renderer could not be started. See " + logx::Path() + ".");
        port::Exit(1);
    }
    port::Breadcrumb("vk ready");
#endif

    port::Breadcrumb("guest boot");
    if (!kernel::Boot(std::move(xbe), IMAGE_XBE, game_dir.string(), (root / "hdd").string())) {
        port::Fatal("Scarface: The World Is Yours", "The game could not be booted; see " + logx::Path() + ".");
        port::Exit(1);
    }
    port::Breadcrumb("game booted");

    port::Breadcrumb("applet loop");
    u64 next_beat = armTicksToNs(armGetSystemTick()) / 1000000000ull + 10;
    while (appletMainLoop()) {
        port::KeepClocks(1020);
        u64 now = armTicksToNs(armGetSystemTick()) / 1000000000ull;
        if (now >= next_beat) {
            next_beat = now + 10;
            LOGR("heartbeat: applet loop alive, %llu s", (unsigned long long)now);
            port::HeapTrace("heartbeat");
            kernel::DumpThreads();
        }
        svcSleepThread(10'000'000);
    }
    // The guest render thread is still running when the applet closes, so the Vulkan device must not be destroyed
    // under it. _Exit reclaims the process; only the log needs flushing.
    logx::Flush();
    app::Save();
    port::Exit(0);
}

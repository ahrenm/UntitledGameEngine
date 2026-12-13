#include "Profiling/ProfilingOverlay.h"
#include "Profiling/FrameProfiler.h"
#include <Layers/PhysFSAssetLayer.h>
#include <Layers/SDLLayer.h>
#include <Layers/UGEDataLayer.h>
#include <UGEApplication.h>
#include <ServiceLocator.h>
#include <filesystem>
#include <cstdio>
#include <stdexcept>
#include <cmath>

namespace
{
std::uint64_t overlayTick = 0;
std::uint64_t overlayClock() { return overlayTick; }
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
void populate(DataStore& store)
{
    const char* names[] = {"logging", "assets", "ude-data", "sdl", "scene-manager", "physics", "render3d", "lua", "rmlui"};
    for (std::size_t index = 0; index < std::size(names); ++index)
    {
        const auto prefix = "UGE.Profiling.Layers." + std::to_string(index);
        store.Set(prefix + ".Name", DataValue{std::string(names[index])});
        store.Set(prefix + ".FactoryName", DataValue{std::string(index == 1 ? "game-assets" : names[index])});
        store.Set(prefix + ".CurrentUpdateTimeMs", DataValue{0.012f * (index + 1)});
        store.Set(prefix + ".MaxUpdateTimeMs", DataValue{0.125f * (index + 1)});
        store.Set(prefix + ".CurrentDrawTimeMs", DataValue{0.021f * (index + 1)});
        store.Set(prefix + ".MaxDrawTimeMs", DataValue{0.256f * (index + 1)});
    }
    store.Set("UGE.Profiling.Layers.CurrentFrameTimeMs", DataValue{4.125f});
    store.Set("UGE.Profiling.Layers.MaxFrameTimeMs", DataValue{19.875f});
    for (const auto& [metric, current] : std::initializer_list<std::pair<const char*, float>>{
        {"LayerUpdates", 0.54f}, {"LayerDraws", 0.945f}, {"FrameSetup", 1.5f}, {"SwapchainWait", 1.25f},
        {"ProfilingOverlay", 0.25f}, {"GPUSubmission", 0.5f}, {"Unattributed", 0.39f}})
    {
        store.Set("UGE.Profiling.Layers.Current" + std::string(metric) + "TimeMs", DataValue{current});
        store.Set("UGE.Profiling.Layers.Max" + std::string(metric) + "TimeMs", DataValue{current * 2});
    }
}
void screenshot(SDLLayer& sdl, const DataStore& store, const char* path)
{
    const Uint32 WIDTH = 1024, HEIGHT = 600;
    const auto FORMAT = SDL_GetGPUSwapchainTextureFormat(sdl.Device(), sdl.Window());
    SDL_GPUTextureCreateInfo textureInfo{};
    textureInfo.type = SDL_GPU_TEXTURETYPE_2D;
    textureInfo.format = FORMAT;
    textureInfo.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    textureInfo.width = WIDTH;
    textureInfo.height = HEIGHT;
    textureInfo.layer_count_or_depth = 1;
    textureInfo.num_levels = 1;
    auto* texture = SDL_CreateGPUTexture(sdl.Device(), &textureInfo);
    require(texture != nullptr, SDL_GetError());
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transferInfo.size = WIDTH * HEIGHT * 4;
    auto* transfer = SDL_CreateGPUTransferBuffer(sdl.Device(), &transferInfo);
    require(transfer != nullptr, SDL_GetError());
    auto overlay = ProfilingOverlay::Create(sdl.Device(), overlayClock);
    require(bool(overlay), "overlay creation failed");
    auto* cmd = SDL_AcquireGPUCommandBuffer(sdl.Device());
    require(cmd != nullptr, SDL_GetError());
    SDL_GPUColorTargetInfo target{};
    target.texture = texture;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.clear_color = {0.12f, 0.28f, 0.42f, 1};
    auto* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
    SDL_EndGPURenderPass(pass);
    auto* renderer = sdl.Get2DRenderer();
    renderer->SetFrame(cmd, texture, WIDTH, HEIGHT);
    renderer->SetReferenceSize(WIDTH, HEIGHT);
    renderer->DrawColoredQuad({0, 0, 1024, 100}, {0.8f, 0.25f, 0.1f, 1});
    auto result = (*overlay)->Draw(store, *renderer, cmd, texture, WIDTH, HEIGHT, WIDTH, HEIGHT);
    require(bool(result), result ? "" : result.error().c_str());
    require((*overlay)->RefreshCount() == 1, "first draw must upload the display texture");
    for (const auto& [time, expected] : std::initializer_list<std::pair<std::uint64_t, std::uint64_t>>{
        {0, 1}, {124'999'999, 1}, {125'000'000, 2}, {125'000'001, 2}, {250'000'000, 3}})
    {
        overlayTick = time;
        renderer->DrawColoredQuad({0, 0, 1024, 600}, {0.12f, 0.28f, 0.42f, 1});
        renderer->DrawColoredQuad({0, 0, 1024, 100}, {0.8f, 0.25f, 0.1f, 1});
        result = (*overlay)->Draw(store, *renderer, cmd, texture, WIDTH, HEIGHT, WIDTH, HEIGHT);
        require(bool(result), result ? "" : result.error().c_str());
        require((*overlay)->RefreshCount() == expected, "overlay did not reuse its texture between 8 Hz refreshes");
    }
    auto* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion source{};
    source.texture = texture;
    source.w = WIDTH;
    source.h = HEIGHT;
    source.d = 1;
    SDL_GPUTextureTransferInfo destination{};
    destination.transfer_buffer = transfer;
    destination.pixels_per_row = WIDTH;
    destination.rows_per_layer = HEIGHT;
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    SDL_EndGPUCopyPass(copy);
    auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    require(fence != nullptr && SDL_WaitForGPUFences(sdl.Device(), true, &fence, 1), SDL_GetError());
    SDL_ReleaseGPUFence(sdl.Device(), fence);
    void* pixels = SDL_MapGPUTransferBuffer(sdl.Device(), transfer, false);
    require(pixels != nullptr, SDL_GetError());
    const auto PIXEL_FORMAT = FORMAT == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
                              FORMAT == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB
        ? SDL_PIXELFORMAT_BGRA32 : SDL_PIXELFORMAT_RGBA32;
    auto* surface = SDL_CreateSurfaceFrom(WIDTH, HEIGHT, PIXEL_FORMAT, pixels, WIDTH * 4);
    require(surface && SDL_SavePNG(surface, path), SDL_GetError());
    SDL_DestroySurface(surface);
    SDL_UnmapGPUTransferBuffer(sdl.Device(), transfer);
    SDL_ReleaseGPUTransferBuffer(sdl.Device(), transfer);
    SDL_ReleaseGPUTexture(sdl.Device(), texture);
}
}

int main(int argc, char** argv)
{
    try
    {
        require(argc == 2, "usage: uge_profiling_overlay_smoke <assets.pak>");
        UGEApplication::Settings.ExecutablePath = argv[0];
        UGEApplication::Settings.MountPoints = {{std::filesystem::absolute(argv[1]).string(), "/", true}};
        UGEApplication::Settings.WindowWidth = 1024;
        UGEApplication::Settings.WindowHeight = 600;
        UGEApplication::Settings.RefWidth = 800;
        UGEApplication::Settings.RefHeight = 600;
        UGEApplication::Settings.WindowTitle = "UGE profiling overlay verification";
        auto assets = PhysFSAssetLayer::Create();
        require(bool(assets), "assets initialization failed");
        (*assets)->RegisterWithServiceLocator();
        auto data = UGEDataLayer::Create();
        require(bool(data), "data initialization failed");
        (*data)->RegisterWithServiceLocator();
        populate((*data)->Store);
        // This executable compiles the actual SDL layer with profiling enabled.
        auto layer = SDLLayer::Create();
        require(bool(layer), layer ? "" : layer.error().c_str());
        auto* sdl = dynamic_cast<SDLLayer*>(layer->get());
        sdl->RegisterWithServiceLocator();
        auto& store = (*data)->Store;
        const char* SHOW_STATS = "UGE.Profiling.bShowLayerStats";
        require(store.Get(SHOW_STATS) && store.Get(SHOW_STATS)->As<int>() == 0,
            "stats display must default to integer 0");
        require(!store.Find(SHOW_STATS)->Meta.Serialize, "display switch must be transient");
        auto* handler = dynamic_cast<IEventHandler*>(sdl);
        require(handler != nullptr, "SDL must participate in standard layer event dispatch");
        sdl->SetEventHandler([handler](SDL_Event& event) { handler->HandleEvent(event); });
        auto key = [](SDL_Keycode code, bool repeat = false, Uint32 type = SDL_EVENT_KEY_DOWN) {
            SDL_Event event{};
            event.type = type;
            event.key.key = code;
            event.key.repeat = repeat;
            return event;
        };
        auto press = key(SDLK_F11);
        require(SDL_PushEvent(&press), "could not queue F11");
        sdl->Update(); // Poll -> registered dispatcher -> IEventHandler.
        require(store.Get(SHOW_STATS)->As<int>() == 1, "F11 must enable the stats display");
        auto repeat = key(SDLK_F11, true);
        require(handler->HandleEvent(repeat) && store.Get(SHOW_STATS)->As<int>() == 1,
            "F11 repeats must be consumed without toggling");
        auto release = key(SDLK_F11, false, SDL_EVENT_KEY_UP);
        require(!handler->HandleEvent(release), "key release must continue propagation");
        auto unrelated = key(SDLK_F10);
        require(!handler->HandleEvent(unrelated), "unrelated keys must continue propagation");
        require(handler->HandleEvent(press) && store.Get(SHOW_STATS)->As<int>() == 0,
            "second F11 press must hide the stats display");
        store.Set(SHOW_STATS, DataValue{1});
        require(handler->HandleEvent(press) && store.Get(SHOW_STATS)->As<int>() == 0,
            "external DataLayer writes must update SDL's subscribed local state");
        store.Set(SHOW_STATS, DataValue{1});
        sdl->RegisterWithServiceLocator(); // Existing switch is seeded into the new binding.
        require(handler->HandleEvent(press) && store.Get(SHOW_STATS)->As<int>() == 0,
            "binding must honor an existing switch value");

        sol::state lua;
        lua.open_libraries(sol::lib::base);
        auto uge = lua.create_named_table("UGE");
        uge["Existing"] = 42;
        auto profiling = uge["Profiling"].get_or_create<sol::table>();
        profiling["Existing"] = 99;
        sdl->RegisterObject(lua);
        const auto reset = lua.safe_script("UGE.Profiling.ResetStats(); UGE.Profiling.ResetStats()",
            sol::script_pass_on_error);
        require(reset.valid(), "UGE.Profiling.ResetStats() failed in Lua");
        require(uge["Existing"].get<int>() == 42 && profiling["Existing"].get<int>() == 99,
            "profiling registration replaced an existing Lua table");
        require(store.Get("UGE.Profiling.Layers.MaxFrameTimeMs")->As<float>() == 0,
            "Lua reset did not clear the frame maximum");
        for (const auto* metric : {"FrameSetup", "SwapchainWait", "ProfilingOverlay", "GPUSubmission",
                                  "LayerUpdates", "LayerDraws", "Unattributed"})
            require(store.Get("UGE.Profiling.Layers.Max" + std::string(metric) + "TimeMs")->As<float>() == 0,
                "Lua reset did not clear a phase maximum");
        for (const auto row : store.RowsView("UGE.Profiling.Layers"))
            require(row.Get<float>("MaxUpdateTimeMs") == 0 && row.Get<float>("MaxDrawTimeMs") == 0,
                "Lua reset did not clear all layer maxima");
        require(store.Get("UGE.Profiling.Layers.CurrentFrameTimeMs")->As<float>() == 4.125f &&
                store.Get("UGE.Profiling.Layers.0.CurrentUpdateTimeMs")->As<float>() == 0.012f &&
                store.Get(SHOW_STATS)->As<int>() == 0, "Lua reset changed current timings or display state");
        populate(store);
        DataStore measured;
        FrameProfiler capture({}, &measured);
        int activeFrames = 0;
        for (int index = 0; index < 8; ++index)
        {
            SDL_PumpEvents();
            if (index == 4) SDL_SetWindowSize(sdl->Window(), 640, 360);
            store.Set(SHOW_STATS, DataValue{index % 2}); // Exercise hidden and visible frames.
            capture.BeginFrame();
            sdl->BeginFrame(&capture);
            const bool ACTIVE = sdl->IsFrameActive();
            if (ACTIVE)
            {
                ++activeFrames;
                sdl->Get2DRenderer()->DrawColoredQuad({0, 0, 800, 600}, {0.12f, 0.28f, 0.42f, 1});
            }
            sdl->EndFrame(&capture); // Overlay is composited here, after the simulated scene.
            capture.EndFrame();
            auto time = [&](const char* metric) {
                return measured.Get("UGE.Profiling.Layers.Current" + std::string(metric) + "TimeMs")->As<float>();
            };
            require(time("FrameSetup") > 0 && time("SwapchainWait") <= time("FrameSetup"),
                "SDL setup/wait instrumentation is missing or overlaps incorrectly");
            if (ACTIVE)
                require(time("GPUSubmission") > 0 && ((index % 2) ? time("ProfilingOverlay") > 0 : time("ProfilingOverlay") == 0),
                    "SDL overlay/submission instrumentation is missing or ran while hidden");
            require(std::abs(time("Frame") - time("FrameSetup") - time("ProfilingOverlay") -
                time("GPUSubmission") - time("Unattributed")) < 0.001f, "SDL phase accounting does not reconcile");
        }
        require(activeFrames > 0, "GPU smoke test did not acquire any frames");
        const auto path = std::filesystem::path(SDL_GetBasePath()) / "profiling-overlay.png";
        screenshot(*sdl, (*data)->Store, path.string().c_str());
        std::printf("PASS: real SDL phase accounting, Lua ResetStats, F11 dispatch, 8 Hz texture reuse, resized/letterboxed window; preview: %s\n", path.string().c_str());
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}

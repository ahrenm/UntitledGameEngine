#include "Profiling/FrameProfiler.h"
#include "Profiling/ProfilingOverlay.h"
#include <Layers/DataStores/DataSerializer.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace
{
std::uint64_t tick = 0;
std::uint64_t fakeClock() { return tick; }
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
float value(const DataStore& store, const std::string& key)
{
    const auto* entry = store.Find(key);
    require(entry && !entry->Meta.Serialize && entry->Meta.Source == DataSource::RuntimeTransient,
            "missing or persistent profiling value");
    return entry->Value.As<float>();
}
class WorkLayer : public AppLayer
{
public:
    std::uint64_t updateNs = 0;
    std::uint64_t drawNs = 0;
    int updates = 0;
    int draws = 0;
    float lastDelta = 0;
    void Update() override { tick += updateNs; ++updates; }
    void Draw(float deltaTime) override { tick += drawNs; lastDelta = deltaTime; ++draws; }
};

void testTimings()
{
    DataStore store;
    auto first = std::make_unique<WorkLayer>();
    auto second = std::make_unique<WorkLayer>();
    auto* a = first.get();
    auto* b = second.get();
    std::vector<LayerEntry> layers;
    // A dotted plugin label must remain an opaque label, not alter the row path.
    layers.push_back({std::move(first), "assets", "game.assets", 2.0f});
    layers.push_back({std::move(second), "physics", "physics", 4.1f});
    FrameProfiler profiler(layers, &store, fakeClock);
    const std::string ROOT = "UGE.Profiling.Layers.";
    require(store.RowsView("UGE.Profiling.Layers").Size() == 2, "layer rows are not enumerable");
    require(store.Get(ROOT + "0.Name")->As<std::string>() == "assets", "logical label lost");
    require(store.Get(ROOT + "0.FactoryName")->As<std::string>() == "game.assets", "provider label lost");
    require(value(store, ROOT + "0.LoadOrder") == 2, "load order lost");
    require(value(store, ROOT + "0.CurrentUpdateTimeMs") == 0, "initial timing was not zero");
    require(value(store, ROOT + "CurrentFrameTimeMs") == 0, "initial frame total was not zero");

    a->updateNs = 2'000'000; a->drawNs = 3'000'000;
    b->updateNs = 5'000'000; b->drawNs = 7'000'000;
    bool coherent = false;
    const auto TOKEN = store.Subscribe(ROOT + "CurrentFrameTimeMs", [&](const Tag&, const DataValue&) {
        coherent = value(store, ROOT + "1.CurrentDrawTimeMs") == 7 &&
                   value(store, ROOT + "MaxFrameTimeMs") == 28;
        // Subscriber work must not inflate the frame that just completed.
        tick += 100'000'000;
    });
    tick += 33'000'000; // Frame-cap wait before capture starts.
    profiler.BeginFrame();
    profiler.UpdateLayers(layers);
    tick += 11'000'000; // BeginFrame/EndFrame work outside per-layer methods.
    profiler.DrawLayers(layers, 0.033f);
    profiler.EndFrame();
    require(coherent, "frame completion notification preceded the layer snapshot");
    require(value(store, ROOT + "0.CurrentUpdateTimeMs") == 2 &&
            value(store, ROOT + "0.CurrentDrawTimeMs") == 3, "first layer timing incorrect");
    require(value(store, ROOT + "1.CurrentUpdateTimeMs") == 5 &&
            value(store, ROOT + "1.CurrentDrawTimeMs") == 7, "second layer timing incorrect");
    require(value(store, ROOT + "CurrentFrameTimeMs") == 28, "frame time included idle/publication or omitted render setup");
    store.Unsubscribe(TOKEN);

    a->updateNs = 1'000'000; a->drawNs = 4'000'000;
    b->updateNs = 2'000'000; b->drawNs = 1'000'000;
    tick += 1'000'000'000; // Another wait between frames must be excluded.
    profiler.BeginFrame();
    profiler.UpdateLayers(layers);
    profiler.DrawLayers(layers, 0.016f);
    profiler.EndFrame();
    require(a->updates == 2 && a->draws == 2 && b->updates == 2 && b->draws == 2,
            "profiling changed layer call counts");
    require(a->lastDelta == 0.016f && b->lastDelta == 0.016f, "delta time changed");
    require(value(store, ROOT + "0.CurrentUpdateTimeMs") == 1 &&
            value(store, ROOT + "0.MaxUpdateTimeMs") == 2, "update maximum was reset");
    require(value(store, ROOT + "0.CurrentDrawTimeMs") == 4 &&
            value(store, ROOT + "0.MaxDrawTimeMs") == 4, "draw maximum did not increase");
    require(value(store, ROOT + "1.MaxUpdateTimeMs") == 5 &&
            value(store, ROOT + "1.MaxDrawTimeMs") == 7, "layer maxima were mixed");
    require(value(store, ROOT + "CurrentFrameTimeMs") == 8 &&
            value(store, ROOT + "MaxFrameTimeMs") == 28, "frame maximum incorrect");
    const auto lines = ProfilingOverlay::FormatLines(store);
    require(lines.size() == 5 && lines[1].find("8.000") != std::string::npos &&
            lines[1].find("28.000") != std::string::npos, "overlay frame totals incorrect");
    require(lines[3].find("assets > game.assets") != std::string::npos &&
            lines[4].find("physics") != std::string::npos, "overlay lost provider/layer labels");
    require(lines[3].find("1.000") != std::string::npos && lines[3].find("4.000") != std::string::npos,
            "overlay current update/draw timings incorrect");

    // Stored maxima are authoritative, including direct DataLayer edits.
    store.Set(ROOT + "0.MaxUpdateTimeMs", DataValue{50.0f});
    store.Set(ROOT + "0.MaxDrawTimeMs", DataValue{60.0f});
    store.Set(ROOT + "MaxFrameTimeMs", DataValue{70.0f});
    profiler.BeginFrame();
    profiler.UpdateLayers(layers);
    profiler.DrawLayers(layers, 0.016f);
    profiler.EndFrame();
    require(value(store, ROOT + "0.MaxUpdateTimeMs") == 50 &&
            value(store, ROOT + "0.MaxDrawTimeMs") == 60 &&
            value(store, ROOT + "MaxFrameTimeMs") == 70, "stored maxima were overwritten by private state");

    FrameProfiler::ResetStats(store);
    FrameProfiler::ResetStats(store); // Safe to reset more than once.
    for (const auto row : store.RowsView("UGE.Profiling.Layers"))
    {
        require(value(store, row.Prefix() + ".MaxUpdateTimeMs") == 0 &&
                value(store, row.Prefix() + ".MaxDrawTimeMs") == 0, "layer maximum was not reset");
    }
    require(value(store, ROOT + "MaxFrameTimeMs") == 0, "frame maximum was not reset");
    require(value(store, ROOT + "CurrentFrameTimeMs") == 8 &&
            value(store, ROOT + "0.CurrentDrawTimeMs") == 4, "reset changed current timings");

    a->drawNs = 1'000'000;
    profiler.BeginFrame();
    profiler.UpdateLayers(layers);
    // Lua may request a reset during Update(), before publication at EndFrame().
    FrameProfiler::ResetStats(store);
    profiler.DrawLayers(layers, 0.016f);
    profiler.EndFrame();
    require(value(store, ROOT + "0.MaxUpdateTimeMs") == 1 &&
            value(store, ROOT + "0.MaxDrawTimeMs") == 1 &&
            value(store, ROOT + "1.MaxUpdateTimeMs") == 2 &&
            value(store, ROOT + "1.MaxDrawTimeMs") == 1 &&
            value(store, ROOT + "MaxFrameTimeMs") == 5, "old maxima returned after reset");
}
void testEmptyAndMissingStore()
{
    std::vector<LayerEntry> empty;
    DataStore store;
    FrameProfiler::ResetStats(store);
    require(!store.Has("UGE.Profiling.Layers.MaxFrameTimeMs"), "early reset created capture data");
    require(ProfilingOverlay::FormatLines(store).empty(), "overlay rendered absent profiling data");
    FrameProfiler profiler(empty, &store, fakeClock);
    profiler.BeginFrame();
    tick += 1'000'000;
    profiler.UpdateLayers(empty);
    profiler.DrawLayers(empty, 0);
    profiler.EndFrame();
    require(value(store, "UGE.Profiling.Layers.CurrentFrameTimeMs") == 1, "empty stack timing failed");

    FrameProfiler detached(empty, nullptr, fakeClock);
    detached.BeginFrame();
    detached.EndFrame();
}
}

int main()
{
    try
    {
        testTimings();
        testEmptyAndMissingStore();
        std::puts("PASS: current/max timings, DataLayer-owned maxima and reset/reaccumulation, labels, transient rows, notifications, wait/publication exclusion, disabled-store safety");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}

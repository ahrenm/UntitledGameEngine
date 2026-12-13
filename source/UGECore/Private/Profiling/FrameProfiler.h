#pragma once

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <LayerEntry.h>
#include <Layers/DataStores/DataStore.h>
#include <cstdint>
#include <array>
#include <optional>
#include <span>
#include <vector>

// CPU elapsed times in milliseconds. Owned by one Run() capture session; all
// profiling state and implementation are absent when profiling is compiled out.
class FrameProfiler
{
public:
    using Clock = std::uint64_t (*)(); // Monotonic nanoseconds; injectable for verification.
    enum class Metric { FrameSetup, SwapchainWait, ProfilingOverlay, GPUSubmission,
                        LayerUpdates, LayerDraws, Unattributed, Frame, Count };
    // Records a CPU elapsed interval, including blocking. Null profiler is a no-op.
    class Scope
    {
    public:
        Scope(FrameProfiler* profiler, Metric metric);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    private:
        FrameProfiler* m_profiler;
        Metric m_metric;
        std::uint64_t m_start = 0;
    };
    FrameProfiler(std::span<const LayerEntry> layers, DataStore* store, Clock clock = now);
    void BeginFrame();
    void UpdateLayers(std::span<LayerEntry> layers);
    void DrawLayers(std::span<LayerEntry> layers, float deltaTime);
    void EndFrame();
    // Zero stored maxima without altering current timings, labels or display state.
    static void ResetStats(DataStore& store);

private:
    struct Measurements
    {
        Tag currentUpdateKey;
        Tag currentDrawKey;
        Tag maxUpdateKey;
        Tag maxDrawKey;
        std::uint64_t updateNs = 0;
        std::uint64_t drawNs = 0;
    };

    struct Total
    {
        Tag currentKey{""};
        Tag maxKey{""};
        std::uint64_t elapsedNs = 0;
    };

    static std::uint64_t now();
    static float milliseconds(std::uint64_t elapsed);
    void publish(bool initialize = false);

    DataStore* m_store;
    Clock m_clock;
    std::vector<Measurements> m_layers;
    std::array<Total, static_cast<std::size_t>(Metric::Count)> m_totals;
    std::vector<DataStore::Write> m_publication;
    std::uint64_t m_frameStart = 0;
    std::optional<std::uint64_t> m_submissionEnd;
};
#endif

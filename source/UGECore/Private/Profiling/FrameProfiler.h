#pragma once

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <LayerEntry.h>
#include <Layers/DataStores/DataStore.h>
#include <cstdint>
#include <span>
#include <vector>

// CPU elapsed times in milliseconds. Owned by one Run() capture session; all
// profiling state and implementation are absent when profiling is compiled out.
class FrameProfiler
{
public:
    using Clock = std::uint64_t (*)(); // Monotonic nanoseconds; injectable for verification.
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
        float currentUpdateMs = 0.0f;
        float currentDrawMs = 0.0f;
    };

    static std::uint64_t now();
    static float milliseconds(std::uint64_t start, std::uint64_t end);
    void publish();

    DataStore* m_store;
    Clock m_clock;
    std::vector<Measurements> m_layers;
    std::uint64_t m_frameStart = 0;
    float m_currentFrameMs = 0.0f;
    const Tag CURRENT_FRAME_KEY{"UGE.Profiling.Layers.CurrentFrameTimeMs"};
    const Tag MAX_FRAME_KEY{"UGE.Profiling.Layers.MaxFrameTimeMs"};
};
#endif

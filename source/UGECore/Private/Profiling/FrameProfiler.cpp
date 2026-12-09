#include "FrameProfiler.h"

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <cassert>

FrameProfiler::FrameProfiler(std::span<const LayerEntry> layers, DataStore* store, Clock clock)
    : m_store(store), m_clock(clock)
{
    m_layers.reserve(layers.size());
    for (std::size_t index = 0; index < layers.size(); ++index)
    {
        const std::string PREFIX = "UGE.Profiling.Layers." + std::to_string(index);
        m_layers.push_back({PREFIX + ".CurrentUpdateTimeMs", PREFIX + ".CurrentDrawTimeMs",
                            PREFIX + ".MaxUpdateTimeMs", PREFIX + ".MaxDrawTimeMs"});
        if (m_store)
        {
            m_store->Set(PREFIX + ".Name", DataValue{layers[index].name});
            m_store->Set(PREFIX + ".FactoryName", DataValue{layers[index].factoryName});
            m_store->Set(PREFIX + ".LoadOrder", DataValue{layers[index].loadOrder});
        }
    }
    publish();
}

std::uint64_t FrameProfiler::now()
{
    return SDL_GetTicksNS();
}

float FrameProfiler::milliseconds(std::uint64_t start, std::uint64_t end)
{
    return static_cast<float>(static_cast<double>(end - start) / 1'000'000.0);
}

void FrameProfiler::BeginFrame()
{
    m_frameStart = m_clock();
}

void FrameProfiler::UpdateLayers(std::span<LayerEntry> layers)
{
    assert(layers.size() == m_layers.size());
    for (std::size_t index = 0; index < layers.size(); ++index)
    {
        const auto START = m_clock();
        layers[index].layer->Update();
        auto& sample = m_layers[index];
        sample.currentUpdateMs = milliseconds(START, m_clock());
        sample.maxUpdateMs = std::max(sample.maxUpdateMs, sample.currentUpdateMs);
    }
}

void FrameProfiler::DrawLayers(std::span<LayerEntry> layers, float deltaTime)
{
    assert(layers.size() == m_layers.size());
    for (std::size_t index = 0; index < layers.size(); ++index)
    {
        const auto START = m_clock();
        layers[index].layer->Draw(deltaTime);
        auto& sample = m_layers[index];
        sample.currentDrawMs = milliseconds(START, m_clock());
        sample.maxDrawMs = std::max(sample.maxDrawMs, sample.currentDrawMs);
    }
}

void FrameProfiler::EndFrame()
{
    // Stop before DataStore notifications, so subscribers do not inflate samples.
    m_currentFrameMs = milliseconds(m_frameStart, m_clock());
    m_maxFrameMs = std::max(m_maxFrameMs, m_currentFrameMs);
    publish();
}

void FrameProfiler::publish()
{
    if (!m_store) return;
    for (const auto& sample : m_layers)
    {
        m_store->Set(sample.currentUpdateKey, DataValue{sample.currentUpdateMs});
        m_store->Set(sample.currentDrawKey, DataValue{sample.currentDrawMs});
        m_store->Set(sample.maxUpdateKey, DataValue{sample.maxUpdateMs});
        m_store->Set(sample.maxDrawKey, DataValue{sample.maxDrawMs});
    }
    m_store->Set(MAX_FRAME_KEY, DataValue{m_maxFrameMs});
    // Last notification is a convenient completed-snapshot boundary for readers.
    m_store->Set(CURRENT_FRAME_KEY, DataValue{m_currentFrameMs});
}
#endif

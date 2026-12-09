#include "FrameProfiler.h"

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <cassert>
#include <cmath>

namespace
{
float maximum(const DataStore& store, const Tag& key, float current)
{
    const auto* value = store.Get(key);
    const auto* previous = value ? value->TryAs<float>() : nullptr;
    return previous && std::isfinite(*previous) ? std::max(*previous, current) : current;
}
}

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
            m_store->Set(m_layers.back().maxUpdateKey, DataValue{0.0f});
            m_store->Set(m_layers.back().maxDrawKey, DataValue{0.0f});
        }
    }
    if (m_store) m_store->Set(MAX_FRAME_KEY, DataValue{0.0f});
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
    }
}

void FrameProfiler::EndFrame()
{
    // Stop before DataStore notifications, so subscribers do not inflate samples.
    m_currentFrameMs = milliseconds(m_frameStart, m_clock());
    publish();
}

void FrameProfiler::ResetStats(DataStore& store)
{
    for (const auto row : store.RowsView("UGE.Profiling.Layers"))
    {
        const auto PREFIX = row.Prefix() + ".";
        store.Set(PREFIX + "MaxUpdateTimeMs", DataValue{0.0f});
        store.Set(PREFIX + "MaxDrawTimeMs", DataValue{0.0f});
    }
    const Tag MAX_FRAME_KEY{"UGE.Profiling.Layers.MaxFrameTimeMs"};
    if (store.Has(MAX_FRAME_KEY)) store.Set(MAX_FRAME_KEY, DataValue{0.0f});
}

void FrameProfiler::publish()
{
    if (!m_store) return;
    for (const auto& sample : m_layers)
    {
        m_store->Set(sample.currentUpdateKey, DataValue{sample.currentUpdateMs});
        m_store->Set(sample.currentDrawKey, DataValue{sample.currentDrawMs});
        m_store->Set(sample.maxUpdateKey, DataValue{maximum(*m_store, sample.maxUpdateKey, sample.currentUpdateMs)});
        m_store->Set(sample.maxDrawKey, DataValue{maximum(*m_store, sample.maxDrawKey, sample.currentDrawMs)});
    }
    m_store->Set(MAX_FRAME_KEY, DataValue{maximum(*m_store, MAX_FRAME_KEY, m_currentFrameMs)});
    // Last notification is a convenient completed-snapshot boundary for readers.
    m_store->Set(CURRENT_FRAME_KEY, DataValue{m_currentFrameMs});
}
#endif

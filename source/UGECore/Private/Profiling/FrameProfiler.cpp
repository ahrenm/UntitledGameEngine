#include "FrameProfiler.h"

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <cassert>
#include <cmath>

namespace
{
constexpr std::array METRIC_NAMES = {"FrameSetup", "SwapchainWait", "ProfilingOverlay", "GPUSubmission",
                                     "LayerUpdates", "LayerDraws", "Unattributed", "Frame"};
static_assert(METRIC_NAMES.size() == static_cast<std::size_t>(FrameProfiler::Metric::Count));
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
    m_publication.reserve(layers.size() * 7 + METRIC_NAMES.size() * 2);
    for (std::size_t index = 0; index < METRIC_NAMES.size(); ++index)
    {
        m_totals[index].currentKey = "UGE.Profiling.Layers.Current" + std::string(METRIC_NAMES[index]) + "TimeMs";
        m_totals[index].maxKey = "UGE.Profiling.Layers.Max" + std::string(METRIC_NAMES[index]) + "TimeMs";
    }
    m_layers.reserve(layers.size());
    for (std::size_t index = 0; index < layers.size(); ++index)
    {
        const std::string PREFIX = "UGE.Profiling.Layers." + std::to_string(index);
        m_layers.push_back({PREFIX + ".CurrentUpdateTimeMs", PREFIX + ".CurrentDrawTimeMs",
                            PREFIX + ".MaxUpdateTimeMs", PREFIX + ".MaxDrawTimeMs"});
        if (m_store)
        {
            m_publication.push_back({PREFIX + ".Name", DataValue{layers[index].name}});
            m_publication.push_back({PREFIX + ".FactoryName", DataValue{layers[index].factoryName}});
            m_publication.push_back({PREFIX + ".LoadOrder", DataValue{layers[index].loadOrder}});
        }
    }
    publish(true);
}

FrameProfiler::Scope::Scope(FrameProfiler* profiler, Metric metric)
    : m_profiler(profiler), m_metric(metric)
{
    if (m_profiler) m_start = m_profiler->m_clock();
}

FrameProfiler::Scope::~Scope()
{
    if (!m_profiler) return;
    const auto END = m_profiler->m_clock();
    m_profiler->m_totals[static_cast<std::size_t>(m_metric)].elapsedNs += END - m_start;
    if (m_metric == Metric::GPUSubmission) m_profiler->m_submissionEnd = END;
}

std::uint64_t FrameProfiler::now()
{
    return SDL_GetTicksNS();
}

float FrameProfiler::milliseconds(std::uint64_t elapsed)
{
    return static_cast<float>(static_cast<double>(elapsed) / 1'000'000.0);
}

void FrameProfiler::BeginFrame()
{
    for (auto& total : m_totals) total.elapsedNs = 0;
    m_submissionEnd.reset();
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
        sample.updateNs = m_clock() - START;
        m_totals[static_cast<std::size_t>(Metric::LayerUpdates)].elapsedNs += sample.updateNs;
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
        sample.drawNs = m_clock() - START;
        m_totals[static_cast<std::size_t>(Metric::LayerDraws)].elapsedNs += sample.drawNs;
    }
}

void FrameProfiler::EndFrame()
{
    // Stop before DataStore notifications, so subscribers do not inflate samples.
    // A submitted frame ends at the timestamp immediately after the submission call,
    // before SDL cleanup. Frames without a swapchain still publish their CPU work.
    const auto END = m_submissionEnd ? *m_submissionEnd : m_clock();
    const auto FRAME_NS = END - m_frameStart;
    m_totals[static_cast<std::size_t>(Metric::Frame)].elapsedNs = FRAME_NS;
    const auto ACCOUNTED_NS = m_totals[static_cast<std::size_t>(Metric::LayerUpdates)].elapsedNs +
        m_totals[static_cast<std::size_t>(Metric::LayerDraws)].elapsedNs +
        m_totals[static_cast<std::size_t>(Metric::FrameSetup)].elapsedNs +
        m_totals[static_cast<std::size_t>(Metric::ProfilingOverlay)].elapsedNs +
        m_totals[static_cast<std::size_t>(Metric::GPUSubmission)].elapsedNs;
    // Swapchain wait is nested inside setup and must not be added a second time.
    assert(ACCOUNTED_NS <= FRAME_NS);
    m_totals[static_cast<std::size_t>(Metric::Unattributed)].elapsedNs =
        FRAME_NS >= ACCOUNTED_NS ? FRAME_NS - ACCOUNTED_NS : 0;
    publish();
}

void FrameProfiler::ResetStats(DataStore& store)
{
    std::vector<DataStore::Write> writes;
    for (const auto row : store.RowsView("UGE.Profiling.Layers"))
    {
        const auto PREFIX = row.Prefix() + ".";
        writes.push_back({PREFIX + "MaxUpdateTimeMs", DataValue{0.0f}});
        writes.push_back({PREFIX + "MaxDrawTimeMs", DataValue{0.0f}});
    }
    for (const auto* name : METRIC_NAMES)
    {
        const Tag KEY{"UGE.Profiling.Layers.Max" + std::string(name) + "TimeMs"};
        if (store.Has(KEY)) writes.push_back({KEY, DataValue{0.0f}});
    }
    store.SetBatch(writes);
}

void FrameProfiler::publish(bool initialize)
{
    if (!m_store) return;
    auto append = [&](const Tag& currentKey, const Tag& maxKey, std::uint64_t elapsed) {
        const float CURRENT = milliseconds(elapsed);
        m_publication.push_back({currentKey, DataValue{CURRENT}});
        m_publication.push_back({maxKey, DataValue{initialize ? 0.0f : maximum(*m_store, maxKey, CURRENT)}});
    };
    for (const auto& sample : m_layers)
    {
        append(sample.currentUpdateKey, sample.maxUpdateKey, sample.updateNs);
        append(sample.currentDrawKey, sample.maxDrawKey, sample.drawNs);
    }
    for (const auto& total : m_totals)
        append(total.currentKey, total.maxKey, total.elapsedNs);
    // Preserve the traditional final CurrentFrameTimeMs notification, while every
    // field (including maxima) is already committed for every subscriber callback.
    std::iter_swap(m_publication.end() - 2, m_publication.end() - 1);
    m_store->SetBatch(m_publication);
    m_publication.clear();
}
#endif

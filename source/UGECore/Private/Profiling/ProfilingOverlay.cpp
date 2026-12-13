#include "ProfilingOverlay.h"

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <algorithm>
#include <cmath>
#include <format>

namespace
{
constexpr int PADDING = 8;
constexpr int LINE_HEIGHT = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE + 3;
constexpr int LABEL_WIDTH = 24;
constexpr std::uint64_t REFRESH_INTERVAL_NS = 125'000'000; // 8 Hz; capture remains per frame.

float number(const DataValue* value)
{
    const auto* result = value ? value->TryAs<float>() : nullptr;
    return result && std::isfinite(*result) ? *result : 0.0f;
}
std::string asciiLabel(std::string name)
{
    for (char& character : name)
        if (static_cast<unsigned char>(character) < 32 || static_cast<unsigned char>(character) > 126)
            character = '?';
    if (name.size() > LABEL_WIDTH) name = name.substr(0, LABEL_WIDTH - 3) + "...";
    return name;
}
std::unexpected<std::string> error()
{
    return std::unexpected(std::string("Profiling overlay: ") + SDL_GetError());
}
}

std::expected<std::unique_ptr<ProfilingOverlay>, std::string>
ProfilingOverlay::Create(SDL_GPUDevice* device, Clock clock)
{
    if (!device) return std::unexpected("Profiling overlay: no GPU device");
    return std::unique_ptr<ProfilingOverlay>(new ProfilingOverlay(device, clock));
}

ProfilingOverlay::~ProfilingOverlay()
{
    if (m_transfer) SDL_ReleaseGPUTransferBuffer(m_device, m_transfer);
}

std::vector<std::string> ProfilingOverlay::FormatLines(const DataStore& store)
{
    if (!store.Has("UGE.Profiling.Layers.CurrentFrameTimeMs")) return {};
    std::vector<std::string> lines;
    lines.push_back("CPU elapsed ms (includes blocking) - display 8 Hz");
    lines.push_back("Not GPU execution time or the interval between frames");
    lines.push_back(std::format("Frame: {:.3f} ms    Max frame: {:.3f} ms",
        number(store.Get("UGE.Profiling.Layers.CurrentFrameTimeMs")),
        number(store.Get("UGE.Profiling.Layers.MaxFrameTimeMs"))));
    lines.push_back("Frame = Updates + Draws + Setup + Overlay + Submit + Remainder");
    lines.push_back(std::format("{:<27} {:>9} {:>9}", "Frame accounting", "Current", "Max"));
    for (const auto& [label, metric] : std::initializer_list<std::pair<const char*, const char*>>{
        {"Layer Updates", "LayerUpdates"}, {"Layer Draws", "LayerDraws"},
        {"Frame setup", "FrameSetup"}, {"  Swapchain wait (in setup)", "SwapchainWait"},
        {"Profiling overlay", "ProfilingOverlay"}, {"GPU submission (CPU)", "GPUSubmission"},
        {"Unattributed remainder", "Unattributed"}})
    {
        lines.push_back(std::format("{:<27} {:>9.3f} {:>9.3f}", label,
            number(store.Get("UGE.Profiling.Layers.Current" + std::string(metric) + "TimeMs")),
            number(store.Get("UGE.Profiling.Layers.Max" + std::string(metric) + "TimeMs"))));
    }
    lines.push_back("Wait is included in Setup; do not add it again.");
    lines.push_back("Equation uses current values; maxima peak independently.");
    lines.push_back(std::format("{:<24} {:>9} {:>9} {:>9} {:>9}",
        "Layer / provider", "Update", "Max upd", "Draw", "Max draw"));
    for (const auto row : store.RowsView("UGE.Profiling.Layers"))
    {
        auto name = row.Get<std::string>("Name").value_or("unknown");
        const auto factory = row.Get<std::string>("FactoryName").value_or(name);
        if (factory != name) name += " > " + factory;
        lines.push_back(std::format("{:<24} {:>9.3f} {:>9.3f} {:>9.3f} {:>9.3f}", asciiLabel(name),
            number(row.Field("CurrentUpdateTimeMs")), number(row.Field("MaxUpdateTimeMs")),
            number(row.Field("CurrentDrawTimeMs")), number(row.Field("MaxDrawTimeMs"))));
    }
    return lines;
}

std::expected<void, std::string> ProfilingOverlay::rasterize(const std::vector<std::string>& lines)
{
    std::size_t columns = 1;
    for (const auto& line : lines) columns = std::max(columns, line.size());
    const int WIDTH = static_cast<int>(columns) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE + PADDING * 2;
    const int HEIGHT = static_cast<int>(lines.size()) * LINE_HEIGHT + PADDING * 2;
    if (!m_surface || m_surface->w != WIDTH || m_surface->h != HEIGHT)
    {
        m_software.reset();
        m_surface.reset(SDL_CreateSurface(WIDTH, HEIGHT, SDL_PIXELFORMAT_RGBA32));
        if (!m_surface) return error();
        m_software.reset(SDL_CreateSoftwareRenderer(m_surface.get()));
        if (!m_software) { m_surface.reset(); return error(); }
        m_texture = GpuTexture{};
        if (m_transfer) SDL_ReleaseGPUTransferBuffer(m_device, m_transfer);
        m_transfer = nullptr;
    }
    // Clear replaces RGBA pixels, providing the backing color in this same quad.
    if (!SDL_SetRenderDrawColor(m_software.get(), 12, 16, 24, 230) ||
        !SDL_RenderClear(m_software.get()) ||
        !SDL_SetRenderDrawColor(m_software.get(), 235, 242, 250, 255)) return error();
    for (std::size_t index = 0; index < lines.size(); ++index)
        if (!SDL_RenderDebugText(m_software.get(), static_cast<float>(PADDING),
            static_cast<float>(PADDING + index * LINE_HEIGHT), lines[index].c_str())) return error();
    if (!SDL_RenderPresent(m_software.get())) return error();
    return {};
}

std::expected<void, std::string> ProfilingOverlay::upload(SDL_GPUCommandBuffer* commandBuffer)
{
    if (!m_texture.IsValid())
    {
        auto texture = GpuTexture::FromSurface(m_device, m_surface.get());
        if (!texture) return std::unexpected(texture.error());
        m_texture = std::move(*texture);
        return {};
    }
    const Uint32 BYTE_COUNT = static_cast<Uint32>(m_surface->w * m_surface->h * 4);
    if (!m_transfer)
    {
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = BYTE_COUNT;
        m_transfer = SDL_CreateGPUTransferBuffer(m_device, &info);
        if (!m_transfer) return error();
    }
    auto* mapped = static_cast<Uint8*>(SDL_MapGPUTransferBuffer(m_device, m_transfer, true));
    if (!mapped) return error();
    const auto* pixels = static_cast<const Uint8*>(m_surface->pixels);
    const int ROW_BYTES = m_surface->w * 4;
    for (int row = 0; row < m_surface->h; ++row)
        SDL_memcpy(mapped + row * ROW_BYTES, pixels + row * m_surface->pitch, ROW_BYTES);
    SDL_UnmapGPUTransferBuffer(m_device, m_transfer);

    auto* copy = SDL_BeginGPUCopyPass(commandBuffer);
    if (!copy) return error();
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = m_transfer;
    source.pixels_per_row = static_cast<Uint32>(m_surface->w);
    source.rows_per_layer = static_cast<Uint32>(m_surface->h);
    SDL_GPUTextureRegion destination{};
    destination.texture = m_texture.Handle();
    destination.w = source.pixels_per_row;
    destination.h = source.rows_per_layer;
    destination.d = 1;
    // Cycle the sampled texture to avoid overwriting an in-flight frame's data.
    SDL_UploadToGPUTexture(copy, &source, &destination, true);
    SDL_EndGPUCopyPass(copy);
    return {};
}

std::expected<void, std::string> ProfilingOverlay::Draw(const DataStore& store, Renderer2D& renderer,
    SDL_GPUCommandBuffer* commandBuffer, SDL_GPUTexture* swapchain, Uint32 width, Uint32 height,
    int referenceWidth, int referenceHeight)
{
    if (!commandBuffer || !swapchain || width == 0 || height == 0) return {};
    const auto NOW = m_clock();
    if (!m_lastRefresh || NOW - *m_lastRefresh >= REFRESH_INTERVAL_NS)
    {
        const auto lines = FormatLines(store);
        if (lines.empty()) return {};
        if (auto result = rasterize(lines); !result) return result;
        if (auto result = upload(commandBuffer); !result) return result;
        m_lastRefresh = NOW;
        ++m_refreshCount;
    }

    const float SCALE = std::min({1.5f, static_cast<float>(width) / (m_surface->w + 16.0f),
                                 static_cast<float>(height) / (m_surface->h + 16.0f)});
    const float MARGIN = 8.0f * SCALE;
    const SDL_FRect PANEL{MARGIN, MARGIN, m_surface->w * SCALE, m_surface->h * SCALE};
    // Full swapchain coordinates keep this independent of camera/letterboxing.
    renderer.SetReferenceSize(static_cast<int>(width), static_cast<int>(height));
    renderer.DrawTexture(m_texture, PANEL);
    renderer.SetReferenceSize(referenceWidth, referenceHeight);
    return {};
}
#endif

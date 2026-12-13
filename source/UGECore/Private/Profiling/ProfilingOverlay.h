#pragma once

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <Layers/DataStores/DataStore.h>
#include <Render/GpuTexture.h>
#include <Render/Renderer2D.h>
#include <expected>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Debug text is rasterized with SDL's built-in font. Surface, software renderer,
// GPU texture and transfer buffer are reused while the panel dimensions match.
// Text/texture refresh at 8 Hz; intervening Draw calls reuse the cached texture.
class ProfilingOverlay
{
public:
    using Clock = std::uint64_t (*)();
    static std::expected<std::unique_ptr<ProfilingOverlay>, std::string> Create(
        SDL_GPUDevice* device, Clock clock = SDL_GetTicksNS);
    ~ProfilingOverlay();
    std::expected<void, std::string> Draw(const DataStore& store, Renderer2D& renderer,
        SDL_GPUCommandBuffer* commandBuffer, SDL_GPUTexture* swapchain, Uint32 width, Uint32 height,
        int referenceWidth, int referenceHeight);

    // Pure formatting, shared by the display and console verification.
    static std::vector<std::string> FormatLines(const DataStore& store);
    [[nodiscard]] std::uint64_t RefreshCount() const { return m_refreshCount; }

private:
    ProfilingOverlay(SDL_GPUDevice* device, Clock clock) : m_device(device), m_clock(clock) {}
    std::expected<void, std::string> rasterize(const std::vector<std::string>& lines);
    std::expected<void, std::string> upload(SDL_GPUCommandBuffer* commandBuffer);

    SDL_GPUDevice* m_device;
    Clock m_clock;
    std::optional<std::uint64_t> m_lastRefresh;
    std::uint64_t m_refreshCount = 0;
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> m_surface{nullptr, SDL_DestroySurface};
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> m_software{nullptr, SDL_DestroyRenderer};
    GpuTexture m_texture;
    SDL_GPUTransferBuffer* m_transfer = nullptr;
};
#else
// Completes SDLLayer's owning pointer without allocating resources or linking
// display code in a non-profiling build. Public SDLLayer layouts stay identical.
class ProfilingOverlay {};
#endif

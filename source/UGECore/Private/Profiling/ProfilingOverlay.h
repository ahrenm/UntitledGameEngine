#pragma once

#if defined(UGE_ENABLE_PROFILING) && UGE_ENABLE_PROFILING
#include <Layers/DataStores/DataStore.h>
#include <Render/GpuTexture.h>
#include <Render/Renderer2D.h>
#include <expected>
#include <memory>
#include <string>
#include <vector>

// Debug text is rasterized with SDL's built-in font. Surface, software renderer,
// GPU texture and transfer buffer are reused while the panel dimensions match.
class ProfilingOverlay
{
public:
    static std::expected<std::unique_ptr<ProfilingOverlay>, std::string> Create(SDL_GPUDevice* device);
    ~ProfilingOverlay();
    std::expected<void, std::string> Draw(const DataStore& store, Renderer2D& renderer,
        SDL_GPUCommandBuffer* commandBuffer, SDL_GPUTexture* swapchain, Uint32 width, Uint32 height,
        int referenceWidth, int referenceHeight);

    // Pure formatting, shared by the display and console verification.
    static std::vector<std::string> FormatLines(const DataStore& store);

private:
    explicit ProfilingOverlay(SDL_GPUDevice* device) : m_device(device) {}
    std::expected<void, std::string> rasterize(const std::vector<std::string>& lines);
    std::expected<void, std::string> upload(SDL_GPUCommandBuffer* commandBuffer);

    SDL_GPUDevice* m_device;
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

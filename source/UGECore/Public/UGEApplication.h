#pragma once
#include "LaunchSettings.h"
#include "Layers/AppLayer.h"
#include "Layers/SDLLayer.h"
#include "ServiceLocator.h"
#include "LayerEntry.h"
#include <expected>
#include <memory>
#include <string>
#include <span>
#include <utility>
#include <vector>

class UGEApplication
{
public:
    // ── Launch configuration ──────────────────────────────────────────────────
    // Set these fields before calling Create() to configure the window.
    // Defaults are defined in LaunchSettings.
    static LaunchSettings Settings;

    [[nodiscard]] static std::expected<std::unique_ptr<UGEApplication>, std::string>
    Create(int Argc, char* Argv[], LaunchSettings LaunchConfig);

    ~UGEApplication();

    void Run();

    // Non-owning view; entries remain valid for this application's lifetime.
    [[nodiscard]] std::span<const LayerEntry> Layers() const noexcept { return m_layers; }

private:
    UGEApplication() = default;

    SDLLayer* m_sdlLayer = nullptr;

    std::vector<LayerEntry> m_layers;

    template<typename T>
    T* pushLayer(std::unique_ptr<T> layer, std::string name, std::string factoryName, float loadOrder)
    {
        T* ptr = layer.get();
        m_layers.push_back({std::move(layer), std::move(name), std::move(factoryName), loadOrder});
        // Delegate all ServiceLocator registration to the layer itself.
        ptr->RegisterWithServiceLocator();
        return ptr;
    }

    // Dispatch an SDL event to all layers in reverse push order.
    // Stops at the first layer that returns true from HandleEvent().
    void dispatchEvent(SDL_Event& Event);
};

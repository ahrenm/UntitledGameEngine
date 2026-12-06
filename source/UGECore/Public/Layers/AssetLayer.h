#pragma once
#include "AppLayer.h"
#include <IScriptableObject.h>
#include <SDL3/SDL_iostream.h>
#include <cstddef>
#include <string>
#include <vector>

// Backend-neutral service. Virtual paths use assets/... without a leading slash.
class AssetLayer : public AppLayer, public IScriptableObject
{
public:
    ~AssetLayer() override;
    AssetLayer(const AssetLayer&) = delete;
    AssetLayer& operator=(const AssetLayer&) = delete;

    virtual bool Mount(const char* realPath, const char* virtualPath, bool prepend = false) = 0;
    virtual bool Unmount(const char* realPath) = 0;
    // Caller closes with SDL_CloseIO; the stream owns its backing storage.
    virtual SDL_IOStream* OpenAsIOStream(const char* virtualPath) const = 0;
    // Empty on failure (and for empty files), matching the legacy API.
    virtual std::vector<std::byte> ReadFile(const char* virtualPath) const = 0;
    virtual bool Exists(const char* virtualPath) const = 0;
    virtual std::vector<std::string> ListFiles(const char* virtualDir) const = 0;
    virtual void LogFiles(const char* virtualDir = "") const;
    // Extract to executable-directory/OVERRIDE/{virtualPath}; false on failure
    // or if the source and destination identify the same physical file.
    virtual bool DumpAsset(const char* virtualPath) const = 0;

    void RegisterWithServiceLocator() final;
    void RegisterObject(sol::state& lua) final;

protected:
    AssetLayer() = default;
};

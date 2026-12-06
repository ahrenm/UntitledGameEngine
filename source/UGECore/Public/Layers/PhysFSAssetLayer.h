#pragma once
#include "AssetLayer.h"
#include <LayerRegistry.h>
#include <physfs.h>
#include <expected>
#include <memory>

// Subclasses inherit built-in archive formats and add handlers before mounts.
class PhysFSAssetLayer : public AssetLayer
{
public:
    REGISTER_CORE_LAYER("assets", 2.0f, AssetLayer, PhysFSAssetLayer)
    [[nodiscard]] static std::expected<std::unique_ptr<PhysFSAssetLayer>, std::string> Create();
    ~PhysFSAssetLayer() override;

    bool Mount(const char* realPath, const char* virtualPath, bool prepend = false) override;
    bool Unmount(const char* realPath) override;
    SDL_IOStream* OpenAsIOStream(const char* virtualPath) const override;
    std::vector<std::byte> ReadFile(const char* virtualPath) const override;
    bool Exists(const char* virtualPath) const override;
    std::vector<std::string> ListFiles(const char* virtualDir) const override;
    void LogFiles(const char* virtualDir = "") const override;
    bool DumpAsset(const char* virtualPath) const override;

    // Callback bridge into the same PhysicsFS instance used by the engine.
    static void SetArchiveError(PHYSFS_ErrorCode code);

protected:
    PhysFSAssetLayer() = default;
    // Invoke from Create() after the most-derived object is fully constructed.
    [[nodiscard]] std::expected<void, std::string> initialize();
    [[nodiscard]] virtual std::expected<void, std::string> registerAdditionalArchivers() { return {}; }
    // Optional callback state remains alive until after archives close.
    [[nodiscard]] std::expected<void, std::string>
    registerArchiver(const PHYSFS_Archiver& archiver, std::shared_ptr<void> lifetime = {});
    // Invoke in a derived destructor if callbacks reference derived members.
    void shutdown();

private:
    bool m_initialized = false;
    std::vector<std::shared_ptr<void>> m_archiverLifetimes;
    static const char* lastError();
    void listFilesRecursive(const char* dir, std::vector<std::string>& out) const;
};

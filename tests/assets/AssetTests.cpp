#include <Layers/PhysFSAssetLayer.h>
#include <Layers/PhysFSLayer.h>
#include <AssetFileInterface.h>
#include <UGEApplication.h>
#include <ServiceLocator.h>
#include "ConfigLoader.h"
#include "ModuleLoader.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <type_traits>

namespace
{
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
void write(const std::filesystem::path& path, std::string_view contents)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << contents;
    require(bool(file), "fixture write failed");
}
std::string read(AssetLayer& assets, const char* path)
{
    const auto bytes = assets.ReadFile(path);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
class Ordinary : public AppLayer
{
public:
    static std::expected<std::unique_ptr<Ordinary>, std::string> Create()
    { return std::unique_ptr<Ordinary>(new Ordinary()); }
private:
    Ordinary() = default;
};
class Another : public AppLayer
{
public:
    static std::expected<std::unique_ptr<Another>, std::string> Create()
    { return std::unique_ptr<Another>(new Another()); }
private:
    Another() = default;
};
void registryTests()
{
    LayerRegistry registry;
    registry.RegisterLayer<Ordinary>("z", 1.0f);
    registry.RegisterLayer<Ordinary>("a", 1.0f);
    registry.RegisterCore<AssetLayer, PhysFSAssetLayer>("assets", 2.0f);
    registry.RegisterOverride<AssetLayer, PhysFSAssetLayer>("replacement");
    registry.RegisterOverride<AppLayer, Ordinary>("wrong");
    auto plan = registry.Resolve({});
    require(bool(plan) && plan->size() == 3, "unselected providers auto-started");
    require((*plan)[0].name == "a" && (*plan)[1].name == "z", "equal-order layers are unstable");
    plan = registry.Resolve({{"assets", "replacement"}});
    require(bool(plan) && plan->back().factoryName == "replacement" && plan->back().loadOrder == 2.0f,
            "replacement did not inherit slot order");
    require(!registry.Resolve({{"missing", "replacement"}}), "unknown slot accepted");
    require(!registry.Resolve({{"assets", "missing"}}), "unknown provider accepted");
    require(!registry.Resolve({{"assets", "wrong"}}), "incompatible provider accepted");
    require(!registry.Resolve({{"assets", "a"}}), "ordinary layer accepted as replacement");
    require(bool(registry.Resolve({{"assets", "assets"}})), "explicit default rejected");
    registry.RegisterCore<AssetLayer, PhysFSAssetLayer>("assets", 2.0f);
    require(bool(registry.Resolve({})), "identical header registration rejected");
    registry.RegisterLayer<Another>("a", 1.0f);
    require(!registry.Resolve({}), "conflicting registrations accepted");

    LayerRegistry invalid;
    invalid.RegisterFactory("null", 1, []() -> std::expected<std::unique_ptr<AppLayer>, std::string> {
        return std::unique_ptr<AppLayer>{};
    });
    require(!invalid.Create("null"), "null factory result accepted");
    require(!invalid.Create("missing"), "missing factory accepted");
}
void configTests(const std::filesystem::path& directory)
{
    const auto path = directory / "UGESettings.toml";
    write(path, "WindowTitle = 'test'\n");
    auto settings = LoadLaunchSettingsFromAppDirectory();
    require(bool(settings) && settings->CoreOverrides.empty(), "legacy config rejected");
    for (const auto* contents : {"CoreOverrides = 7\n", "[CoreOverrides]\nassets = 7\n",
                                 "[CoreOverrides]\nassets = ''\n", "[CoreOverrides]\n'' = 'test'\n"})
    {
        write(path, contents);
        require(!LoadLaunchSettingsFromAppDirectory(), "malformed override configuration accepted");
    }
    write(path, "[CoreOverrides]\nassets = 'test-game-assets'\n");
    settings = LoadLaunchSettingsFromAppDirectory();
    require(bool(settings) && settings->CoreOverrides.at("assets") == "test-game-assets", "override parsing failed");
}
void assetTests(const std::filesystem::path& directory, const std::filesystem::path& pak)
{
    auto& registry = LayerRegistry::Instance();
    auto plan = registry.Resolve({});
    require(bool(plan), "default registration plan failed across DLLs");
    require(std::ranges::none_of(*plan, [](const auto& layer) {
        return layer.factoryName == "test-game-assets" || layer.factoryName == "test-conflicting-assets";
    }), "plugin provider auto-started");

    write(directory / "custom.ugearchive", "UGE1custom payload");
    std::filesystem::create_directories(directory / "loose");
    write(directory / "loose/custom.txt", "loose override");
    write(directory / "loose/empty.txt", "");
    UGEApplication::Settings.MountPoints = {{pak.string(), "/", true},
                                           {"custom.ugearchive", "/assets", true}};
    // Some built-in format sniffers accept this tiny fixture as an empty archive;
    // the custom entry must only become readable with the game handler installed.
    auto initial = registry.Create("assets");
    if (initial)
    {
        auto* defaultAssets = dynamic_cast<AssetLayer*>(initial->get());
        require(!defaultAssets->Exists("assets/custom.txt"), "custom entry readable without game handler");
        initial->reset();
    }
    else require(initial.error().find("failed to mount") != std::string::npos, "default provider failed before mounting");
    require(!registry.Create("test-conflicting-assets"), "duplicate extension accepted");
    const auto mounts = UGEApplication::Settings.MountPoints;
    UGEApplication::Settings.MountPoints = {{pak.string(), "assets/../invalid", true}};
    require(!registry.Create("test-game-assets"), "invalid mount unexpectedly succeeded");
    UGEApplication::Settings.MountPoints = mounts;
    // Initialization failures must fully shut down their partially initialized VFS.
    plan = registry.Resolve({{"assets", "test-game-assets"}});
    require(bool(plan), "configured provider resolution failed");
    const auto slot = std::ranges::find_if(*plan, [](const auto& layer) { return layer.name == "assets"; });
    require(slot != plan->end() && slot->loadOrder == 2.0f, "asset slot order changed");
    auto selected = registry.Create(slot->factoryName);
    require(bool(selected), selected ? "" : selected.error().c_str());
    auto* assets = dynamic_cast<AssetLayer*>(selected->get());
    require(assets != nullptr, "plugin does not implement AssetLayer");
    assets->RegisterWithServiceLocator();
    require(ServiceLocator::TryGet<PhysFSLayer>() == assets, "legacy service lookup is incompatible");
    require(assets->Exists("assets/shaders/sprite.vert.spv"), "built-in ZIP support was lost");
    require(!assets->ReadFile("assets/shaders/sprite.vert.spv").empty(), "built-in archive read failed");
    require(read(*assets, "assets/custom.txt") == "custom payload", "custom archive read failed");
    require(assets->Exists("assets/custom.txt"), "custom archive stat failed");
    require(!assets->Exists("assets/missing.txt"), "missing custom file exists");
    require(!assets->OpenAsIOStream("assets/missing.txt"), "missing file stream opened");
    auto files = assets->ListFiles("");
    require(std::ranges::find(files, "assets/custom.txt") != files.end(), "custom archive enumeration failed");
    require(std::ranges::none_of(files, [](const auto& file) { return file.starts_with('/'); }),
            "root enumeration produced absolute virtual paths");

    AssetFileInterface adapter;
    auto virtualFile = adapter.Open("assets/virtual.txt");
    require(virtualFile && adapter.Length(virtualFile) == 13, "RmlUi bypassed AssetLayer");
    adapter.Close(virtualFile);
    auto file = adapter.Open("assets/custom.txt");
    require(file && adapter.Length(file) == 14, "RmlUi did not open the selected provider");
    char bytes[32]{};
    require(adapter.Read(bytes, 6, file) == 6 && std::string_view(bytes, 6) == "custom", "RmlUi read failed");
    require(adapter.Tell(file) == 6 && adapter.Seek(file, -7, SEEK_END), "RmlUi seek/tell failed");
    require(adapter.Read(bytes, 32, file) == 7 && std::string_view(bytes, 7) == "payload", "RmlUi end-relative seek failed");
    require(!adapter.Seek(file, -1, SEEK_SET) && !adapter.Seek(file, 0, 999), "invalid RmlUi seek accepted");
    adapter.Close(file);

    const auto loose = (directory / "loose").string();
    require(assets->Mount(loose.c_str(), "/assets", true), "loose mount failed");
    require(read(*assets, "assets/custom.txt") == "loose override", "mount precedence failed");
    auto* empty = assets->OpenAsIOStream("assets/empty.txt");
    require(empty && SDL_GetIOSize(empty) == 0, "empty stream failed");
    SDL_CloseIO(empty);
    require(assets->Unmount(loose.c_str()), "unmount failed");
    require(read(*assets, "assets/custom.txt") == "custom payload", "unmount did not restore custom archive");

    sol::state lua;
    lua.open_libraries(sol::lib::base);
    assets->RegisterObject(lua);
    auto dumped = lua.safe_script("return UGE.DumpAsset('assets/custom.txt')", sol::script_pass_on_error);
    require(dumped.valid() && dumped.get<bool>(), "inherited Lua DumpAsset failed");
    require(std::filesystem::exists(directory / "OVERRIDE/assets/custom.txt"), "DumpAsset output missing");
    auto* detached = assets->OpenAsIOStream("assets/custom.txt");
    require(detached != nullptr, "detached stream failed");
    selected->reset();
    require(!ServiceLocator::Has<AssetLayer>(), "asset service outlived its provider");
    require(SDL_ReadIO(detached, bytes, 6) == 6, "stream backing storage died with provider");
    SDL_CloseIO(detached);

    UGEApplication::Settings.MountPoints = {{pak.string(), "/", true}};
    auto core = registry.Create("assets");
    require(bool(core), "default provider could not restart after plugin teardown");
    core->reset();
    auto again = registry.Create("test-game-assets");
    require(bool(again), "custom handler was not removed during shutdown");
}
}

int main(int argc, char* argv[])
{
    try
    {
        static_assert(std::is_same_v<PhysFSLayer, AssetLayer>);
        require(argc == 2, "usage: uge_asset_tests <assets.pak>");
        const auto directory = std::filesystem::path(SDL_GetBasePath());
        UGEApplication::Settings.ExecutablePath = argv[0];
        std::string error;
        require(ModuleLoader::LoadModulesRelativeToExecutable({"UGEAssetTestPlugin"}, error), error.c_str());
        registryTests();
        configTests(directory);
        assetTests(directory, std::filesystem::absolute(argv[1]));
        std::puts("PASS: registry selection, TOML validation, DLL provider, mixed archive formats, mount priority, RmlUi streams, Lua, teardown/restart");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}

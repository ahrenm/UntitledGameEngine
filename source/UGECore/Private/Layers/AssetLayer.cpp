#include <Layers/AssetLayer.h>
#include <ServiceLocator.h>

AssetLayer::~AssetLayer()
{
    if (ServiceLocator::TryGet<AssetLayer>() == this)
        ServiceLocator::Remove<AssetLayer>();
}

void AssetLayer::RegisterWithServiceLocator()
{
    ServiceLocator::Provide<AssetLayer>(this);
}

void AssetLayer::RegisterObject(sol::state& lua)
{
    auto uge = lua["UGE"].get_or_create<sol::table>();
    uge.set_function("DumpAsset", [this](const std::string& path) { return DumpAsset(path.c_str()); });
}

void AssetLayer::LogFiles(const char* virtualDir) const
{
    for (const auto& path : ListFiles(virtualDir)) Log("Asset: " + path);
}

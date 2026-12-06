#pragma once
#include <Layers/AppLayer.h>
#include <concepts>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <vector>

class LayerRegistry
{
public:
    using Factory = std::function<std::expected<std::unique_ptr<AppLayer>, std::string>()>;
    using Overrides = std::unordered_map<std::string, std::string>;
    enum class Kind { Ordinary, Core, Override };
    struct PlannedLayer { std::string name; std::string factoryName; float loadOrder; };

    static LayerRegistry& Instance();
    void RegisterFactory(std::string_view name, float loadOrder, Factory factory);
    [[nodiscard]] bool HasFactory(std::string_view name) const;
    [[nodiscard]] float LoadOrderOf(std::string_view name) const;
    // Only automatic layers; replacement candidates never auto-start.
    [[nodiscard]] std::vector<std::string> Names() const;
    [[nodiscard]] std::expected<std::vector<PlannedLayer>, std::string> Resolve(const Overrides& overrides) const;
    [[nodiscard]] std::expected<std::unique_ptr<AppLayer>, std::string> Create(std::string_view name) const;

    template<typename Type>
    void RegisterLayer(std::string_view name, float loadOrder)
    {
        registerEntry(name, makeEntry<Type>(loadOrder, Kind::Ordinary, typeid(void)));
    }
    template<typename Interface, typename Type>
    void RegisterCore(std::string_view name, float loadOrder)
    {
        static_assert(std::derived_from<Type, Interface>);
        auto entry = makeEntry<Type>(loadOrder, Kind::Core, typeid(Interface));
        entry.accepts = [](AppLayer* layer) { return dynamic_cast<Interface*>(layer) != nullptr; };
        registerEntry(name, std::move(entry));
    }
    template<typename Interface, typename Type>
    void RegisterOverride(std::string_view name)
    {
        static_assert(std::derived_from<Type, Interface>);
        auto entry = makeEntry<Type>(0.0f, Kind::Override, typeid(Interface));
        entry.accepts = [](AppLayer* layer) { return dynamic_cast<Interface*>(layer) != nullptr; };
        registerEntry(name, std::move(entry));
    }

private:
    struct Entry
    {
        Factory factory;
        float loadOrder = 0.0f;
        Kind kind = Kind::Ordinary;
        std::type_index contract = typeid(void);
        std::type_index implementation = typeid(void);
        std::function<bool(AppLayer*)> accepts;
    };
    template<typename Type>
    static Entry makeEntry(float loadOrder, Kind kind, std::type_index contract)
    {
        static_assert(std::derived_from<Type, AppLayer>);
        return { []() -> std::expected<std::unique_ptr<AppLayer>, std::string> {
            auto result = Type::Create();
            if (!result) return std::unexpected(result.error());
            return std::move(*result);
        }, loadOrder, kind, contract, typeid(Type), {} };
    }
    void registerEntry(std::string_view name, Entry entry);
    std::unordered_map<std::string, Entry> m_entries;
    std::vector<std::string> m_registrationErrors;
};

// Put macros in the concrete class header's public section. Inline registrars
// may execute in several DLLs; repeated identical registrations are idempotent.
#define UGE_REGISTER_LAYER_BODY(...) \
    struct _LayerRegistrar { \
        _LayerRegistrar() { __VA_ARGS__; } \
    }; \
    static inline _LayerRegistrar _s_layerReg{};
#define REGISTER_LAYER(Name, Order, Type) \
    UGE_REGISTER_LAYER_BODY(LayerRegistry::Instance().RegisterLayer<Type>(Name, Order))
#define REGISTER_CORE_LAYER(Name, Order, Interface, Type) \
    UGE_REGISTER_LAYER_BODY(LayerRegistry::Instance().RegisterCore<Interface, Type>(Name, Order))
#define REGISTER_LAYER_OVERRIDE(Name, Interface, Type) \
    UGE_REGISTER_LAYER_BODY(LayerRegistry::Instance().RegisterOverride<Interface, Type>(Name))

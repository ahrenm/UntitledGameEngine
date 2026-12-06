#include <LayerRegistry.h>
#include <algorithm>
#include <cmath>

LayerRegistry& LayerRegistry::Instance()
{
    static LayerRegistry instance;
    return instance;
}

void LayerRegistry::registerEntry(std::string_view name, Entry entry)
{
    if (name.empty() || !std::isfinite(entry.loadOrder))
    {
        m_registrationErrors.push_back("LayerRegistry: invalid layer name or load order");
        return;
    }
    const auto existing = m_entries.find(std::string(name));
    if (existing != m_entries.end())
    {
        const auto& previous = existing->second;
        if (entry.implementation != typeid(void) && previous.implementation == entry.implementation &&
            previous.kind == entry.kind && previous.contract == entry.contract &&
            previous.loadOrder == entry.loadOrder)
            return;
        m_registrationErrors.push_back("LayerRegistry: conflicting registration for '" + std::string(name) + "'");
        return;
    }
    m_entries.emplace(std::string(name), std::move(entry));
}

void LayerRegistry::RegisterFactory(std::string_view name, float loadOrder, Factory factory)
{
    registerEntry(name, Entry{std::move(factory), loadOrder});
}

bool LayerRegistry::HasFactory(std::string_view name) const
{
    return m_entries.contains(std::string(name));
}

float LayerRegistry::LoadOrderOf(std::string_view name) const
{
    const auto it = m_entries.find(std::string(name));
    return it == m_entries.end() ? 0.0f : it->second.loadOrder;
}

std::vector<std::string> LayerRegistry::Names() const
{
    std::vector<std::string> result;
    for (const auto& [name, entry] : m_entries)
        if (entry.kind != Kind::Override) result.push_back(name);
    std::sort(result.begin(), result.end(), [this](const auto& a, const auto& b) {
        const float A_ORDER = m_entries.at(a).loadOrder;
        const float B_ORDER = m_entries.at(b).loadOrder;
        return A_ORDER == B_ORDER ? a < b : A_ORDER < B_ORDER;
    });
    return result;
}

std::expected<std::vector<LayerRegistry::PlannedLayer>, std::string>
LayerRegistry::Resolve(const Overrides& overrides) const
{
    if (!m_registrationErrors.empty()) return std::unexpected(m_registrationErrors.front());
    for (const auto& [slot, provider] : overrides)
    {
        const auto core = m_entries.find(slot);
        if (core == m_entries.end() || core->second.kind != Kind::Core)
            return std::unexpected("CoreOverrides: '" + slot + "' is not an overridable core layer");
        const auto candidate = m_entries.find(provider);
        if (candidate == m_entries.end())
            return std::unexpected("CoreOverrides: provider '" + provider + "' for '" + slot + "' is not registered");
        if (provider != slot && (candidate->second.kind != Kind::Override ||
                                 candidate->second.contract != core->second.contract))
            return std::unexpected("CoreOverrides: provider '" + provider + "' is incompatible with '" + slot + "'");
    }
    std::vector<PlannedLayer> result;
    for (const auto& name : Names())
    {
        const auto replacement = overrides.find(name);
        result.push_back({name, replacement == overrides.end() ? name : replacement->second,
                          m_entries.at(name).loadOrder});
    }
    return result;
}

std::expected<std::unique_ptr<AppLayer>, std::string>
LayerRegistry::Create(std::string_view name) const
{
    const auto it = m_entries.find(std::string(name));
    if (it == m_entries.end())
        return std::unexpected("LayerRegistry: no factory registered for '" + std::string(name) + "'");
    if (!it->second.factory)
        return std::unexpected("LayerRegistry: empty factory for '" + std::string(name) + "'");
    auto result = it->second.factory();
    if (!result) return std::unexpected("Layer '" + std::string(name) + "': " + result.error());
    if (!*result || (it->second.accepts && !it->second.accepts(result->get())))
        return std::unexpected("LayerRegistry: factory '" + std::string(name) + "' returned an invalid layer");
    return result;
}

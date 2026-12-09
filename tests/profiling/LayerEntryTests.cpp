#include <LayerEntry.h>
#include <UGEApplication.h>
#include "Profiling/FrameProfiler.h" // Must be usable with profiling compiled out.
#include <cstdio>
#include <stdexcept>
#include <vector>

class NamedLayer : public AppLayer
{
public:
    NamedLayer(std::vector<int>& destructionOrder, int id) : m_order(destructionOrder), m_id(id) {}
    ~NamedLayer() override { m_order.push_back(m_id); }
private:
    std::vector<int>& m_order;
    int m_id;
};

int main()
{
    std::vector<int> destructionOrder;
    std::vector<LayerEntry> layers;
    layers.push_back({std::make_unique<NamedLayer>(destructionOrder, 1), "assets", "plugin-assets", 2});
    layers.push_back({std::make_unique<NamedLayer>(destructionOrder, 2), "physics", "physics", 4.1f});
    if (layers.front().name != "assets" || layers.front().factoryName != "plugin-assets") return 1;
    auto moved = std::move(layers);
    while (!moved.empty()) moved.pop_back();
    if (destructionOrder != std::vector<int>{2, 1}) return 1;
    std::puts("PASS: LayerEntry metadata, move ownership and reverse teardown without profiling");
    return 0;
}

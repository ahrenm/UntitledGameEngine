#pragma once
#include <Layers/AppLayer.h>
#include <memory>
#include <string>

// A live, owned layer and the registry metadata used to select it. Present in
// every build, independently of profiling. Names are owned, not registry views.
struct LayerEntry
{
    std::unique_ptr<AppLayer> layer;
    std::string name;
    std::string factoryName;
    float loadOrder = 0.0f;
};

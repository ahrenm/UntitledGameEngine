#pragma once
#include "../Layers/LoggingLayer.h"
#include "../Layers/AssetLayer.h"
#include "../Layers/PhysFSLayer.h" // Preserve the legacy type exposed by this header.
#include "../Layers/UGEDataLayer.h"
#include "../Layers/LuaLayer.h"
#include "../Layers/SDLLayer.h"
#include "../Layers/SceneManagerLayer.h"
#include "../Layers/RmlUILayer.h"
#include "../Layers/PhysicsLayer.h"
#include "../ServiceLocator.h"

// ── GameObjectBase ────────────────────────────────────────────────────────────
// Common base class for Scenes and ViewModels.
// Includes all engine layer headers and exposes protected accessors to each
// layer via the ServiceLocator.
//
// All accessors return raw non-owning pointers — nullptr if the layer has not
// yet been registered (e.g. during early startup).  Callers should guard with
// a null-check when the availability of a layer cannot be guaranteed.
//
// Example (inside a Scene or ViewModel method):
//   if (auto* Data = GetDataLayer())
//       if (const DataValue* V = Data->Store.Get("platformerData.physics.gravity_y"))
//           float gravity = V->As<float>();
class GameObjectBase
{
public:
    virtual ~GameObjectBase() = default;

protected:
    [[nodiscard]] static LoggingLayer*   GetLoggingLayer()   { return ServiceLocator::TryGet<LoggingLayer>(); }
    [[nodiscard]] static AssetLayer*     GetPhysFSLayer()    { return GetAssetLayer(); }
    [[nodiscard]] static AssetLayer*     GetAssetLayer()     { return ServiceLocator::TryGet<AssetLayer>(); }
    [[nodiscard]] static UGEDataLayer*   GetDataLayer()      { return ServiceLocator::TryGet<UGEDataLayer>(); }
    [[nodiscard]] static LuaLayer*       GetLuaLayer()       { return ServiceLocator::TryGet<LuaLayer>(); }
    [[nodiscard]] static SDLLayer*       GetSDLLayer()       { return ServiceLocator::TryGet<SDLLayer>(); }
    [[nodiscard]] static SceneManagerLayer* GetSceneManagerLayer() { return ServiceLocator::TryGet<SceneManagerLayer>(); }
    [[nodiscard]] static RmlUILayer*     GetUILayer()        { return ServiceLocator::TryGet<RmlUILayer>(); }
    [[nodiscard]] static PhysicsLayer*   GetPhysicsLayer()   { return ServiceLocator::TryGet<PhysicsLayer>(); }
};


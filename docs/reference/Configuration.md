# Configuration

Runtime configuration is driven entirely by **`UGESettings.toml`** in the executable directory
and the plain **`LaunchSettings`** struct populated from it.

Related: [AssetSystem.md](../systems/AssetSystem.md) · [BuildWorkflow.md](BuildWorkflow.md)
Key files:
[`LaunchSettings.h`](../../source/UGECore/Public/LaunchSettings.h),
[`ConfigLoader.h`](../../source/Application/ConfigLoader.h)

---

## LaunchSettings

`LaunchSettings` (see `LaunchSettings.h`) is a plain struct populated from `UGESettings.toml` at
startup by `ConfigLoader` and passed directly to `UGEApplication::Create()`.

Fields: `WindowTitle`, `WindowWidth`, `WindowHeight`, `ExecutablePath`, `InitScript`,
`MountPoints`, `Modules` (platform-independent plugin names loaded via `ModuleLoader`),
`CoreOverrides` (core service names mapped to registered replacement factory names).

---

## UGESettings.toml

The single source of runtime configuration, copied to `cmake-build-debug/` by the build. Edit
to add/remove plugins or change mounts **without recompiling**.

```toml
WindowTitle = "Untitled Game Engine"
WindowWidth = 1600
WindowHeight = 1200
InitScript = "assets/lua/initApp.lua"

[Modules]
Load = ["UIWindows", "DemoGame", "TeaPot3D"]

[[MountPoints]]
RealPath = "assets.pak"
VirtualPath = "/"
Prepend = true

[[MountPoints]]
RealPath = "OVERRIDE/assets"
VirtualPath = "/assets"
Prepend = true
```

---

## Startup Sequence

`main()`:

1. Calls `LoadLaunchSettingsFromAppDirectory()` (reads `UGESettings.toml`).
2. Calls `ModuleLoader::LoadModulesRelativeToExecutable(settings.Modules, error)` to load all
   plugin DLLs — firing `REGISTER_LAYER` / `REGISTER_VIEWMODEL` / `REGISTER_SCENE` static
   initialisers.
3. Calls `UGEApplication::Create(Argc, Argv, settings)`.

No DLL names are hardcoded in `main.cpp`; add/remove plugins by editing `UGESettings.toml`.

## Core layer overrides

Selection happens at startup, after module registration and before any layer factories run:

```toml
[CoreOverrides]
assets = "game-assets"
```

The plugin supplying `game-assets` must appear in `Modules.Load` and register the provider
with `REGISTER_LAYER_OVERRIDE("game-assets", AssetLayer, GameAssetLayer)`. Omitting the
table selects the default `PhysFSAssetLayer`; `assets = "assets"` explicitly selects it.
Only `assets` currently declares an overridable core slot. Unknown slots, missing providers,
incompatible interfaces and conflicting registrations fail startup. Malformed tables or
empty/non-string provider names fail config loading. Provider initialization errors propagate
without falling back to a different implementation.

The selected provider occupies the core slot's load order (2.0), regardless of its plugin.
Unselected providers are never auto-created. This selects one provider for the application
lifetime; it does not swap live layers after initialization.

- `InitScript` defaults to `"assets/lua/initApp.lua"`; set to `""` to skip Lua initialisation.
- `PhysFSAssetLayer::Create()` mounts every `MountPoints` entry; non-existent paths are skipped with
  a warning (see [AssetSystem.md](../systems/AssetSystem.md)).


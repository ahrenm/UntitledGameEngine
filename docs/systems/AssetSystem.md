# Asset System

Assets are loaded through the backend-neutral **`AssetLayer`** service. The default
implementation, **`PhysFSAssetLayer`**, owns the PhysicsFS virtual filesystem (VFS). All file I/O — including RmlUi `.rml`/`.rcss`/fonts — routes through this layer.

Related: [Configuration.md](../reference/Configuration.md) ·
[DataStore.md](DataStore.md) · [SpriteSystem.md](SpriteSystem.md)
Key files: [`AssetLayer.h`](../../source/UGECore/Public/Layers/AssetLayer.h),
[`PhysFSAssetLayer.h`](../../source/UGECore/Public/Layers/PhysFSAssetLayer.h)

---

## Layout & Packing

- Assets live in `assets/` at the source root.
- On each build, `pack_assets.cmake` packs `assets/` into `cmake-build-debug/assets.pak`.
- **`OVERRIDE/assets`** (source root) is copied via `cmake -E copy_directory_if_different`
  to `cmake-build-debug/OVERRIDE/assets/` on every build — commit source-tracked overrides here.

---

## Runtime Mounting

At runtime:

- `assets.pak` is mounted to VFS root `/` with **prepend=true**.
- `OVERRIDE/assets/` (inside the build output dir) is also mounted to `/assets` with
  **prepend=true** (higher priority, last-mounted wins) — drop files there to override without
  rebuilding the pak.
- If a mount path does not exist on disk, `PhysFSAssetLayer` logs a warning and **skips** it
  (non-fatal).

Mount points are declared in `UGESettings.toml` — see
[Configuration.md](../reference/Configuration.md).

---

## Virtual Path Convention

Virtual paths always start with `assets/…` (**no leading slash**), e.g.
`"assets/ui/main.rml"`.

RmlUi file access is bridged through `AssetFileInterface` (implements `Rml::FileInterface`).

---

## AssetLayer API

Beyond `Mount()` / `Unmount()`:

| Method | Returns | Purpose |
|---|---|---|
| `ReadFile(path)` | `std::vector<std::byte>` | Read a whole file (empty on failure or empty file). |
| `OpenAsIOStream(path)` | `SDL_IOStream*` | Open an owned SDL stream; caller closes it with `SDL_CloseIO`. |
| `Exists(path)` | `bool` | Test existence. |
| `ListFiles(dir)` | `std::vector<std::string>` | Enumerate a directory. |
| `LogFiles(dir = "")` | — | Log all VFS files to `LoggingLayer`. |

Free helper `LoadTextureFromAssets(VirtualPath)` → `std::expected<GpuTexture, std::string>`
(declared in `Layers/SDLLayer.h`, resolves renderer + AssetLayer via `ServiceLocator`) loads an
image from the VFS into an SDL texture.


## Plugin providers and custom archive formats

The `assets` core slot loads at order **2.0**, before data scanning (3.0) and SDL/renderer
creation (4.0). Renderer creation already reads shader assets. Select a plugin provider with
`[CoreOverrides] assets = "game-assets"`; see [Configuration.md](../reference/Configuration.md).

A completely different backend derives from `AssetLayer`. To add custom archive formats while
retaining PhysicsFS built-in handlers and directory mounts, derive from `PhysFSAssetLayer`:

```cpp
class GameAssetLayer : public PhysFSAssetLayer
{
public:
    REGISTER_LAYER_OVERRIDE("game-assets", AssetLayer, GameAssetLayer)

    static std::expected<std::unique_ptr<GameAssetLayer>, std::string> Create()
    {
        auto layer = std::unique_ptr<GameAssetLayer>(new GameAssetLayer());
        if (auto result = layer->initialize(); !result)
            return std::unexpected(result.error());
        return layer;
    }

protected:
    std::expected<void, std::string> registerAdditionalArchivers() override
    {
        // GameArchiveDescriptor() supplies the game's PHYSFS_Archiver callbacks.
        return registerArchiver(GameArchiveDescriptor());
    }

private:
    GameAssetLayer() = default;
};
```

Put the macro in the class header's public section and compile that header into the plugin.
`initialize()` must run after the complete derived object is constructed, never from its
constructor. It initializes PhysicsFS, calls the virtual registration hook, then mounts the
configured sources. A registration or mount failure closes the partially initialized VFS.
Duplicate extensions are errors; built-in handlers are not deregistered.

`registerArchiver()` calls the engine-owned PhysicsFS instance. PhysicsFS headers are exposed
for callback structs, but `physfs-static` is a private UGECore dependency. Plugins link UGECore
and must not link a second PhysicsFS static library. Call `PhysFSAssetLayer::SetArchiveError()`
from callbacks to report errors to that same instance. Callback implementations provide the
`PHYSFS_Io` operations on their supplied stream directly, using matched allocation/destruction
within their own module. Exceptions must not escape the C callbacks.

Custom and standard archives use the same `MountPoints` list, VFS paths and priority rules.
All higher-level asset operations are inherited. The test plugin in
[`tests/assets/TestAssetPlugin.cpp`](../../tests/assets/TestAssetPlugin.cpp) provides a working
read-only archive example with independent streams for each opened file.

Handlers must remain valid through shutdown. Per-archive state belongs to each archive and
is freed in `closeArchive`. Optional shared callback state can be retained by passing a
`shared_ptr` as `registerArchiver`'s second argument; it is released after PhysicsFS closes its
archives. If callbacks refer to derived-class members, invoke protected `shutdown()` in that
class's destructor while those members are still alive. Plugin DLLs remain loaded for the
application lifetime.

## Compatibility

`Layers/PhysFSLayer.h` aliases `PhysFSLayer` to `AssetLayer`, so existing consuming pointers
and `ServiceLocator::Get<PhysFSLayer>()` continue to work with any selected backend.
`GameObjectBase::GetAssetLayer()` is the preferred accessor; `GetPhysFSLayer()` forwards to it.
`LoadTextureFromPhysFS()` forwards to `LoadTextureFromAssets()`, and the old RmlUi adapter name
aliases `AssetFileInterface`. Direct factory callers migrate to `PhysFSAssetLayer::Create()`;
plugins must be rebuilt after this interface change.

The UI adapter uses `AssetLayer::OpenAsIOStream()` and SDL stream operations, including for
fonts and stylesheets. It never bypasses the selected provider with direct PhysicsFS reads.
Memory streams returned by the core provider free their backing storage on close and remain
readable independently of the provider's lifetime.

## Opt-in verification

Normal builds do not compile or execute these tests. From the repository root on Windows:

```powershell
& tests/assets/run.ps1
```

The script builds the engine and explicit `uge_asset_tests` target with CLion's toolchain,
then runs a console test executable in `cmake-build-debug/asset-tests`. It loads a separate
plugin DLL and exercises registry selection/order/errors, TOML validation, standard ZIP plus
custom archives, directory priority, UI streams, Lua extraction, failure cleanup and restart.
It uses its own settings file and fixtures, leaving the application's settings untouched.

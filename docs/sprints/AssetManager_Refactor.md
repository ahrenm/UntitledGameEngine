# AssetManager Refactor — Design

**Status:** Design (Revision 1 — decisions & phased plan; implementation detail deferred)
**Author:** Engine team
**Date:** 2026-09-05

Related: [AssetSystem.md](../systems/AssetSystem.md) · [SpriteSystem.md](../systems/SpriteSystem.md) ·
[SDL_GPU_Migration.md](SDL_GPU_Migration.md) · [Configuration.md](../reference/Configuration.md)
Key files: [`PhysFSLayer.h`](../../source/UGECore/Public/Layers/PhysFSLayer.h) ·
[`SDLLayer.h`](../../source/UGECore/Public/Layers/SDLLayer.h) ·
[`UGEDataLayer.h`](../../source/UGECore/Public/Layers/UGEDataLayer.h)

---

## 1. Overview & Goals

`PhysFSLayer` today is a thin RAII wrapper over the PhysicsFS virtual filesystem (VFS).
This refactor evolves it into an **`AssetManager`**: still the single owner of the VFS,
but additionally the engine's front door for **typed asset loading**, **pre-loading**, and
**asset-usage tracking**.

Design goals, in priority order:

1. **Keep root APIs accessible.** Game/plugin code retains direct access to SDL GPU handles,
   raw byte reads, and `SDL_IOStream`. The AssetManager adds convenience and bookkeeping — it
   never becomes a mandatory chokepoint that hides the underlying libraries.
2. **Centralise common code paths.** Texture→GPU upload, shader/model reads, and cache
   management move behind one layer so call sites stop re-implementing them.
3. **Track and scope asset lifetime.** Provide a well-defined ownership model so assets tied to
   a scene (or other scope) are released deterministically when that scope ends.
4. **Enable pre-loading.** Allow a scene or manifest to warm the cache before first draw.

> **Scope of this revision.** This document **decides** the ownership model (§4) and the layer
> ordering (§5), and lays out a **phased full migration** (§6). Detailed API signatures and the
> concrete implementation of the chosen ownership model are **deferred to Revision 2**, to be
> written once the decisions here are ratified.

---

## 2. Current Architecture

### 2.1 The VFS wrapper (`PhysFSLayer`)

`PhysFSLayer` (`REGISTER_LAYER("physfs", 2.0f)`, load order **2**) owns `PHYSFS_init` /
`PHYSFS_deinit`, mounts the configured archives/dirs from `UGEApplication::Settings.MountPoints`,
and exposes:

| Method | Returns | Purpose |
|---|---|---|
| `Mount` / `Unmount` | `bool` | Manage VFS mounts. |
| `OpenAsIOStream(path)` | `SDL_IOStream*` | Whole file as an SDL stream. |
| `ReadFile(path)` | `std::vector<std::byte>` | Whole file into bytes. |
| `Exists(path)` | `bool` | Existence test. |
| `ListFiles(dir)` / `LogFiles(dir)` | `vector<string>` / — | Recursive enumeration / logging. |
| `DumpAsset(path)` | `bool` | Extract a VFS asset to `OVERRIDE/…` on disk. |

It also implements `IScriptableObject`, exposing `UGE.DumpAsset(path)` to Lua.

### 2.2 Typed loading lives *outside* the layer

Typed asset loading is currently **not** in `PhysFSLayer`:

- **Textures** — the free function `LoadTextureFromPhysFS(path)` in
  [`SDLLayer.cpp`](../../source/UGECore/Private/Layers/SDLLayer.cpp) resolves
  `SDLLayer::Device()` + `PhysFSLayer` via `ServiceLocator`, opens the file as an
  `SDL_IOStream`, decodes with `IMG_Load_IO`, and uploads through `GpuTexture::FromSurface`.
- **Shaders** — `Renderer2D` calls `PhysFSLayer::ReadFile` directly for SPIR-V blobs.
- **Models** — `Render3DObjectLayer` + `PhysFSMaterialReader` call `ReadFile` for `.obj`/`.mtl`.
- **Text/data** — `StateAssetsDemoViewModel` calls `ReadFile`; `UGEDataLayer` scans
  `assets/DATA/*.toml` through the VFS.

### 2.3 Consumers (migration surface)

| Consumer | Uses |
|---|---|
| `SDLLayer` (`LoadTextureFromPhysFS`, `SetBackground`) | texture load |
| `Sprite::Load`, `SpriteSheet::Load` | `LoadTextureFromPhysFS` |
| `Renderer2D::Create` | shader `ReadFile` |
| `Render3DObjectLayer`, `PhysFSMaterialReader` | model/material `ReadFile` |
| `StateAssetsDemoViewModel` | text `ReadFile` |
| `UGEDataLayer::Create` | `assets/DATA` enumeration |
| Lua | `UGE.DumpAsset` |

There is **no cache** today: each `Load` re-reads and re-uploads, and nothing tracks which
assets a scene holds.

---

## 3. Proposed API Surface (sketch)

The AssetManager keeps every existing raw method (goal #1) and adds a typed/cached tier.
Signatures below are **illustrative**; they are finalised in Revision 2.

- **Raw tier (unchanged):** `Mount`, `Unmount`, `OpenAsIOStream`, `ReadFile`, `Exists`,
  `ListFiles`, `LogFiles`, `DumpAsset`.
- **Typed tier (absorbs §2.2):**
  - `LoadTexture(path) -> expected<TextureHandle, string>` — dedups via cache, uploads to GPU.
  - `LoadShaderBytes(path)`, `LoadModel(path)` — thin typed helpers over the raw reads.
- **Preload tier:** `Preload(span<path>)` / manifest-driven warm-up; `IsLoaded(path)`.
- **Tracking tier:** per-asset record (path, type, byte size, refcount / owning scope, last-use
  frame) surfaced via a debug/inspection call and the log.

The cache is keyed by **virtual path**. The unit returned to callers (raw value vs. handle) is
determined by the ownership model chosen in §4.

---

## 4. Ownership Model — Ranked Shortlist

All three candidates share the cache; they differ in **how lifetime is expressed and reclaimed**.
Ranked by fit against the engine's current shape (single active scene, `ServiceLocator`-wired
layers, "engine handles bookkeeping" goal).

### 🥇 Rank 1 — Tag/Arena Scopes (recommended)

Assets are loaded into a **named scope** (`"global"`, `"scene"`, `"ui"`, …). A scope can be
freed as a unit; `AssetManager` releases every asset uniquely owned by it. The active-scene
scope is bound to `SceneManagerLayer` load/unload.

**Pros**
- Bulk deterministic cleanup on scene unload (covers the primary use case) **and** supports
  long-lived `global`/`ui` assets that outlive a scene.
- Bookkeeping stays in the engine; client code names a scope at load time and nothing else.
- Natural fit for preload manifests ("load these into `scene`").
- Cross-scope sharing handled by the cache (same path referenced by two scopes is uploaded once).

**Cons**
- Slightly larger API surface (scope creation/selection + default-scope rules).
- Requires a policy for assets referenced by multiple scopes (dedup + release-when-last-scope-drops).

### 🥈 Rank 2 — Scene-Scoped Groups

Every load is implicitly attached to the **active scene**; all its assets are freed when the
scene unloads via `SceneManagerLayer`.

**Pros**
- Simplest possible model; zero client bookkeeping.
- Directly matches the single-active-scene architecture.

**Cons**
- No first-class home for global/UI/persistent assets (backgrounds, fonts, shared atlases)
  that should survive scene transitions — these would reload each scene.
- No cross-scene sharing; awkward for assets used by tools/overlays outside a scene.

*Effectively a special case of Rank 1 with a single hard-coded scope, hence lower flexibility.*

### 🥉 Rank 3 — Refcounted Handles

`LoadTexture` returns an `AssetHandle` that acquires a reference; the asset frees when the last
handle drops.

**Pros**
- Most precise sharing/lifetime; no scope concept required.
- Familiar RAII ergonomics.

**Cons**
- Pushes lifetime discipline onto client code (the opposite of goal #2 — engine should own
  bookkeeping).
- Leak/cycle risk; harder to answer "what does this scene still hold?" for bulk teardown.
- Bulk scene teardown must still walk handles, so a scope concept tends to reappear anyway.

### Recommendation

Adopt **Tag/Arena Scopes (Rank 1)**, with a default `scene` scope wired to `SceneManagerLayer`
and a reserved `global` scope for engine/UI assets. This delivers the deterministic scene
cleanup the engine needs while keeping room for shared, long-lived assets — and it degenerates
to the simple scene-scoped model when only the default scope is used. Refcounting can still be
used *internally* for cross-scope dedup without exposing handle bookkeeping to clients.

> Implementation detail (scope handle types, release policy, thread-safety) is **deferred to
> Revision 2**.

---

## 5. Layer Startup Ordering

### 5.1 Constraints (verified against the source)

- `SDLLayer::Create()` does **not** touch the VFS — it only creates the window, GPU device, and
  `Renderer2D`. So SDL can safely initialise **before** the AssetManager.
- Texture→GPU (`LoadTextureFromPhysFS`) needs **both** the GPU device and the VFS, but is called
  **lazily** (`SetBackground`, `Sprite::Load`) — never during any layer's `Create()`.
- `UGEDataLayer::Create()` enumerates `assets/DATA/*.toml` through the VFS. It needs the **VFS**
  but **not** the GPU. It currently loads at **3.0**, before SDL (**4.0**).
- Nothing at orders 1–3 depends on `UGEDataLayer` being early.

Current order: `logging`(1) → `physfs`(2) → `ude-data`(3) → `sdl`(4) → `scene-manager`(4.05) →
`physics`(4.1) → `render3d`(4.5) → `lua`(5) → `rmlui`(6).

### 5.2 Option A — Single unified layer, reordered

Make `AssetManager` one layer that owns both the VFS **and** GPU-aware loading. Because it needs
the device, it must sit **after** `SDLLayer`; `UGEDataLayer` then moves **after** `AssetManager`:

```
logging(1) → sdl(4.0) → asset-manager(4.02) → ude-data(4.03) → scene-manager(4.05) → …
```

**Pros:** one layer, one `ServiceLocator` entry, single mental model; matches the user's
`SDL → AssetManager → DataLayer` intuition.
**Cons:** the VFS now initialises later than today (order ~4 instead of 2); any future early
consumer of the VFS (before SDL) would be blocked. Ties VFS availability to GPU/window creation.

### 5.3 Option B — Two-stage split

Split responsibilities across two layers:

- **`AssetVfs`** (VFS init + mount + raw reads) stays **early** (keep order ~2).
- **`AssetManager`** (typed loading, cache, preload, tracking, GPU device capture) loads
  **after** `SDLLayer`.

```
logging(1) → asset-vfs(2) → ude-data(3) → sdl(4.0) → asset-manager(4.02) → scene-manager(4.05) → …
```

**Pros:** VFS stays available early (no regression for `UGEDataLayer` or any early consumer);
clean separation of "filesystem" from "GPU asset services"; no reorder of existing layers.
**Cons:** two layers/entries; clients must know which to call (raw reads vs. typed loads);
marginally more wiring.

### 5.4 Recommendation

**Adopt Option B (two-stage split).** The findings show the only hard ordering constraint is
that **GPU-aware loading must follow `SDLLayer`**, while the **VFS must precede `UGEDataLayer`**
(order 3, before SDL). Option A satisfies the second only by dragging `UGEDataLayer` later and
pushing VFS init from order 2 to ~4 — a real capability regression for a purely cosmetic
single-layer gain. Option B keeps the early VFS guarantee intact, requires **no reordering of
existing layers**, and still gives the AssetManager the post-SDL position it needs for GPU
uploads. The two layers can present a unified facade to clients (AssetManager delegates raw
reads to AssetVfs) so the developer-facing API still feels like one thing.

> If a future goal explicitly requires collapsing to a single layer, Option A remains viable
> once no consumer needs the VFS before SDL.

---

## 6. Phased Migration Roadmap

Full migration, sequenced so each phase builds and ships independently. (Ownership-model and
API implementation detail land in the phases marked *pending Rev. 2*.)

### Phase 0 — Rename & introduce (no behaviour change)
- Introduce the new layer name(s) per **Option B**: rename `PhysFSLayer` → `AssetVfs`
  (raw VFS), add a new `AssetManager` layer stub after SDL.
- Provide back-compat: keep a `PhysFSLayer` alias / thin shim so existing includes and
  `ServiceLocator::Get<PhysFSLayer>()` compile.
- Update `REGISTER_LAYER` names/orders; adjust the load-order comment in
  [`UGEApplication`](../../source/UGECore/Private/UGEApplication.cpp).

### Phase 1 — Absorb typed loading
- Move `LoadTextureFromPhysFS` logic into `AssetManager::LoadTexture`; capture the GPU device
  from `SDLLayer`.
- Keep `LoadTextureFromPhysFS` as a free-function shim delegating to `AssetManager`.
- Fold shader (`Renderer2D`) and model (`Render3DObjectLayer`, `PhysFSMaterialReader`) reads
  behind typed helpers, still delegating to the raw VFS tier.

### Phase 2 — Cache, preload, tracking (design → *pending Rev. 2* for internals)
- Add the path-keyed cache with dedup, `Preload`/manifest warm-up, and per-asset usage records.
- Wire the **Tag/Arena scope** model (§4): default `scene` scope bound to `SceneManagerLayer`
  load/unload; reserved `global` scope.

### Phase 3 — Migrate client code
- Repoint `Sprite`/`SpriteSheet`, `Renderer2D`, `Render3DObjectLayer`, `PhysFSMaterialReader`,
  `StateAssetsDemoViewModel`, and `UGEDataLayer` onto the new API (scope-aware loads where
  relevant).
- Update `ServiceLocator::Get<…>()` call sites to the new types.
- Update Lua bindings (`UGE.DumpAsset`, plus any new preload/inspection functions).

### Phase 4 — Docs & cleanup
- Update [`AGENTS.md`](../../AGENTS.md) (layer table + VFS references),
  [`AssetSystem.md`](../systems/AssetSystem.md), and cross-links in
  [`SpriteSystem.md`](../systems/SpriteSystem.md).
- Remove the Phase-0 shims/aliases and the old names once all consumers are migrated.

---

## 7. Risks & Open Questions

1. **VFS-before-SDL guarantee.** Option B preserves it; confirm no future feature needs GPU
   assets *before* the window exists.
2. **Preload timing.** GPU uploads require the device — preload manifests can only warm
   GPU-backed assets after `SDLLayer`. CPU-side reads can warm earlier via `AssetVfs`.
3. **Cross-scope dedup policy.** Exact release semantics when an asset is referenced by both
   `global` and `scene` scopes — resolved in Rev. 2.
4. **Back-compat window.** How long to keep the `PhysFSLayer` alias before removal.
5. **Thread-safety.** Whether preloading runs off-thread (interacts with `UGEDataLayer`'s
   existing write-queue seam) — deferred to Rev. 2.

---

## 8. Decisions Locked in This Revision

- **Ownership model:** Tag/Arena Scopes (Rank 1), default `scene` + reserved `global`.
- **Layer topology:** Option B — two-stage split (`AssetVfs` early, `AssetManager` post-SDL),
  presented to clients as a unified facade.
- **Deferred to Revision 2:** concrete API signatures, scope handle/release internals,
  preload threading, and back-compat removal timing.


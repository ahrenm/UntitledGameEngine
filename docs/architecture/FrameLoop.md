# Frame Loop

The game loop lives in `UGEApplication::Run()`. It runs a **30 FPS-capped loop** using
`SDL_GetTicksNS()` / `SDL_DelayNS()`.

Related: [LayerSystem.md](LayerSystem.md) · [Physics.md](../systems/Physics.md) ·
[SceneSystem.md](../systems/SceneSystem.md)

---

## Two-Phase Tick

Each game tick has two phases:

1. **Update phase** — `Update()` is called on each layer in **push order** (input → logic).
2. **Draw phase** — `m_sdlLayer->BeginFrame()` acquires the frame's `SDL_GPU` command buffer +
   swapchain texture and clears it to black, then `Draw(float deltaTime)` is called on each layer
   in **push order** (each records a render pass into the shared command buffer), then
   `m_sdlLayer->EndFrame()` composites the optional profiling text overlay and submits the
   command buffer last.

If execution falls more than one full frame behind, `NextFrame` is reset to avoid catch-up
bursts.

---

## Per-Layer Ordering

Because layers tick in push (load) order, the following composition emerges each frame:

| Load order | Layer | Update phase | Draw phase |
|---|---|---|---|
| 4.0 | `SDLLayer` | polls SDL input, dispatches events | clears swapchain + submits (Begin/End) |
| 4.05 | `SceneManagerLayer` | `Scene::Update()` | `Scene::Draw(dt)` (beneath overlays) |
| 4.1 | `PhysicsLayer` | `b2World_Step` + contacts + state sync | debug AABB overlay only |
| 4.5 | `Render3DObjectLayer` (plugin) | — | 3D viewport composite |
| 5 | `LuaLayer` | runs tick functions | — |
| 6 | `RmlUILayer` | — | composites UI on top |

Net result: scene geometry renders **beneath** any physics debug overlay, which renders
beneath the RmlUi layer. Physics integrates the impulses set by scene logic *this* frame
before anything is drawn.

See [SceneSystem.md](../systems/SceneSystem.md) for how `SceneManagerLayer` drives the scene
within these phases, and [Physics.md](../systems/Physics.md) for the physics Update/Draw split.

## Optional CPU profiling

Set the CMake option `UGE_ENABLE_PROFILING=ON` in the CLion CMake profile and reload/build.
The default is **OFF**. This supplies a private UGECore compilation define; public layer
metadata is available in both configurations and plugins require no profiling define.
When disabled, timing state, extra clock reads, and profiling DataStore publication are
compiled out. The existing frame scheduler's clock reads remain.

When enabled, each completed frame publishes transient values directly into
`UGEDataLayer::Store`, on the main thread. All times are **float milliseconds**. Layer records
use indexed rows in the same order as `UGEApplication::Layers()`:

| Key | Meaning |
|---|---|
| `UGE.Profiling.Layers.<index>.Name` | Logical registered layer/core slot name. |
| `UGE.Profiling.Layers.<index>.FactoryName` | Selected registered provider name. |
| `UGE.Profiling.Layers.<index>.LoadOrder` | Resolved layer ordering value. |
| `UGE.Profiling.Layers.<index>.CurrentUpdateTimeMs` | Most recent completed frame's `Update()` duration. |
| `UGE.Profiling.Layers.<index>.CurrentDrawTimeMs` | Most recent completed frame's `Draw()` duration. |
| `UGE.Profiling.Layers.<index>.MaxUpdateTimeMs` | Largest observed `Update()` duration. |
| `UGE.Profiling.Layers.<index>.MaxDrawTimeMs` | Largest observed `Draw()` duration. |
| `UGE.Profiling.Layers.CurrentFrameTimeMs` | CPU elapsed time from before the first update through `EndFrame()` submission. |
| `UGE.Profiling.Layers.MaxFrameTimeMs` | Largest observed CPU frame duration. |

Additional non-indexed fields use `UGE.Profiling.Layers.Current<Metric>TimeMs` and
`UGE.Profiling.Layers.Max<Metric>TimeMs`:

| Metric | CPU elapsed interval |
|---|---|
| `LayerUpdates` | Sum of the current frame's layer `Update()` durations. |
| `LayerDraws` | Sum of the current frame's layer `Draw()` durations. |
| `FrameSetup` | Complete `SDLLayer::BeginFrame()`, including early-return cleanup. |
| `SwapchainWait` | Only `SDL_WaitAndAcquireGPUSwapchainTexture()`, nested inside setup. |
| `ProfilingOverlay` | Overlay formatting, software rasterization, upload and draw encoding; cached frames measure only the cached-texture draw path. Zero while hidden. |
| `GPUSubmission` | Only the final `SDL_SubmitGPUCommandBuffer()` call, including blocking. |
| `Unattributed` | Frame time remaining after the non-overlapping components below. |

```text
Frame = LayerUpdates + LayerDraws + FrameSetup
      + ProfilingOverlay + GPUSubmission + Unattributed
```

`SwapchainWait` is part of `FrameSetup`; never add it again. Accounting is computed from
integer nanoseconds before conversion to float milliseconds, so displayed values may differ
by rounding. The remainder includes timer/loop overhead and other unassigned bookkeeping.
Each maximum is an independent peak; the equation applies to current values, not the maxima.

Indexing starts at zero. Names remain opaque strings (including plugin names containing
dots), rather than becoming parts of the key path. `Store.RowsView("UGE.Profiling.Layers")`
enumerates the layer rows; the non-indexed frame totals are ignored by `RowsView`.

Values start at zero when `Run()` begins. The DataLayer owns the maxima: each publication
compares current timings against the stored maximum values, without private maximum copies.
Maxima accumulate until reset or until a new capture starts. In profiling builds, the SDL
layer registers `UGE.Profiling.ResetStats()` in Lua. It immediately sets all layer update/draw,
phase, aggregate and frame maxima to `0.0` in one batch, leaving current timings, labels, and visibility
unchanged. The next completed frame accumulates fresh maxima, including the frame in which
a reset was requested during update. Re-entering `Run()` starts a new capture. Data is
runtime-only and excluded from normal saves. Profiling builds also show an SDL text overlay;
there is no per-frame text/file logging.

Layer durations measure elapsed CPU time inclusively, including any work invoked by that
layer (such as event callbacks inside SDL update). They are not GPU execution timings.
Frame starts immediately before the layer update pass and ends at the timestamp immediately
after GPU submission, before SDL's post-submission handle cleanup. For minimized or failed
acquisition frames with no submission, capture ends when the SDL EndFrame path returns;
setup (including any failed acquisition wait) and CPU layer work are still reported, and
overlay/submission are zero. Frame-cap sleep and profiler publication/subscriber
work are excluded. This is active frame cost, not the capped frame interval or an FPS value;
the game's existing `deltaTime` and 30 FPS scheduling remain unchanged.

### SDL debug overlay

Profiling builds bind the transient integer `UGE.Profiling.bShowLayerStats` to a local SDL
layer member using `DATA_BIND`. It defaults to `0` (hidden); `1` shows the panel. An unconsumed
F11 key-down toggles the stored value through standard layer event dispatch; key repeats do
not toggle it. Direct DataLayer writes update the same local member via its subscription.
The switch and F11 handling are compiled out when profiling is disabled. Capture continues
while the display is hidden.

When the local display switch is enabled, `SDLLayer::EndFrame()` reads the most recently completed snapshot
from the DataLayer and draws a compact panel at the top-left, after all layer draws and just
before command-buffer submission. It shows current/max frame milliseconds, the complete
accounting breakdown (with wait indented inside setup), and each layer's current/max update
and draw milliseconds. Its label explicitly identifies CPU elapsed time including blocking,
separate from GPU execution time and the interval between frames. Overrides include their selected provider label;
long labels are abbreviated to keep columns aligned. The first frame starts with the seeded
zero values. Formatting, rasterization and texture upload refresh at most every 125 ms (8 Hz).
Each refresh reads the latest completed snapshot; intervening frames reuse the sampled GPU
texture and only encode its draw. Capture/publication still occur every frame, including
when the panel is hidden. Reset maxima appear on the next scheduled display refresh.

White SDL built-in debug-font text is composited over a translucent dark backing. The panel
uses swapchain pixel coordinates, independent of the world camera and letterboxing, and
scales down to fit smaller windows. No RmlUi document, font asset, or extra dependency is
required. Software surface, font renderer, sampled GPU texture and upload buffer are reused
while panel dimensions remain unchanged. The display is skipped for inactive/minimized
frames and if profiling data is unavailable. A display failure is logged once and disables
the panel without stopping capture or gameplay.

Overlay rasterization, upload and draw encoding are included in total frame CPU time because
they happen inside `EndFrame()`. They are outside the per-layer `SDLLayer::Draw()` measurement.
Profiling-disabled builds allocate no overlay resources. The SDL layer retains only a null
owning pointer so its public class layout stays consistent across engine/plugin builds.

Publication occurs after submission using `DataStore::SetBatch`. All current timings and
maxima are committed on the main thread before any exact-key or prefix subscriber is
notified, so every subscriber can inspect the coherent completed-frame snapshot.
`CurrentFrameTimeMs` remains the final notification for compatibility. This is main-thread
batch visibility, not concurrent-reader thread safety; callbacks may themselves make later
writes. Layer code in the following frame reads the most recently completed frame's measurements.

The opt-in console checks run with `& tests/profiling/run.ps1`. They compile the actual main
loop with profiling enabled and disabled, verify LayerEntry ownership without profiling, and
use a deterministic clock to test measurements, nested wait accounting, maxima, coherent
publication/reset, precise submission boundaries and idle/publication exclusion. These test targets are excluded from normal builds.
Add `-Overlay` to the script to run an optional GPU smoke test: it exercises the actual SDL
setup/wait/overlay/submission boundaries, 8 Hz texture reuse and window resize/letterboxing, and saves a composed
preview to `cmake-build-debug/profiling-tests/profiling-overlay.png`.


# Architecture

How the engine and the Editor are put together. The rules to follow when changing them are in
[`AGENTS.md`](https://github.com/gilmar-sales/Frigga/blob/main/AGENTS.md).

## Build and engine

**CMake layout.** The root `CMakeLists.txt` only wires things together: options
(`cmake/FriggaOptions.cmake`), toolchain flags (`FriggaToolchain`), FetchContent pins + the
`Frigga::Deps` interface (`FriggaDependencies`), SDK packing (`PackFriggaSdk`, `FriggaSdkBinaries`)
and install/CPack (`FriggaPackaging`). Each target lives in its own `CMakeLists.txt`:
`src/Frigga`, `src/Editor`, `test`, `bench`.

**Build targets.** `Frigga` (shared engine lib from `src/Frigga` + `include/Frigga`:
`Frigga.dll` + `libFrigga.dll.a` on Windows, `libFrigga.so` elsewhere; alias `Frigga::Frigga`, legacy
`frigga::frigga`), `FriggaEditorServices` (alias `Frigga::EditorServices`: the headless editor
code in `src/Editor/{Project,Publish,Paths,Preferences,Diagnostics,Assets,History,AnimGraph,Audio,Shading}` — no ImGui, unit-tested) and `Editor`
(the rest of `src/Editor`). Frigga, Freyr, Freya, Skirnir, ImGui and SDL3 are all shared
libraries, so each one's process-global state (ECS registries, `GImGui`, DI type registry, ...)
exists once for the Editor, the game host and every gameplay module. Never link their static
archives into a consumer. Freyr is built with `FREYR_BUILD_SHARED` (`FR_API`); ImGui is
forced shared in `cmake/FriggaDependencies.cmake`; simdjson stays static (MinGW would re-export `std::`
symbols from a shared build). `Frigga.dll` is compiled hidden-by-default and exports only what
carries `FRI_API` (`include/Frigga/Export.hpp`): every class/struct and every out-of-line free
function or global declared in `include/Frigga` needs it (inline/template-only code does not, and
`static constexpr` members of exported classes must be defined in a `.cpp`). A missing annotation
shows up as `undefined reference` in a *consumer* (a gameplay module, the game host) while the
Editor and the tests still link, because they only use part of the API. The Editor/game exe export
nothing; modules import `Frigga.dll` and the sibling DLLs directly.

**Engine modules.** `cmake/FriggaModules.cmake` splits `Frigga` into PascalCase `OBJECT` libraries
(`FriggaBase`, `FriggaAsset`, `FriggaScene`, `FriggaECS`, `FriggaPhysics`, `FriggaNavigation`,
`FriggaAudio`, `FriggaInput`, `FriggaModule`, `FriggaGui`, `FriggaCore`; aliases `Frigga::Base`, ...) that are all
linked into the single `Frigga.dll` the SDK ships. They are deliberately not linked to each
other: ECS/Scene/Asset/Animation/Audio are mutually dependent, so a static-library graph between
them would be cyclic. New source files go in the matching `src/Frigga/<Dir>` (globbed per module);
a new directory needs a `frigga_add_module(...)` line in `src/Frigga/CMakeLists.txt`.

**Build-time hygiene.** Header fan-out, not linking, dominates incremental builds. The engine PCH
(`src/Frigga/pch.hpp`, `PRIVATE`) is std-only; ImGui lives only in `src/Editor/pch.hpp`. Consumers
get `Macro.hpp` via a forced include (same contract as `FriggaSdk.cmake`). Headers that only hold
`skr::Arc<T>` or take `const T &` use `Asset/AssetFwd.hpp` / `Physics/PhysicsFwd.hpp` instead of
`AssetRegistry.hpp` / `IPhysicsWorld.hpp`; the `.cpp` includes the full header, and so must any
place that registers the type with Skirnir DI (it needs the complete type). Don't add heavy
includes (`Freya.hpp`, `Freya/Asset/*` without `Freya/Config.hpp` first) to widely included headers.

**Application bootstrap.** `FriggaExtension` (`src/Frigga/Frigga.cpp`) is a Skirnir extension
that registers all built-in ECS components with Freyr, defines the pipelines, configures Freya,
and registers engine services as DI singletons (`Scene`, `AssetRegistry`, `IPhysicsWorld` →
`JoltPhysicsWorld`, `IAudioEngine` → `MiniaudioEngine`, `Input`, `GameplayModuleHost`, …).
Systems and gameplay code obtain these by constructor injection.

**Pipelines** (names in `include/Frigga/ECS/EcsLayout.hpp`; user layout persisted in a
project's `ecs.json`):
- `Simulation` — 60 Hz fixed rate, Play mode only (physics).
- `Main` — display rate, Play mode only (new gameplay systems by default, physics interpolation, audio, camera modules).
- `Render` — always ticks, last. Holds `AnimationSystem` so Edit mode can preview clips.
Engine systems live in `src/Frigga/ECS/Systems/`; heavy systems iterate with `ForEachChunkAsync`
and must keep GPU uploads thread-safe (e.g. `EnsureSkeletonResident`).

## Subsystems

**Audio.** `AudioController` calls only queue commands (any thread); `AudioSystem` applies them on
the main thread and is the only gameplay code syncing `IAudioEngine`. Files: event banks
(`Resources/Audio/Banks/*.audiobank.json`, a composition tree per event) and one mixer
(`Resources/Audio/mixer.audiomixer.json`: buses, effects, sends, ducking, snapshots, parameters).
`AudioEventEvaluator` decides what plays and `Audio/Dsp` holds the effects; neither knows miniaudio,
which stays inside `src/Frigga/Audio/Engine`. The audio thread must not allocate, lock or log:
graph changes reach it through `GraphQueue`. The engine never waits for the sound server:
`DeviceLink` opens and closes devices on their own threads, and without a device `Update` advances
the mix silently, so keep calling it (the Editor does in Edit mode). Tests mix offline. The Editor
generates `include/AudioEvents.hpp` with event and bus constants. See [Audio](gameplay/audio.md) (usage, in
Portuguese).

**Scene switching.** `SceneLoader` (`include/Frigga/Scene/SceneLoader.hpp`) switches scenes during
Play. Loading has three steps (`src/Frigga/Scene/Serialization/SceneBlueprint.hpp`): `ParseScene`
(any thread), `Build` (main thread, may fail, leaves the entities alone) and `Instantiate` (cannot
fail). Models and textures load through `AssetImport`: only its `Run` may leave the main thread,
and it must not touch the `AssetRegistry`; it also
uploads to the GPU, which needs Freya's thread-safe `MeshPool`. Mesh collider hulls are cooked
ahead by the loader (`src/Frigga/Physics/ColliderCooking.hpp`). `AbstractApplication::Update` drives both the loader and
`FrameDispatcher` before each frame. See [Switching scenes](gameplay/scene-loading.md).
The Editor opens scenes outside Play with `SceneLoader::Open` and shows a progress dialog
(`ProjectSession::RequestOpenScene`); callers that need the scene on return, such as MCP, use the
blocking `ProjectSession::OpenSceneFile`.
Terrain chunk meshes are built by the renderer under a per-frame budget
(`TerrainDrawCache`); `AbstractApplication` reports it to the loader, which shows it as the
`Building` phase. A switch builds them before the swap (`SceneLoader::TerrainPreparer`) and the
draw cache adopts them, matched by `TerrainData::Revision`.

**Registry handles.** `AssetRegistry::Acquire*` loads once and returns an eight-byte
`RegistryHandle<T>`; `Resolve` borrows the entry without copying it (the `Load*` calls still
return copies). Handles expire on `ClearCatalog` and `SetResourcesRoot`, and a root change drops
the loaded assets. Don't keep resolved pointers across catalog mutations or serialize handles.
The Editor goes from `AssetHandle` to these through `AssetDatabase::Acquire*`.

**Editor assets.** `src/Editor/Assets` belongs to the headless editor services.
`AssetDatabase` indexes project files independently of the runtime catalog. `Ui/AssetLibrary`
shares thumbnails, picker state and selection across panels. The database owns the records
for files, materials and primitives. Keep an eight-byte, editor-local `AssetHandle` in folders,
search results and drag payloads. Resolve it before use and discard borrowed references before
the next catalog change. A removed slot changes generation. An editor move calls `NotifyMove`
before rescanning to keep the same handle. Never serialize handles.
Resources → Rename / Move (F2)
goes through `ProjectSession` to save and reload the open scene. `AssetMove` keeps backups
in `.frigga-move` until the file, animation sidecars, manifest and saved references have
all moved. `AssetReferences` supplies the same path matching for Find References and moves.
C++ path literals are reported for manual review.

**Gameplay modules.** User projects are built against a self-contained SDK
(`include/` + dep headers + `cmake/FriggaSdk.cmake`, packed into `build/Sdk` by
`cmake/PackFriggaSdk.cmake`). Modules register via `FRI_MODULE` (`include/Frigga/Module/FriModule.hpp`)
with fluent `.Component<T>()`, `.System<T>()`, `.Singleton<T>()`; components without a custom
inspector draw callback get a reflection-based inspector (`UserComponentReflection.hpp`, C++26
reflection). `GameplayModuleHost` loads/unloads modules (hot reload) and `FriModuleRuntime`
records detach ops. SDK ABI version is `FRIGGA_SDK_ABI_VERSION`; bump it on ABI breaks.
The host refuses a module whose C interface (`FRIGGA_MODULE_ABI_VERSION`) or SDK ABI differs from
the Editor's, so rebuild modules after either changes.
`src/Runtime` is retained as the game-host template and copied into `Sdk/Runtime` by
`cmake/PackFriggaSdk.cmake`; "Publish Game" compiles those sources into the project's own executable.
Keep the runtime sources self-contained.

**Publish.** `src/Editor/Publish/PublishPipeline` runs the staged pipeline (Validate → Configure →
Build → Install → Cook → Stage → Finalize) behind an injectable `IProcessRunner`; staging sits next to
the destination and is swapped in atomically, and a `frigga-release.json` (file sizes + hashes,
stage timings) is written. The profile picks the SDK flavor (`FRIGGA_SDK_FLAVOR`): `shipping`
links `Sdk/lib/shipping` (Release, `FRIGGA_PROFILING=OFF`), built on demand by the
`FriggaSdkShipping` target and rejected when `engine.stamp` differs from the SDK's. `ProjectSession::PublishGame` is a thin async adapter; headless:
`Editor --publish <project> --out <dir> [--profile development|shipping] [--clean]`. Tests:
`test/Editor/PublishPipelineSpec.cpp`.

## Editor

**Editor.** Layout of `src/Editor`: `App/` (entry point, `EditorApplication`, layers, window/dock
layout, `ProjectSession`, publish CLI), `Viewport/`, `Theme/` (theme, `UiScale`, icon font),
`Selection/`, `Panels/`, `Ui/` (shared widgets), `Workflows/`, `Mcp/`, plus the headless
`FriggaEditorServices` directories. Headless directories must not include UI code.
`EditorApplication` → layer stack (`HomeLayer` for project selection, `MainLayer`
once a project is open). UI is organized into **Workflows** (`src/Editor/Workflows`: Gameplay,
ECS, Animation, Audio, Shading), each with its own dock layout and panels (`src/Editor/Panels`).
Edit vs Play: entering Play snapshots transforms and enables Simulation/Main; Stop restores.

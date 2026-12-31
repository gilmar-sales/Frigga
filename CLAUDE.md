# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Frigga is a personal C++26 game engine + ImGui editor built on the author's own libraries:
**Freyr** (ECS, namespace `fr`), **Freya** (Vulkan renderer/windowing/UI, namespace `fra`),
**Skirnir** (DI / application builder, namespace `skr`), plus Jolt Physics and miniaudio.
Frigga's own namespace is `fg` (via the `FRIGGA_NAMESPACE` macro in `include/Frigga/Macro.hpp`).
All deps come from FetchContent; pinned tags live in `cmake/FriggaDependencies.cmake` (the README's
version list can lag behind it — trust CMake).

## Build & test

Requires CMake ≥ 3.29, a C++26 compiler with reflection (**GCC 16+** or Clang 22+), and the
Vulkan SDK with `glslc` on `PATH`. The local Windows tree in `build/` is configured with MinGW
GCC (`C:/mingw64/bin/g++.exe`), Ninja, Debug.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # first configure is slow (FetchContent + shaders)
cmake --build build                                      # targets: Frigga, Editor, FriggaTests
cmake --build build --target FriggaTests
ctest --test-dir build --output-on-failure
ctest --test-dir build -R SceneSerializer --output-on-failure   # single test / suite (gtest_discover_tests)
build/FriggaTests --gtest_filter='PrefabSpec.*'                # or run the binary directly
```

- Tests are GoogleTest `*Spec.cpp` files globbed from `test/`, laid out like the sources:
  `test/Engine/<Module>/`, `test/Editor/`, `test/Runtime/`; helpers in `test/Support/`.
  Editor specs link `Frigga::EditorServices` instead of compiling Editor sources.
  Fixtures: `test/fixtures` (`FRIGGA_TEST_FIXTURES_DIR`). Tests run with the build dir as working
  directory.
- Options: `FRIGGA_BUILD_TESTS` (default ON), `FRIGGA_ENABLE_SANITIZERS`, `FRIGGA_ENABLE_COVERAGE`,
  `FRIGGA_BUILD_BENCHMARKS` (target `FriggaBenchmarks`, source in `bench/`).
- Run `Editor` **from the build directory**: CMake copies `src/Editor/Resources` to
  `build/Resources` (engine pack: fonts, shaders, bundled modules, `ProjectTemplate/`).
- Formatting: `.clang-format` (Microsoft base, 4-space, 100 cols, `SpaceBeforeParens: Never`,
  namespace contents indented). `.clang-tidy` is present.
- MCP bridge (Python): `tools/frigga-mcp/server.py`, tests in `tools/frigga-mcp/test_server.py`.
- Docs MCP (Python): `tools/docs-mcp/server.py`, tests in `tools/docs-mcp/test_docs.py`. It reads
  Freyr/Freya/Skirnir `docs/*.md` from GitHub at the pinned ref — no Editor, no configured build —
  reusing `tools/frigga-mcp/transports.py` (keep the directories siblings, also under `Sdk/tools/`).
  See `docs/mcp-docs.md`.
- Commits follow Conventional Commits with scopes, e.g. `perf(render+anim): ...`, `fix(game-ui): ...`.

## Architecture

**CMake layout.** The root `CMakeLists.txt` only wires things together: options
(`cmake/FriggaOptions.cmake`), toolchain flags (`FriggaToolchain`), FetchContent pins + the
`Frigga::Deps` interface (`FriggaDependencies`), SDK packing (`PackFriggaSdk`, `FriggaSdkBinaries`)
and install/CPack (`FriggaPackaging`). Each target lives in its own `CMakeLists.txt`:
`src/Frigga`, `src/Editor`, `test`, `bench`.

**Build targets.** `Frigga` (shared engine lib from `src/Frigga` + `include/Frigga`:
`Frigga.dll` + `libFrigga.dll.a` on Windows, `libFrigga.so` elsewhere; alias `Frigga::Frigga`, legacy
`frigga::frigga`), `FriggaEditorServices` (alias `Frigga::EditorServices`: the headless editor
code in `src/Editor/{Project,Publish,Paths,Preferences,Diagnostics}` — no ImGui, unit-tested) and `Editor`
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
(`FriggaBase`, `FriggaAsset`, `FriggaScene`, `FriggaECS`, `FriggaPhysics`, `FriggaAudio`,
`FriggaInput`, `FriggaModule`, `FriggaGui`, `FriggaCore`; aliases `Frigga::Base`, ...) that are all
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

**Controller vs. system split.** Gameplay-facing APIs like `AudioController` /
`AnimationController` only set component intents; the corresponding system is the sole owner
of the backend (e.g. `AudioSystem` is the only code syncing `IAudioEngine`). Keep that
ownership boundary.

**Audio.** `AudioController` calls only queue commands (any thread); `AudioSystem` applies them on
the main thread and is the only gameplay code syncing `IAudioEngine`. Files: event banks
(`Resources/Audio/Banks/*.audiobank.json`, a composition tree per event) and one mixer
(`Resources/Audio/mixer.audiomixer.json`: buses, effects, sends, ducking, snapshots, parameters).
`AudioEventEvaluator` decides what plays and `Audio/Dsp` holds the effects; neither knows miniaudio,
which stays inside `src/Frigga/Audio/Engine`. The audio thread must not allocate, lock or log:
graph changes reach it through `GraphQueue`. The engine never waits for the sound server:
`DeviceLink` opens and closes devices on their own threads, and without a device `Update` advances
the mix silently, so keep calling it (the Editor does in Edit mode). Tests mix offline. The Editor
generates `include/AudioEvents.hpp` with event and bus constants. See `docs/audio.md` (usage, in
Portuguese) and `docs/audio-plan.md` (design).

**Scene switching.** `SceneLoader` (`include/Frigga/Scene/SceneLoader.hpp`) switches scenes during
Play. Loading has three steps (`src/Frigga/Scene/Serialization/SceneBlueprint.hpp`): `ParseScene`
(any thread), `Build` (main thread, may fail, leaves the entities alone) and `Instantiate` (cannot
fail). Models and textures load through `AssetImport`: only its `Run` may leave the main thread,
and it must not touch the `AssetRegistry`; it also
uploads to the GPU, which needs Freya's thread-safe `MeshPool`. Mesh collider hulls are cooked
ahead by the loader (`src/Frigga/Physics/ColliderCooking.hpp`). `AbstractApplication::Update` drives both the loader and
`FrameDispatcher` before each frame. See `docs/scene-loading.md`.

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

**Versioned formats.** `frigga.project` and scene/prefab JSON versions are in
`include/Frigga/Serialization/FormatVersions.hpp`; format changes need a version bump plus a
migration path (Editor "File → Migrate Project Files") and serializer tests.

**Editor.** Layout of `src/Editor`: `App/` (entry point, `EditorApplication`, layers, window/dock
layout, `ProjectSession`, publish CLI), `Viewport/`, `Theme/` (theme, `UiScale`, icon font),
`Selection/`, `Panels/`, `Ui/` (shared widgets), `Workflows/`, `Mcp/`, plus the headless
`FriggaEditorServices` directories. Headless directories must not include UI code.
`EditorApplication` → layer stack (`HomeLayer` for project selection, `MainLayer`
once a project is open). UI is organized into **Workflows** (`src/Editor/Workflows`: Gameplay,
ECS, Animation, Audio, Shading), each with its own dock layout and panels (`src/Editor/Panels`).
Edit vs Play: entering Play snapshots transforms and enables Simulation/Main; Stop restores.
The Editor also hosts a local MCP service (`src/Editor/Mcp`) reached through the Python stdio
bridge in `tools/frigga-mcp` (configured in `.mcp.json` for Cursor/Claude and in
`opencode.json` for OpenCode; tools are the `mcp__frigga-editor__*`
set). The Editor must be running for those tools to work. See `docs/mcp-editor.md`.

`.mcp.json` / `opencode.json` also start `tools/docs-mcp`, a second stdio server that needs neither the Editor nor a
local checkout: it lists and reads the dependency documentation on GitHub at the ref resolved from
`FRIGGA_SDK_DEPS` (SDK config) → `GIT_TAG` → `main`, caching tree listings per ref and blobs by
SHA. Its tools are the `docs.*` set (`docs.catalog`, `docs.search`, `docs.read`, `docs.refresh`),
each hit carrying a `lib@ref:path:line` citation. See `docs/mcp-docs.md`.

### Editor design system and icons

The Editor UI follows IBM Carbon, with Carbon icons in a generated font (`ICON_FG_*`). Before
adding UI components or icons, read "Design system: IBM Carbon" and "Icons" in
`src/Editor/AGENTS.md`: it says how to consult the Carbon docs and how to add an icon.

### Editor UI scale rule (from `src/Editor/AGENTS.md`)

Never set `ImGuiIO::FontGlobalScale` directly — use `EditorUiScale::Sync(window->GetScale())`
from `src/Editor/Theme/UiScale.hpp` (called every frame in `EditorApplication::Update`). Use
`EditorUiScale::S` / `V` for layout spacing in Home/dialogs. Viewport render-target pixel
scaling is separate (`ViewportDpi.hpp`) and must not be mixed with font scale.

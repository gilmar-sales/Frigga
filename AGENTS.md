# AGENTS.md

Frigga is a personal C++26 game engine + ImGui editor built on the author's own libraries:
**Freyr** (ECS, namespace `fr`), **Freya** (Vulkan renderer/windowing/UI, `fra`) and **Skirnir**
(DI / application builder, `skr`), plus Jolt Physics and miniaudio. Frigga's namespace is `fg`
(the `FRIGGA_NAMESPACE` macro in `include/Frigga/Macro.hpp`).

## Read first, by task

| Touching | Read |
| --- | --- |
| Editor UI, icons, DPI | `src/Editor/AGENTS.md` |
| CMake, targets, modules, bootstrap, SDK, publish | `docs/architecture.md` |
| Audio, scene loading, asset handles, Editor assets | `docs/architecture.md` and the matching page in `docs/{gameplay,rendering,editor}/` |

## Build and test

Needs CMake ≥ 3.29, C++26 **with reflection** (GCC 16+) and the Vulkan SDK with
`glslc` on `PATH`. Dependencies come from FetchContent, pinned in
`cmake/FriggaDependencies.cmake`.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # only if not configured yet
cmake --build build                    # targets: Frigga, Editor, FriggaTests
ctest --test-dir build --output-on-failure
ctest --test-dir build -R SceneSerializer --output-on-failure   # one suite
build/FriggaTests --gtest_filter='PrefabSpec.*'                # one test (.exe on Windows)
python3 tools/frigga-mcp/test_server.py                        # MCP bridge tests
python3 tools/docs-mcp/test_docs.py                            # docs MCP tests
```

- **Build only in `build/`.** Another build directory (`build-foo/`, `/tmp/...`, a worktree build)
  recompiles every dependency and takes many GB. The one exception is
  `--target FriggaSdkShipping`, which keeps its own tree in `build/shipping`.
- **`build/` is shared with the IDE.** Before configuring, building or testing, check for a
  competing build: `pgrep -a 'ninja|cmake'` (Windows: `Get-Process -Name ninja,cmake`). If one is
  running, wait and check again every ~15 s, up to ~10 min. Never kill it.
- Build **all** targets before `ctest`: `RuntimeSmoke*` needs the shaders and SDK artifacts.
- `src/Editor/Resources` is copied to `build/Resources` at **configure** time, so a new resource
  file needs a re-configure. Run `Editor` from the build directory.
- Tests are GoogleTest `test/**/*Spec.cpp`, globbed automatically, laid out like the sources
  (`test/Engine/<Module>/`, `test/Editor/`, `test/Runtime/`), with helpers in `test/Support/`.
  They run from the build directory; fixtures are in `test/fixtures`
  (`FRIGGA_TEST_FIXTURES_DIR`). Editor specs link `Frigga::EditorServices`.
- Options are in `cmake/FriggaOptions.cmake`; benchmarks are in `bench/`
  (`FRIGGA_BUILD_BENCHMARKS`).

## Before you finish

1. A behaviour change comes with a spec; a bug fix comes with one that failed before it.
2. The build and the relevant tests pass. If you could not run them, say so.
3. Changed C++ is formatted with `clang-format` (`.clang-format`). CI does not check it.
4. Docs and this file still match the code.

Commit only when asked, using Conventional Commits with scopes (`perf(render+anim): ...`).

## Rules

**Public API and ABI**
- `Frigga.dll` is hidden by default. Every class, struct and out-of-line free function or global
  declared in `include/Frigga` needs `FRI_API` (`include/Frigga/Export.hpp`). A missing one only
  fails in consumers (gameplay modules, game host), not in the Editor or the tests.
- Never link Freyr, Freya, Skirnir, ImGui or SDL3 statically into a Frigga consumer.
- On an ABI break bump all three: `FRIGGA_SDK_ABI_VERSION` (root `CMakeLists.txt`),
  `FRIGGA_SDK_EXPECTED_ABI_VERSION` (`cmake/FriggaSdk.cmake`) and `FormatVersion::SdkAbi`
  (`include/Frigga/Serialization/FormatVersions.hpp`).

**Persisted formats**
- A format change needs a version bump (`FormatVersions.hpp`, `FormatVersionProject.hpp`), a
  migration path (Editor **File → Migrate Project Files**) and serializer tests.

**Serialization**
- Keep implementations in separate `.cpp` files to limit template instantiation.
- Nested object graphs (scene and prefab documents) are serialized field by field with the simdjson
  reader and builder, keeping validation, optional-field defaults and migrations.
- Flat structs (strings, scalar optionals and scalar collections included) may use reflection.

**Ownership**
- Shared: `skr::Arc<T>` with `skr::MakeArc<T>`; non-owning back-reference: `skr::WeakArc<T>`.
- Exclusive: `std::unique_ptr` or a value.
- Add no new `std::shared_ptr`. Older uses remain; leave them unless the task is to migrate them.

**Design boundaries**
- Controllers (`AudioController`, `AnimationController`) only set intents or queue commands; the
  matching **system** is the sole owner of the backend (`AudioSystem` ↔ `IAudioEngine`).
- The audio thread must not allocate, lock or log.
- Headless Editor code (the `_editor_service_dirs` list in `src/Editor/CMakeLists.txt`) includes no
  UI code.
- Runtime asset and Editor asset handles are never serialized.

**Build cost**
- Header fan-out dominates incremental builds. In widely included headers use
  `Asset/AssetFwd.hpp` / `Physics/PhysicsFwd.hpp` instead of the full headers, and do not add heavy
  includes such as `Freya.hpp`.
- A new `src/Frigga/<Dir>` needs a `frigga_add_module(...)` line in `src/Frigga/CMakeLists.txt`.

## Layout

```plain
include/Frigga/    Public engine headers (also the gameplay SDK API)
src/Frigga/        Engine implementation, built as one shared library
src/Editor/        Headless services (FriggaEditorServices) and the ImGui Editor
src/Runtime/       Game-host template packed into the SDK; keep it self-contained
test/  bench/      Specs and benchmarks
tools/             MCP bridges, VS Code extension, icon generator
cmake/             Dependencies, options, SDK packing, install
```

ECS pipelines (`include/Frigga/ECS/EcsLayout.hpp`, persisted in a project's `ecs.json`):
`Simulation` (60 Hz, Play only), `Main` (display rate, Play only), `Render` (always ticks, last).
`FriggaExtension` (`src/Frigga/Frigga.cpp`) registers components, pipelines and DI services;
systems take them by constructor injection.

## CI

`.github/workflows/`: `ci.yml` (push to `main`, Linux and Windows), `pr.yml` (adds sanitizers,
coverage and benchmarks), `release.yml` and `docs.yml` (Zensical site from `docs/`).

## Tools

- `.mcp.json` and `opencode.json` start two stdio servers. `frigga-editor`
  (`tools/frigga-mcp`) needs the **Editor running**: `docs/editor/mcp-editor.md`. The docs server
  (`tools/docs-mcp`) reads Freyr/Freya/Skirnir docs at the pinned ref from GitHub; prefer it over
  guessing their APIs: `docs/editor/mcp-docs.md`. Keep the two directories siblings.
- `tools/vscode-frigga` is a pnpm project: `pnpm compile`, `pnpm package`.

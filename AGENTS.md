# AGENTS.md

Personal C++26 game engine + ImGui editor. Deeper architecture narrative: `CLAUDE.md`.
When touching Editor UI, also read `src/Editor/AGENTS.md` (Carbon design system, icons, font/DPI scale rules).

## Toolchain

- CMake ≥ 3.29, C++26 **with reflection** (GCC 16+ or Clang 22+), Vulkan SDK with `glslc` on PATH.
- `build/` is already configured on this machine: MinGW `C:/mingw64/bin/g++.exe`, Ninja, Debug.
  Reuse it — first configure is slow (FetchContent pulls Freyr/Freya/ImGui/Jolt/… + shader compile).
- All deps come from FetchContent; pinned tags live in `cmake/FriggaDependencies.cmake`.
  README's dep/format version lists lag — trust CMake and
  `include/Frigga/Serialization/FormatVersions.hpp`.

## Build / test / verify

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # only if not configured yet
cmake --build build                    # targets: Frigga, Editor, FriggaTests
ctest --test-dir build --output-on-failure
ctest --test-dir build -R SceneSerializer --output-on-failure   # one suite
build/FriggaTests --gtest_filter='PrefabSpec.*'                # one test (.exe on Windows)
python3 tools/frigga-mcp/test_server.py                         # MCP bridge tests (stdlib unittest)
python3 tools/docs-mcp/test_docs.py                            # docs MCP tests (stdlib, mocked network)
```

- Before `ctest`, build **all** targets, not just `FriggaTests`: `RuntimeSmoke*` asserts that
  `Resources/**/*.spv` and SDK artifacts exist in the build dir.
- **Always build in `build/`. Never create another build directory** (`build-foo/`, `/tmp/...`, a
  worktree with its own build): each one recompiles every dependency and takes many GB of disk. This
  holds even while the user is building or running the Editor from `build/`: wait for a competing
  build to finish (next item) instead of configuring elsewhere. On Linux, check with
  `pgrep -a 'ninja|cmake'`.
  The one exception is `--target FriggaSdkShipping`, which keeps its own tree in `build/shipping`
  (the published games' engine, without profiling).
- `build/` is shared with CLion, which configures/builds in that same directory. **Before any
  `cmake` configure or `cmake --build` (and ideally before `ctest`), check for a competing
  build:** `Get-Process -Name ninja,cmake -ErrorAction SilentlyContinue`. If anything is
  listed, CLion (or another agent) owns `build/` — wait and re-check every ~15s (up to
  ~10 min) instead of building. Concurrent writers fail with
  `ninja: error: failed recompaction: Permission denied` or `FetchContent ... populate failed`
  during `--regenerate-during-build`. Never retry in a tight loop and never kill CLion's
  processes.
- Tests run with the build dir as CWD; fixtures come from `test/fixtures` (`FRIGGA_TEST_FIXTURES_DIR`).
- New tests: `*Spec.cpp` files are picked up automatically via `file(GLOB_RECURSE ...
  CONFIGURE_DEPENDS)` in `test/CMakeLists.txt` — put them under `test/Engine/<Module>/`,
  `test/Editor/` or `test/Runtime/`; shared helpers go in `test/Support/`
  (`Support/PrefabModuleProbe.cpp` is not a spec: it builds as its own shared lib).
- Format with `clang-format` (`.clang-format`: Microsoft base, 4-space, 100 cols,
  `SpaceBeforeParens: Never`, namespace contents indented). `.clang-tidy` exists, but CI runs neither
  formatter nor tidy — keep changes formatted yourself.
- CI, one workflow per trigger in `.github/workflows/`, sharing the composite actions in
  `.github/actions/`: `ci.yml` (push to `main`: Release build + ctest on Linux gcc-16 and Windows
  MinGW gcc 16.2; ignores `*.md` and `docs/**`), `pr.yml` (the same, plus sanitizers, coverage and
  benchmarks) and `release.yml` (adds the `FriggaSdkShipping` flavor and attaches the assets). All
  three can be run by hand.
- Commits: Conventional Commits with scopes (`perf(render+anim): ...`, `fix(game-ui): ...`).

## CMake gotchas

- Source globs use `CONFIGURE_DEPENDS`, so new `.cpp/.hpp` files are picked up by the next build.
  Code under `src/Editor/{Project,Publish,Paths,Preferences}` goes into `FriggaEditorServices`
  (headless, no ImGui); everything else in `src/Editor` into the `Editor` executable.
- `src/Editor/Resources` is copied into `build/Resources` at **configure** time (`file(COPY)`), so new
  resource files also need a re-configure. Run `Editor` from the build directory so
  `./Resources` resolves.
- Gameplay modules import `Frigga.dll` (libFrigga.so) and its sibling DLLs (Freyr, Freya, Skirnir,
  ImGui, SDL3); the Editor and game exe export nothing. Public APIs carry the library's
  macro: `FR_API` (Freyr), `FRA_API` (Freya), `SKR_API` (Skirnir), `FRI_API` (Frigga,
  `include/Frigga/Export.hpp`; the DLL is hidden-by-default, so new public out-of-line APIs must carry it). Never link freyr/imgui statically into a Frigga consumer.
- The gameplay-SDK ABI is checked at configure time and recorded in **three** places — bump all on an
  ABI break: `FRIGGA_SDK_ABI_VERSION` (root `CMakeLists.txt`), `FRIGGA_SDK_EXPECTED_ABI_VERSION`
  (`cmake/FriggaSdk.cmake`), `FormatVersion::SdkAbi` (`FormatVersions.hpp`).
- README's `cmake --preset publish` is stale: no `CMakePresets.json` exists in the repo. Publish via
  the Editor's **Project → Publish Game...** (it configures `build-release/` itself).

## Architecture (short)

- Targets: `Frigga` shared engine lib (`src/Frigga` impl + `include/Frigga` public headers, PCH
  `src/Frigga/pch.hpp`), `FriggaEditorServices` (headless editor code) and `Editor` (`src/Editor`).
  The root `CMakeLists.txt` only wires `cmake/Frigga*.cmake` and the per-target `CMakeLists.txt`. `src/Runtime` is retained as the game-host
  source template and packaged into `Sdk/Runtime`; it is not built as a separate engine executable.
  Namespaces: `fg` (Frigga), `fr` (Freyr/ECS), `fra` (Freya/render), `skr` (Skirnir/DI).
- Bootstrap: `FriggaExtension` (`src/Frigga/Frigga.cpp`) registers components, pipelines, and DI
  services; systems obtain them by constructor injection.
- ECS pipelines (names in `include/Frigga/ECS/EcsLayout.hpp`, persisted per-project in `ecs.json`):
  `Simulation` (60 Hz, Play only), `Main` (display rate, Play only), `Render` (always ticks last).
- Controllers (`AudioController`, `AnimationController`) only set component intents; the matching
  **system** is the sole owner of the backend (e.g. `AudioSystem` ↔ `IAudioEngine`). Keep that split.
- Format changes: bump `FormatVersions.hpp`, add a migration path (Editor **File → Migrate Project
  Files**), and cover with serializer tests. README's stated format versions can be stale.
- Editor UI: layer stack (`HomeLayer` → `MainLayer`); Workflows (`src/Editor/Workflows`) own dock
  layouts and panels (`src/Editor/Panels`). UI/DPI scale rules: `src/Editor/AGENTS.md`.

## Serialization and build cost

- Keep serialization implementations in separate `.cpp` files, including for simple structs, so
  their template instantiations do not inflate unrelated translation units.
- Structs with nested user-defined types or collections of nested structs, such as scene and prefab
  documents, must use explicit field-by-field serialization and deserialization instead of
  automatic reflection over the nested object graph. Use the existing simdjson reader and builder
  APIs when appropriate; preserve validation, optional-field defaults, and migration behavior.
- Simple, flat structs may use automatic reflection for serialization in their separate `.cpp`
  files. Standard strings, scalar optionals, and collections of scalar values alone do not make a
  struct a nested object graph.
- Preserve existing file formats and compatibility when changing serialization implementations;
  follow the format-version and migration rules above if the persisted format changes.

## Ownership and pointers

- Shared ownership: use `skr::Arc<T>` and create it with `skr::MakeArc<T>(...)`. Do not use
  `std::shared_ptr`, `std::make_shared` or `std::enable_shared_from_this`. For a non-owning
  back-reference use `skr::WeakArc<T>` (Skirnir), not a raw pointer that can dangle.
- Exclusive ownership: `std::unique_ptr` / `std::make_unique`, or a plain value.
- Check before finishing: `grep -rn "shared_ptr\|make_shared" src include test` should return nothing.

## MCP (controlling the Editor)

- `.mcp.json` (Cursor / Claude Code) and `opencode.json` (OpenCode, `"mcp"` key with
  `"type": "local"` entries) start the Python stdio bridge `tools/frigga-mcp/server.py`; the **Editor must be
  running** (the bridge starts lazily and reconnects on the next tool call). Details and tool list:
  `docs/mcp-editor.md`.
- `.mcp.json` / `opencode.json` also start `tools/docs-mcp/server.py`, which searches the Freyr/Freya/Skirnir
  markdown docs **from GitHub at the pinned ref** (no `build/_deps` needed). It imports
  `../frigga-mcp/transports.py`, so the two directories must stay siblings (also when packaged
  into `Sdk/tools/`). Version pins resolve from `FRIGGA_SDK_DEPS` → `GIT_TAG` → `main`. Details:
  `docs/mcp-docs.md`.
- `tools/vscode-frigga` is a separate pnpm project: `pnpm compile` (tsc), `pnpm package` (vsce).

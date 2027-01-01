# Frigga

<p align="center">
  <img src="docs/branding/Frigga.svg" width="160" alt="Frigga logo">
</p>

Personal C++ game engine and ImGui editor built on [Freyr](https://github.com/gilmar-sales/Freyr) (ECS), [Freya](https://github.com/gilmar-sales/Freya) (Vulkan renderer / windowing), and [Jolt Physics](https://github.com/jrouwe/JoltPhysics).

![Frigga Editor — Gameplay workflow](docs/images/editor-gameplay.png)

**Status:** early prototype (v0.13.0). The Gameplay workflow is usable: author scenes of primitives, lights, and cameras; save/load JSON; run a play/edit physics simulation. Animation workflow supports clip preview and anim graphs. **Audio workflow** uses [miniaudio](https://github.com/mackron/miniaudio) (JSON event banks, clips, mixer, waveform preview). **Shading workflow** provides material browsing, PBR property editing, and an isolated preview viewport (shader graph remains a placeholder). Gameplay code is edited in VS Code (Ctrl+Shift+E) and debugged by attaching GDB to the running Editor.

## Screenshots

**Physics in Play mode.** Jolt drives the rigid bodies; Stop restores the scene as it was.

![A ball rolling through a pyramid of crates next to a campfire, in Play mode](docs/images/physics.gif)

**Deferred rendering.** The viewport can show individual render terms next to the lit image.

![One frame split into normals, shadow mask, albedo and final image](docs/images/render-views.png)

**Profiler.** Record a Play session and inspect each frame per thread, inside the Editor.

![Profiler panel zoomed into one frame, with the thread timeline and the scope table](docs/images/profiler.png)

| Anim graph | ECS pipelines |
| ---------- | ------------- |
| ![Anim graph with Survey, Walk and Run states driven by a speed parameter](docs/images/anim-graph.png) | ![Pipelines panel listing the Simulation and Main pipelines and their systems](docs/images/ecs-pipelines.png) |

<sub>Fox model: [Khronos glTF Sample Assets](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/Fox). Model by PixelMannen (CC0); rigging and animation by tomkranis and glTF conversion by AsoboStudio and scurest ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)).</sub>

## Features

- Editor with per-workflow dock layouts (Gameplay, ECS, …)
- **Profiler** panel (Gameplay workflow): enable **Profile on Play**, then Play and Stop, to inspect the recorded Freyr Perfetto trace as a per-thread timeline; also available to agents through the `profiler.*` MCP tools
- ECS components: Name, Transform, Mesh, Material, Camera, Light, RigidBody
- Primitive meshes (cube, sphere, capsule, cylinder, cone, plane, quad)
- Editor viewport with fly / orbit / pan, ImGuizmo, and mouse picking
- Separate editor camera vs gameplay (Main Camera) camera
- JSON scene serialization (v1) with open/save dialogs
- Jolt-backed play mode with transform snapshot/restore
- Scene switching during Play with background loading and progress for a loading screen ([docs](docs/gameplay/scene-loading.md))
- Persistent preferences in the OS preferred config dir (via SDL `GetPrefPath`)

## Requirements

| Tool               | Notes                                                                                                                                             |
| ------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------- |
| **CMake**          | ≥ 3.29                                                                                                                                            |
| **C++26 compiler** | Reflection support required — **GCC 16+**                                                                                                         |
| **Vulkan SDK**     | Headers + loader; `glslc` on `PATH` (Freya compiles shaders)                                                                                      |
| **Git + network**  | First configure pulls Freyr, Freya, ImGui, ImGuizmo, Jolt, and Freya’s transitive deps (SDL3, Assimp, Skirnir, simdjson, …) via FetchContent |
| **GPU / drivers**  | Vulkan-capable GPU and up-to-date drivers                                                                                                         |

The engine currently supports and validates desktop Linux and Windows builds in CI. macOS
contains build conditionals and packaging metadata but is not yet a continuously validated
target. Android, iOS, WebAssembly, consoles, DirectX, Metal, OpenGL and WebGPU are not
declared targets.

The standalone runtime accepts optional diagnostics environment variables:

- `FRIGGA_LOG_FILE`: text log destination (default `frigga-runtime.log`);
- `FRIGGA_LOG_JSON`: optional NDJSON log destination;
- `FRIGGA_LOG_CONSOLE=0`: disable console logging (Windows Release builds disable it by default;
  set `FRIGGA_LOG_CONSOLE=1` to opt in);
- `FRIGGA_CRASH_FILE`: crash report destination (default `frigga-crash.log`);
- `FRIGGA_PROFILE_FILE`: Chrome trace JSON destination for runtime frame profiling.

### MCP local do Editor

O Editor pode ser controlado pelo Cursor, OpenCode ou Claude Code através do
bridge MCP configurado em
`.cursor/mcp.json` / `opencode.json` / `.mcp.json`. O bridge sobe de forma lazy e reconecta automaticamente se
você fechar e reabrir o Editor — o Editor precisa estar rodando apenas no
momento da tool call. Use as ferramentas para inspecionar projetos,
editar/capturar cenas, validar/cozinhar assets, controlar Play mode e consultar
diagnósticos. A integração é local e autenticada por sessão; Streamable HTTP
está preparado na interface de transporte, mas ainda não é exposto. Consulte
[`docs/editor/mcp-editor.md`](docs/editor/mcp-editor.md).

### Format and SDK compatibility

Project files use a versioned `frigga.project` format (currently v5). Scene/prefab data
uses a versioned JSON format (currently v5). The gameplay SDK exposes an explicit ABI
version (currently 32) and rejects projects configured with an incompatible SDK ABI.
Imported models, textures and audio resources receive persistent IDs in
`Resources/.frigga-assets.json`.
Projects from older formats are migrated by **File → Migrate Project Files** when the
managed project layout is refreshed.

### Audio workflow (miniaudio)

Audio is an ECS domain (like Physics / Animation):

- **Components:** `AudioSourceComponent`, `AudioListenerComponent` (Create / Add Component in Hierarchy).
- **Gameplay API:** inject `fg::AudioController` and call `Play` / `Stop` / `Pause` on entities — it only sets component intents.
- **Runtime:** `AudioSystem` (pipeline **Main**, Play mode) is the sole owner of `IAudioEngine` sync (instances, listener pose, 3D).
- **Edit preview:** `AudioController::PreviewEvent` for tooling; stopped automatically when entering Play.
- Without an active listener, the system falls back to the main camera transform.

Authoring clips / banks:

1. Place `.wav` / `.ogg` clips under `Resources/Audio/Clips/`.
2. Define events in a JSON bank (`.audiobank.json`) under `Resources/Audio/Banks/`:

```json
{
  "events": [
    {
      "path": "event:/SFX/Explosion",
      "clip": "Audio/Clips/explosion.wav",
      "volume": 1.0,
      "bus": "bus:/SFX"
    }
  ]
}
```

1. In the Editor: **Import Bank** (Audio workflow) → assign events on the entity **Audio Source** component (Hierarchy or Audio Inspector).
2. Mixer buses: `bus:/Master`, `bus:/SFX`, `bus:/Music`.

On Arch Linux (example):

```bash
sudo pacman -S --needed base-devel cmake git vulkan-devel shaderc
# GCC 16+ typically via gcc from core; ensure g++ --version reports 16+
```

## Build

Configure and build from a dedicated build directory (recommended: Ninja):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Targets:

| Target         | Description                                               |
| -------------- | --------------------------------------------------------- |
| `frigga`       | Engine library                                            |
| `Editor`       | Editor executable                                         |
| `FriggaTests` | GoogleTest suite (SceneSerializer round-trips / fixtures) |
| `Shaders`      | Freya SPIR-V compile (built as a Freya dependency)        |
| `package`      | CPack archive (`cpack` / `ninja package`)                 |

CMake copies `src/Editor/Resources` into the build tree (`build/Resources`). That tree is the **engine** pack (UI fonts, shaders, bundled modules, default textures). Freya also deposits compiled shaders under it. **Run the editor from the build directory** so engine resource paths resolve:

```bash
cd build
./Editor
```

Each gameplay project gets its own `Resources/` (Models, Textures, Prefabs, Fonts), copied from `src/Editor/Resources/ProjectTemplate` when the project is created or opened.

### Tests

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DFRIGGA_BUILD_TESTS=ON
cmake --build build --target FriggaTests
cd build && ctest --output-on-failure
# or: ./FriggaTests
```

Disable with `-DFRIGGA_BUILD_TESTS=OFF`.

### Package

After a successful build (so `build/Resources` includes shaders):

```bash
cmake --build build --target package
# → frigga-<version>-<system>-<arch>.tar.gz / .zip under build/
```

The archive installs `Editor` plus `Resources/` suitable for running from the extracted folder (`./Editor` with `./Resources` beside it).

### Publish a standalone game

With a project open, use **Project → Publish Game...** and choose an empty
destination folder. The Editor configures a separate `build-release/` tree,
compiles the project executable and all enabled gameplay modules in Release,
and copies the platform package with its project identity and branding. The
resulting folder contains no Editor, SDK, CMake files, source tree, or `_deps`
directory.

Published games ship without Freyr profiling: the `shipping` profile (the
default) links a Release engine built with `FRIGGA_PROFILING=OFF`. Build it
once before publishing, and again after changing the engine:

```bash
cmake --build build --target FriggaSdkShipping
```

The `development` profile (`Editor --publish ... --profile development`) links
the same engine binaries as the Editor, profiling included.

The same operation is available from the command line after configuring the
project:

```bash
cmake --preset publish -DFRIGGA_SDK_FLAVOR=shipping
cmake --build build-release --parallel
cmake --install build-release --prefix /path/to/published-game
```

Run the published game from its output folder. The Runtime loads Freya settings
from `graphics.json` (scaffolded next to `input.json`) and also accepts
`--project <frigga.project>` and `--scene <scene.json>` for diagnostics; by
default it loads `frigga.project` and its configured startup scene.

The `publish` section in `frigga.project` controls `displayName`,
`executableName`, `publisher`, `copyright`, `version`, `identifier`, and
optional platform icons (`.ico` on Windows, `.png` on Linux, `.icns` on
macOS). Windows receives PE version metadata, Linux receives `.desktop` and
AppStream metadata, and macOS is packaged as an `.app` bundle.

Release build:

```bash
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
cd build-release && ./Editor
```

### Configure tips

- First configure can take several minutes (FetchContent + shader compile).
- Prefer an out-of-source `build/` directory; the repo already ignores it via `.gitignore`.
- `CMAKE_EXPORT_COMPILE_COMMANDS` is enabled for IDE / clangd support (`build/compile_commands.json`).

## Editor cheat sheet

| Action                           | Shortcut                            |
| -------------------------------- | ----------------------------------- |
| New scene                        | Ctrl+N                              |
| Open scene                       | Ctrl+O                              |
| Save                             | Ctrl+S                              |
| Save as                          | Ctrl+Shift+S                        |
| Build modules                    | Ctrl+B                              |
| Reload modules                   | Ctrl+R                              |
| Open project in code editor      | Ctrl+Shift+E                        |
| Play / pause / resume            | Ctrl+P                              |
| Step one physics tick            | Ctrl+.                              |
| Stop play (restore edit scene)   | Ctrl+Shift+P                        |
| Toggle collider overlays         | Ctrl+Shift+C                        |
| Gizmo translate / rotate / scale | W / E / R (editor viewport focused) |
| Frame selection                  | F (editor viewport or Hierarchy)    |
| Add to selection                 | Ctrl+click (Hierarchy or viewport)  |
| Select a range / all shown       | Shift+click / Ctrl+A (Hierarchy)    |
| Search entities                  | Ctrl+F (Hierarchy)                  |
| Rename / duplicate / delete      | F2 / Ctrl+D / Del (Hierarchy)       |

The Hierarchy search matches words in the name and component types: `wall t:light t:rigidbody` lists
the lights and rigid bodies whose name contains "wall". The button beside it offers the types
(built-in ones and those of the loaded gameplay modules), sorting by name and Collapse All.

**Layers** organize large scenes: turn on *Group by Layer* in the same menu, create layers and drag
entities onto them (or right-click → *Move to Layer*). Children follow their top-level entity. The eye
hides a layer in the Editor viewport and the padlock makes viewport clicks ignore it. Layers are saved
with the scene but exist only in the Editor: Play and the published game always show everything.

The Editor starts on a **home screen**: create a 2D/3D project (scaffolds CMake + Freyr gameplay module stubs + `Resources/` + scene), open an existing `frigga.project`, or pick a recent project. Opening a project refreshes managed scaffold files when needed (`CMakeLists.txt`, module header, `GameplaySystem` when still marked managed). Gameplay CMake consumes the self-contained SDK (`include/`, dependency headers, and `cmake/FriggaSdk.cmake`) through `-DFRIGGA_SDK` (packaged `Sdk/` next to the binary, or the engine tree). The Editor always passes `-DFRIGGA_SDK` / `-DFRIGGA_BUILD` on configure (updating `CMakeCache.txt`); CLI builds can use the same flags or the `FRIGGA_SDK` environment variable. Host paths are not stored in `frigga.project`, so projects clone cleanly across machines and OSes. Use **File → Migrate Project Files** to force-refresh managed files, then **Build Modules** (Ctrl+B) and **Reload** (Ctrl+R). Each project has a `gameplay` module plus optional extras under `Modules/` (combat, camera, movement, …). Share extras by exporting to `~/Frigga/Modules`. Modules use `FRI_MODULE` to register components/systems/DI. Host `fg::Input` loads `input.json` Actions/Axes; inject it into Freyr systems. Pipeline layout lives in `ecs.json` (ECS workflow editor). **Play** enables the Freyr **Simulation** pipeline at 60 Hz for physics. New gameplay systems run on **Main** every frame by default. Saved system assignments in `ecs.json` take precedence; **Render** always ticks last.

### Debug gameplay (VS Code + GDB)

1. Install the Frigga VS Code extension from `tools/vscode-frigga` (and the Microsoft C/C++ extension).
2. Open the gameplay project in the Frigga Editor (writes `.frigga/editor-session.json` with Editor PID / binary path).
3. Open the same project folder in VS Code (**File → Open in Code Editor** / Ctrl+Shift+E).
4. Use the **Frigga → Modules** sidebar to create modules, scaffold components/systems, enable/disable, build, install bundled or user library modules, or export. Select a module to list its components, systems, services and source files (read from its `FRI_MODULE` block), and to delete a project or user library module.
5. Run **Frigga: Attach Debugger to Editor**, set breakpoints in module sources, and press Play in the Editor.

Build progress and other background work appear in the Editor bottom status bar (click the mini progress indicator to expand the task list).

Workflows other than **Gameplay** / **ECS** are placeholders. Preferences live under the OS preferred dir (`~/.local/share/Frigga/Editor/preferences.json` on Linux); some graphics options need a restart. New projects default to `~/Frigga/Projects`; shared modules live in `~/Frigga/Modules`.

Default environment map path in preferences may point at a missing HDR under `Resources/Environments/` — place an HDR there or change the path in Preferences.

## Layout

```plain
CMakeLists.txt     Top level: wires cmake/ modules and target subdirectories
cmake/             Options, toolchain, dependencies (pinned tags), SDK packing, install
include/
  Frigga/          Public engine headers (also the gameplay SDK API)
src/
  Frigga/          Engine implementations (ECS, scene I/O, physics, modules, GUI, render systems)
  Editor/          Editor app
    App/           Entry point, EditorApplication, layers, ProjectSession, publish CLI
    Panels/ Ui/ Workflows/ Viewport/ Theme/ Selection/ Mcp/
    Project/ Publish/ Paths/ Preferences/   Headless services (FriggaEditorServices)
    Resources/     Engine pack: UI fonts, default textures, bundled modules, ProjectTemplate/
  Runtime/         Game-host template packed into the SDK
test/              Engine/<Module>/, Editor/, Runtime/, Support/, fixtures/
bench/             Benchmarks (FRIGGA_BUILD_BENCHMARKS)
tools/             MCP bridges (frigga-mcp, docs-mcp), VS Code extension
```

Gameplay assets (models, textures, prefabs, fonts) live in each project's `Resources/`, not in the engine tree.

Pinned FetchContent tags (see `cmake/FriggaDependencies.cmake`): Skirnir `v0.26.0`, Freyr `v0.49.0`, Freya `v0.100.0`, Jolt `v5.7.0`, ImGui `docking` fork.

## License

MIT — see [LICENSE.txt](LICENSE.txt).

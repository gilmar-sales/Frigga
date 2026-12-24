# Editor agent notes

## UI scale / multi-monitor DPI

Central helper: `Theme/UiScale.hpp` (`EditorUiScale`).

- **Never** set `ImGuiIO::FontGlobalScale` ad hoc. Call `EditorUiScale::Sync(window->GetScale())`.
- Sync runs every frame in `EditorApplication::Update` because `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED` alone often does **not** fire when dragging between monitors; scale only updated after resize otherwise.
- Event handlers may also call `Sync` via `EditorUiScale::IsDisplayTopologyEvent`.
- For ImGui layout spacing/sizes that should track window work-area (Home, dialogs), use `EditorUiScale::S` / `V` — do not hardcode large paddings without them.
- Viewport render targets still use `EditorViewport` in `ViewportDpi.hpp` (`DisplayFramebufferScale` → pixels). Do not mix that with `FontGlobalScale`.
- `Sync` also re-applies the theme so `ImGuiStyle` sizes follow the display scale; `LayoutScale` includes it too (divide by `DisplayScale()` when passing a factor to a font scale).
- The main window is sized in 100%-scale units: `EditorWindowLayout::SyncDisplayScale` resizes it with the display scale.
- Dock panels are pixel-sized in ImGui; `MainLayer` scales them with the dockspace (`KeepDockProportions`) so layouts keep their proportions across monitors.
- `appearance.uiScale` (Preferences) multiplies the display scale inside `Sync`; window sizes ignore it.
- Fonts stay authored at base point sizes; display density is applied through `Sync`, not by reloading atlases per monitor move.

### Checklist

- [ ] Moved window 4K@200% ↔ FHD@100% without resizing → fonts/layout update immediately
- [ ] New Home/dialog spacing goes through `EditorUiScale::S`/`V`
- [ ] No second copy of display-scale → `FontGlobalScale` logic outside `Theme/UiScale.hpp`

## Design system: IBM Carbon

- `Theme/Carbon.hpp` owns tokens, fonts (IBM Plex) and components; `Theme/EditorTheme` applies the Gray 100 / White / Gray 90 / Gray 10 themes.
- Never hard-code UI colors: use `Carbon::Color()` tokens (`supportError`, `interactive`, `layer01`, ...). Scene gizmo and data-visualization palettes are the exception.
- Interactive color is Carbon purple. At most one `Primary` button per view; destructive actions use `Danger` / `DangerGhost`.
- Use `Carbon::Button`, `Carbon::TextInput`, `Carbon::Heading`; sizes come from `Carbon::Px` on the spacing scale (4, 8, 12, 16, 24, 32, 48). Corners stay square.

## Settings windows

- `Panels/PreferencesLayer` (Window → Preferences, `preferences.json`): this installation only — the Editor window, viewport quality, shader development, theme, UI scale.
- `Panels/ProjectSettingsLayer` (Project → Project Settings): saved with the project — game title (`publish.displayName`) and ECS options (`ecs`) in `frigga.project`, game window and rendering in `graphics.json`.
- The Editor renders with a copy of the project's graphics in its preferences (`Project/ProjectGraphics`). A new rendering option goes in `GraphicsConfig`, its IO and `ProjectGraphics`.
- The window title is `Frigga`, or `Frigga - {project}` (`EditorWindowLayout::SetProjectTitle`).

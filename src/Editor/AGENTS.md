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
- Never hard-code UI colors: use `Carbon::Color()` tokens (`supportError`, `interactive`, `layer01`, ...). Scene gizmo and data-visualization palettes, and the controller's face button colors (`Ui/GamepadGlyphs.hpp`), are the exceptions.
- Interactive color is Carbon purple. At most one `Primary` button per view; destructive actions use `Danger` / `DangerGhost`.
- Use `Carbon::Button`, `Carbon::TextInput`, `Carbon::Heading`; sizes come from `Carbon::Px` on the spacing scale (4, 8, 12, 16, 24, 32, 48). Corners stay square.

### Consulting Carbon

Check the official guidance before adding a component, token or spacing rule. carbondesignsystem.com is rendered by JavaScript, so read its MDX sources instead (`gh` CLI):

```bash
# Sections: components, elements (color, spacing, typography, icons...), patterns, guidelines.
gh api repos/carbon-design-system/carbon-website/contents/src/pages/components --jq '.[].name'
# A component usually has usage.mdx, style.mdx, code.mdx and accessibility.mdx.
gh api -H 'Accept: application/vnd.github.raw' \
  repos/carbon-design-system/carbon-website/contents/src/pages/components/button/usage.mdx
```

For people, or to see the rendered examples: [components](https://carbondesignsystem.com/components/overview/components/), [color tokens](https://carbondesignsystem.com/elements/color/tokens/), [icon usage](https://carbondesignsystem.com/elements/icons/usage/), [icon library](https://carbondesignsystem.com/elements/icons/library/). Carbon documents web components; translate the intent to ImGui through `Theme/Carbon.hpp` rather than copying CSS.

## Icons

The UI uses [Carbon icons](https://github.com/carbon-design-system/carbon/tree/main/packages/icons) (Apache-2.0) as a generated font merged into the text fonts. Use the `ICON_FG_*` macros from `Theme/CarbonIconsFont.hpp`. Do not edit that header or `Resources/Fonts/CarbonIcons.ttf`: both come from `tools/editor-icons/generate.py`, which also vendors the SVGs in use under `tools/editor-icons/svg`. Do not add a second icon set or hard-code codepoints.

### Controller buttons

`ICON_FG_PAD_*` (Xbox) and `ICON_FG_PAD_PS_*` (PlayStation) are button drawings in the same font, for showing gamepad bindings. Xbox is the default; `appearance.controllerStyle` in the preferences picks the style. They are not Carbon icons. Draw them through `Ui/GamepadGlyphs.hpp`, which maps `fra::GamepadButton` / `GamepadAxis` to glyph, label and color and sizes them large enough to read (at text size the letters are illegible). The Xbox sheet has no drawing for `Guide`.

The source sheets are `tools/editor-icons/gamepad/xbox-sheet.svg` and `playstation-sheet.svg`; `extract_gamepad.py` cuts them into one SVG per glyph (needs `fonttools` and `skia-pathops`). After changing either, run it and then `generate.py`, and add new names to `GAMEPAD` in `generate.py`.

### Adding an icon

1. Reuse an existing `ICON_FG_*` if one fits. Otherwise find the Carbon name (kebab-case, `--` separates variants):

   ```bash
   gh api repos/carbon-design-system/carbon/git/trees/main:packages/icons/src/svg/32 \
     --jq '.tree[].path' | grep -i camera
   ```

   Judge the drawing, not only the name (`data-collection` is arrows converging, not a collection of assets). Preview it in the icon library above.
2. Append `("MACRO_SUFFIX", "carbon-name")` at the **end** of `ICONS` in `generate.py`. Codepoints follow the list order.
3. Download the package into a temporary directory outside the repository, then regenerate. `npm pack` runs no install scripts, so no IBM telemetry; do not `npm install` it.

   ```bash
   dir=$(mktemp -d)
   (cd "$dir" && npm pack @carbon/icons@11.94.0 --ignore-scripts && tar -xzf carbon-icons-*.tgz)
   python -m venv "$dir/venv"
   "$dir"/venv/Scripts/python -m pip install fonttools   # venv/bin/python outside Windows
   "$dir"/venv/Scripts/python tools/editor-icons/generate.py --carbon "$(cygpath -m "$dir/package" 2>/dev/null || echo "$dir/package")"
   ```

   `--carbon` re-copies every listed icon from that package. Keep the version above so the others do not change; bump it here only to upgrade on purpose.
4. Re-run `cmake -S . -B build` (the font is copied at configure time), build, and look at the icon in the running Editor at 16 px.
5. Commit the list, the new SVG, the font and the header together.

`include/Frigga/Editor/EditorIconBillboard.hpp` repeats the first three codepoints (camera, speaker, microphone) because the engine cannot include Editor headers. Keep those three first.

## Settings windows

- `Panels/PreferencesLayer` (Window → Preferences, `preferences.json`): this installation only — the Editor window, viewport quality, shader development, theme, UI scale.
- `Panels/ProjectSettingsLayer` (Project → Project Settings): saved with the project — game title (`publish.displayName`) and ECS options (`ecs`) in `frigga.project`, game window and rendering in `graphics.json`.
- The Editor renders with a copy of the project's graphics in its preferences (`Project/ProjectGraphics`). A new rendering option goes in `GraphicsConfig`, its IO and `ProjectGraphics`.
- The window title is `Frigga`, or `Frigga - {project}` (`EditorWindowLayout::SetProjectTitle`).

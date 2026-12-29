# Shading

Open **Shading** to work on the project material library. From an entity's Material Component,
**Open in Shading** selects its material. Use **Make Unique** first for a shared scene material.
The default material is read-only.

## Preview

Choose **Sphere**, **Cube**, **Plane**, **Cylinder** or **Selected mesh**. The last option uses
the active entity's mesh with the material selected in the library. It leaves the entity's material
assignment unchanged. Drag to orbit, scroll to zoom and use **Reset view** to return to the initial
camera. **Lighting** provides Studio, Soft and Rim presets and separate key, fill and rim intensities.
The preview stage is temporary and excluded from scene saves.

## Build a texture set

1. Select **Import PBR Texture Set...** and choose one image, such as `Oak_Normal.png`.
2. Check the proposed material name and the filename next to each detected channel.
3. Choose **Import** to import the images and select the new material.

The matcher looks in the chosen folder. It matches the base name without regard to case and treats
spaces, dots, underscores and hyphens as separators. The chosen file wins its channel. For other
channels, the first matching filename in lexical order wins.

| Channel | Recognized suffixes |
| --- | --- |
| Base color | albedo, basecolor, base_color, diffuse |
| Normal | normal, normalgl, normal_gl |
| Roughness | roughness, rough |
| Metalness | metallic, metalness, metal |
| Occlusion | ao, ambient_occlusion, occlusion |
| Emission | emissive, emission |

Packed maps require manual setup. Without a metalness map the importer sets metalness to zero.
Canceling after an import error leaves any images already copied into the project's texture library.

## Reuse a material

Use **Create Instance** on a library material or another instance. For example, create a painted
metal base and a red instance. Edit the instance's base color, then change roughness on the base.
The red finish inherits the new roughness and keeps its own color.

- **Revert** restores inheritance for that property. Surface flags share a single override.
- **Revert all** restores every inherited value. **Open parent** changes the selection.
- **Break inheritance** keeps the current appearance as an independent material. Deleting a parent
  also detaches its immediate children.
- **Duplicate** makes a separate copy. Copies of model materials still need their original model
  file to recover embedded textures on reload. They store their own edits independently.
- **Undo** and **Redo** track edits to the selected library material or instance. Dragging a slider
  creates one history entry. Switching materials or breaking inheritance clears this local history.

Materials supplied by a model and their copies support partial edits. Their embedded maps are opaque
to the editor, so they cannot serve as instance parents and do not expose snapshot undo.

## Storage and runtime

The editor writes `Resources/Materials/library.json` version 3. Older entries open as independent
materials and upgrade on save or project migration. Each instance stores its parent GUID, an override
mask and a resolved snapshot. A missing or invalid parent leaves the snapshot usable. The registry
rejects cycles and propagates changes to descendants on edit. Draws still use a single material ID.
Rebuild gameplay modules against SDK ABI 28.

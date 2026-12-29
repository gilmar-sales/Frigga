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

The editor writes `Resources/Materials/library.json` version 4. Older entries open as independent
materials and upgrade on save or project migration. Each instance stores its parent GUID, an override
mask and a resolved snapshot. A missing or invalid parent leaves the snapshot usable. The registry
rejects cycles and propagates changes to descendants on edit. Draws still use a single material ID.
Rebuild gameplay modules against SDK ABI 29.

## Shader Graph

The **Shader Graph** tab shares the center dock with **Preview**. Each project has six numbered
graphs for the deferred opaque and masked pass. A graph can be shared across materials. Editing
a graph changes every material using its number. Use **Surface → Shader** to assign an already
compiled graph, return to stock PBR or revert an instance to its parent's choice.

### Try a checker pattern

1. Select a library material and switch to **Shader Graph**. Choose an unused graph number.
2. Right-click the canvas and add **UV**, then **Checker**. Drag the UV output pin to the checker's
   **UV** pin. Select the checker to set its scale (it starts at 8).
3. Add **Material Base Color** and **Multiply**. Connect the base color and the checker to **A**
   and **B**.
4. Connect Multiply to **Base Color** on **Material Output**. Unconnected outputs keep stock PBR.
5. Click **Compile and assign**, then open **Preview**. Adjust the base color in Material Properties
   to tint the checks without compiling again.

Drag a node to move it. Drag empty space, or use the middle or right button, to pan. The wheel
zooms and **Frame all** fits the graph. Pull a connected input pin to detach or move its link.
**Delete** removes the selected node. A link that would close a cycle is refused. Connect every
input before saving. Each graph supports up to 64 nodes and stores their positions. Color
operations use linear RGB. Scalar values fill all three channels and scalar outputs use the first
channel. Material input nodes read the original sampled surface before any graph output is applied.

### Blackboard

The panel beside the canvas holds up to eight named values per graph. **Add Scalar** or **Add
Color**, then **Place** to drop a node that reads it. Several nodes can read the same parameter, so
one edit changes all of them. Names must be unique. Removing a parameter turns its nodes into
constants with the same value.

**Material Properties → Graph Parameters** overrides a value for one material, and instances inherit
or override each parameter like any other property. Overrides apply at once, without compiling.
Changing a default in the Blackboard needs **Save and compile** and reaches every material that does
not override it. Overrides are stored by parameter slot: a new parameter takes the lowest free slot,
so it can pick up values left by a removed one. Switching a material to another graph keeps the
values in their slots too.

### Global Parameters

Below the Blackboard, **Global Parameters** lists up to 32 values shared by every graph in the
project, such as wetness or a season tint. **Place** adds a node that reads one. Editing a value
applies at once, without compiling, and saves `Resources/Materials/parameters.json`. Removing a
global leaves its nodes reading zero until a new one takes the slot.

Gameplay code changes them by name through the injected `fg::AssetRegistry`, on the main thread:

```cpp
assets->SetMaterialParameter("Wetness", {0.8f, 0.f, 0.f}); // Scalars read x.
```

Runtime changes are not saved. **Stop** restores the values from the file, and
`ResetMaterialParameters()` does the same from code.

### Dynamic Material Instances

Gameplay changes one object's look by giving it a runtime copy of its material, through the
injected `fg::AssetRegistry`, on the main thread:

```cpp
const auto paint = assets->CreateDynamicMaterial(material.materialId); // 0 on failure
material.materialId = paint;
assets->SetDynamicMaterialParameter(paint, "Tint", {1.f, 0.2f, 0.2f}); // Blackboard name

auto info = assets->GetMaterialCreateInfo(paint); // Any other property
info.roughnessFactor = 0.8f;
assets->UpdateMaterial(paint, info);
```

Create the copy once and keep its id. Copies are never saved or listed. **Stop** and scene switches
destroy them. The renderer holds 1024 materials in total, so call `DestroyDynamicMaterial` when an
object that owns one goes away mid-scene, after giving it another material or destroying it.

**Save and compile** writes the document and fragment binary under
`Resources/Materials/Graphs/GraphN.json` and `GraphN.frag.spv`. Save the project to persist
material assignments separately. Uncompiled edits are local to the open editor session.
Validation or GLSL compilation errors leave the previous binary in place. The editor checks
compiled files twice per second. A change rebuilds the render graph and can briefly stall rendering.
Publishing copies the compiled binaries with the project resources. Compilation requires Freya's
shader compiler. The game loads the binaries directly.

The graph slots require Freya's custom technique registry to be available and the project files
to be reachable relative to the configured shader root. Blend uses a separate transparent pass.

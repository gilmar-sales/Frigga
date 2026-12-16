# Post-processing in Frigga

A Post Process entity contributes one screen pass to the current view. Putting
the component on a mesh does not restrict the pass to that mesh. Two enabled
Color Grade components apply two grades, even if their names match.

## What the mask selects

| Freya shader | Empty mask | Nonempty mask |
| --- | --- | --- |
| Color Grade | Full screen | Full screen |
| Cell, Outline, Heat Haze | All materials | Only matching material IDs, subject to shader depth checks |
| Underwater | All materials and sky | Matching materials and sky |
| Glow, Mu Item Glow | No highlight | Highlight matching pixels and draw the halo around them |
| Custom | Shader-defined | Shader-defined |

The deferred G-buffer stores the low eight bits of the GPU material index
in albedo alpha. Indices 1 and 257 therefore select the same pixels.
Frigga's catalog IDs are assigned separately in `FreyaHandles.cpp`.
A saved numeric mask cannot reliably identify a specific asset or instance.
For a per-object outline, a dedicated object mask or stencil would allow
two objects sharing a material to receive different treatment.

## Lifetime and ordering

`SceneRenderer` collects the current components in ascending ECS entity ID
order each frame. This is a runtime order and may change if IDs are reassigned.
Each position has a stable Freya stage name before `BillboardVfx`.
A matching shader reuses the existing pass and receives current parameters.
A kind or fragment change replaces the pass. Unused positions remain disabled
because Freya retains stages and has no removal API. Capacity thus follows
the largest stack seen during the session.

To check a project reload, save a scene with one Color Grade and positive
exposure. Close and reopen it several times in the same editor process under
fixed lighting and exposure. The image should match the first load. Disable
the component and verify the ungraded image returns. Add a second grade and
verify that both can be toggled independently.

## Design references

[Unity URP volumes](https://docs.unity3d.com/6000.0/Documentation/Manual/urp/volume-component-reference.html)
and [Unreal post-process materials](https://dev.epicgames.com/documentation/unreal-engine/post-process-materials-in-unreal-engine)
separate camera influence from how a shader processes pixels. A local volume
can grade the entire view when the camera enters it, including objects outside
the volume. [Godot WorldEnvironment](https://docs.godotengine.org/en/latest/classes/class_worldenvironment.html)
provides scene defaults that a camera can override.

For Frigga, a possible next step is an ordered scene profile with camera
overrides. Resolve that profile before installing passes. Keep object selection
independent of profile blending. The current implementation has no spatial
volumes or camera-specific profiles.

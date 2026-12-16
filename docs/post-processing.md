# Post-processing in Frigga

## Authoring a profile

Each Post Process component contributes one pass. Use **Scope** in the
Inspector to choose how the renderer resolves the pass for each view.

| Scope | Where to put it | Behavior |
| --- | --- | --- |
| Scene profile | Any entity | Default for all views, including the editor camera |
| Camera override | Camera or direct child | When this camera renders, replace all scene passes of the same preset |
| Material highlight | Entity with a Material component | Bind the current GPU material automatically for Outline, Glow, Mu Item Glow or Heat Haze |

Adding the component to a camera defaults to Camera override. Adding it
to an entity with a material defaults to Material highlight. To author
multiple overrides, create Post Process children under a camera.
The editor and preview cameras have no camera entity and use scene defaults.
Disabling an override restores the scene preset. All Custom shaders share
the Custom preset. Multiple enabled passes in the same scope still stack.

Set **Order** to control execution across scopes. Lower values run first.
For example, use 10 for Outline and 20 for Color Grade. A camera override
has its own order. It can move the grade before Outline by setting order to 5.

Scenes and prefabs saved before v10 load with Scene profile and order 0.
Saving or migrating writes the new fields. Existing manual masks are kept
when switching scopes and ignored in Material highlight mode.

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
Use **Make Unique** in Material to separate shared materials before highlighting.
This does not prevent collisions between indices modulo 256.
A saved numeric mask cannot reliably identify a specific asset or instance.
For a per-object outline, a dedicated object mask or stencil would allow
two objects sharing a material to receive different treatment.

## Lifetime and ordering

`SceneRenderer` resolves the enabled profile each frame. Ties in Order use ascending
ECS entity ID and can change if IDs are reassigned.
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

Frigga currently resolves the profile from ECS components. Spatial volumes,
blending and standalone reusable profile assets are outside this implementation.

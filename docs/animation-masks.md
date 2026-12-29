# Animation masks

An animation mask chooses which joints an **animation layer** controls. The base animation (a clip or
an anim graph) keeps driving the rest, so a character can aim or throw while the legs keep walking.

## Authoring (Animation → Masks)

1. Select an entity with an Animator and a skinned model.
2. Click **New** and name the mask. Masks belong to the model, not to the entity.
3. Set joint weights: `0` keeps the base animation, `1` uses the layer. With **Include children** on,
   a change also applies to every joint below. Turn it off to soften the spine, for example
   `0.3 → 0.6 → 1`.
4. **Show skeleton** draws the joints in Preview, colored by weight. Click a joint there to select it
   in the panel.
5. Under **Preview**, choose a clip to play it through the mask over the current Animator clip.
   The preview is never saved and stops when you enter Play or leave the workflow.

Changes are saved automatically to `Models/<model>.anim-masks.json`, next to the model. Joints are
stored by name, so a mask survives a re-export that keeps the joint names.

## Gameplay

```cpp
controller->CrossFade(player, "Walk", 0.15f);             // legs, as usual
controller->PlayLayer(player, "Throw_Aim", "UpperBody");  // over it
controller->PlayLayer(player, "Throw_Release", "UpperBody");

if(const auto *layer = controller->GetLayer(player); layer && layer->finished)
{
    controller->StopLayer(player);
}
```

For an action that ends by itself (throw, reload, flinch), `PlayOneShot` fades the layer out,
removes it and reports the end; an empty mask drives the whole body:

```cpp
controller->PlayOneShot(player, "Throw", {.mask = "UpperBody"});
```

See [animation from gameplay code](animation-gameplay.md).

- Each entity has one layer. `PlayLayer` replaces it and cross-fades when the mask is the same.
- A non-looping `PlayLayer` holds its last frame until `StopLayer`.
- `AnimatorComponent::clipName` and `timeSec` describe the base clip. Read the layer with `GetLayer`.
- The layer has its own speed (`SetLayerSpeed`); `SetSpeed` only affects the base.
- While a layer is active, that entity is skinned on the CPU, even with `useGpu`.

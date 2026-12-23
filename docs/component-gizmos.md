# Component gizmos

Register a drawing function alongside the inspector in your gameplay module.
Keep your existing component ID and inspector function. Pass `nullptr` for the
inspector to use the default reflection UI.

```cpp
#include <Frigga/Module/FriModule.hpp>

void DrawSpawnArea(const WildSpawnArea &area, const fg::FriGizmos &g)
{
    g.Marker({0.2f, 1.0f, 0.4f, 1.0f});
    g.CircleXZ(g.position, area.spawnRadius, {0.2f, 1.0f, 0.4f, 0.9f});
    if(g.selected)
    {
        g.CircleXZ(g.position, area.alertRadius, {1.0f, 0.6f, 0.1f, 1.0f});
    }
}

// Inside module registration
plugin.Component<WildSpawnArea>("WildSpawnArea", "Wild Spawn Area",
                                DrawSpawnInspector, DrawSpawnArea);
```

The editor calls the function each frame for each entity with the component and
a Transform. The **Module components** checkbox under **Viewport Overlays > Gizmos**
controls visibility independently of colliders. The built-in light, camera and audio
gizmos have their own checkboxes there; a hidden gizmo is not clickable. The game view
draws none of them.

- `g.entity` identifies the entity. `g.position` includes parent transforms.
- `g.Marker(color)` draws a clickable pin at the entity origin. Clicking selects the entity.
- `g.Line(start, end, color)` draws a world-space segment.
- `g.CircleXZ(center, radius, color)` draws a horizontal ring in world units.
  Entity scale does not change the radius. Nonpositive and nonfinite radii are ignored.
- Colors use RGBA channels from 0 to 1. Lines overlay scene geometry.

Keep callbacks read-only and do not retain the arguments. If using a custom detach
policy, pass it after the gizmo function. Rebuild gameplay modules for SDK ABI 13
and module ABI 8.

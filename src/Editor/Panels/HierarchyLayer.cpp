#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include "HierarchyLayer.hpp"
#include "Editor/Theme/Carbon.hpp"
#include <Frigga/Scene/SceneEvents.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/ResourcesLayer.hpp"
#include "Editor/Preferences/PreferencesStore.hpp"
#include "Editor/Ui/AudioComponentInspector.hpp"
#include "Editor/Ui/ComponentClipboard.hpp"
#include "Editor/Ui/FontPicker.hpp"
#include "Editor/Ui/MaterialInspector.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/BillboardComponent.hpp"
#include "Frigga/ECS/Components/TerrainComponent.hpp"
#include "Frigga/ECS/Components/BillboardTextComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/EntityRef.hpp"
#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/ParticleEmitterComponent.hpp"
#include "Frigga/ECS/Components/PrefabComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Gui/DragCursorLock.hpp"
#include "Frigga/Module/FriComponentInspector.hpp"
#include "Frigga/Module/GameplayTypeIds.hpp"
#include "Frigga/Rendering/PostProcessCatalog.hpp"
#include "Frigga/Scene/Prefab.hpp"
#include "Frigga/Scene/SceneSerializer.hpp"


#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <imgui.h>
#include <map>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
    const fra::FileDialogFilter kTextureFilters[] = {
        {"Images",    "png;jpg;jpeg;tga;bmp;hdr;webp"},
        {"All files", "*"                            },
    };

    const fra::FileDialogFilter kPrefabFilters[] = {
        {"Prefabs",   "prefab"},
        {"All files", "*"     },
    };

    constexpr std::string_view kThirdPersonCameraTypeId   = fg::kThirdPersonCameraTypeId;
    constexpr std::string_view kCharacterControllerTypeId = fg::kCharacterControllerTypeId;

    constexpr const char *kDeleteEntityPopup = "Delete entity?";
    constexpr const char *kLayerPopup = "Layer##HierarchyLayerDialog";

    /// @p text cut to @p width, ending in "..." when it does not fit.
    std::string elideText(std::string text, float width)
    {
        if(ImGui::CalcTextSize(text.c_str()).x <= width)
        {
            return text;
        }
        while(!text.empty() && ImGui::CalcTextSize((text + "...").c_str()).x > width)
        {
            // Whole UTF-8 characters: drop continuation bytes together with their lead byte.
            while(text.size() > 1 && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80)
            {
                text.pop_back();
            }
            text.pop_back();
        }
        return text + "...";
    }

    /// Built-in types offered by the Hierarchy search; "t:" plus the key also works typed.
    struct HierarchyType
    {
        const char *label;
        const char *key;
        bool (*has)(fr::Registry &, fr::Entity);
    };

    template <typename... T>
    bool HasAny(fr::Registry &registry, fr::Entity entity)
    {
        return (registry.HasComponent<T>(entity) || ...);
    }

    constexpr HierarchyType kHierarchyTypes[] = {
        {"Animator",       "animator",    HasAny<fg::AnimatorComponent>       },
        {"Audio Listener", "listener",    HasAny<fg::AudioListenerComponent>  },
        {"Audio Source",   "audio",       HasAny<fg::AudioSourceComponent>    },
        {"Billboard",      "billboard",
         HasAny<fg::BillboardComponent, fg::BillboardTextComponent>           },
        {"Camera",         "camera",      HasAny<fg::CameraComponent>         },
        {"Health Bar",     "healthbar",   HasAny<fg::HealthBarComponent>      },
        {"Light",          "light",       HasAny<fg::LightComponent>          },
        {"Mesh",           "mesh",        HasAny<fg::MeshComponent>           },
        {"Navigation", "nav", HasAny<fg::NavMeshSurfaceComponent, fg::NavAgentComponent, fg::NavFollowComponent, fg::NavPatrolComponent>},
        {"Physics Joint", "joint", HasAny<fg::PhysicsJointComponent>},
        {"Particles",      "particles",   HasAny<fg::ParticleEmitterComponent>},
        {"Post Process",   "postprocess", HasAny<fg::PostProcessComponent>    },
        {"Prefab",         "prefab",      HasAny<fg::PrefabComponent>         },
        {"Rigid Body",     "rigidbody",   HasAny<fg::RigidBodyComponent>      },
        {"Terrain",        "terrain",     HasAny<fg::TerrainComponent>        },
    };

    fra::Quat LookDown()
    {
        return fra::LookRotation(fra::Vec3{0.0f, -1.0f, 0.0f}, fra::Vec3{0.0f, 0.0f, 1.0f});
    }

    [[nodiscard]] std::string ModelSourceFromMesh(fg::AssetRegistry &assets, fr::Entity entity,
                                                  fr::Registry &registry)
    {
        std::string source;
        registry.TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
            const fg::ModelAsset *model = nullptr;
            std::uint32_t         submesh = 0;
            if(assets.TryFindModelByMeshId(mesh.meshId, model, submesh) && model->skinned)
            {
                source = model->relativePath;
            }
        });
        return source;
    }

    [[nodiscard]] std::string ResolveAnimatorModelSource(fg::AssetRegistry &assets,
                                                         fr::Entity entity, fr::Registry &registry)
    {
        if(auto source = ModelSourceFromMesh(assets, entity, registry); !source.empty())
        {
            return source;
        }

        for(const auto child: registry.Children(entity))
        {
            if(auto fromChild = ModelSourceFromMesh(assets, child, registry); !fromChild.empty())
            {
                return fromChild;
            }
        }
        return {};
    }

    [[nodiscard]] bool HasAncestorAnimator(fr::Registry &registry, fr::Entity entity)
    {
        return registry.FindAncestorWith<fg::AnimatorComponent>(entity) != fr::NullEntity;
    }

    void DrawNamedProperty(fg::NamedProperty &property, fr::Registry *registry)
    {
        ImGui::PushID(property.name.c_str());
        auto &value = property.value;
        switch(value.kind)
        {
        case fg::PropertyKind::Bool:
            Carbon::Checkbox(property.name.c_str(), &value.boolValue);
            break;
        case fg::PropertyKind::Int64: {
            int asInt = static_cast<int>(value.intValue);
            if(ImGui::InputInt(property.name.c_str(), &asInt))
            {
                value.intValue = asInt;
            }
            break;
        }
        case fg::PropertyKind::Float:
            ImGui::DragFloat(property.name.c_str(), &value.floatValue, 0.01f);
            break;
        case fg::PropertyKind::String: {
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", value.stringValue.c_str());
            if(ImGui::InputText(property.name.c_str(), buffer, sizeof(buffer)))
            {
                value.stringValue = buffer;
            }
            break;
        }
        case fg::PropertyKind::Vec2:
            ImGui::DragFloat2(property.name.c_str(), &value.vec2Value[0], 0.01f);
            break;
        case fg::PropertyKind::Vec3:
            ImGui::DragFloat3(property.name.c_str(), &value.vec3Value[0], 0.01f);
            break;
        case fg::PropertyKind::Vec4:
            ImGui::DragFloat4(property.name.c_str(), &value.vec4Value[0], 0.01f);
            break;
        case fg::PropertyKind::Entity: {
            fg::EntityRef ref{};
            ref.id = value.intValue < 0 ? fr::NullEntity : static_cast<fr::Entity>(value.intValue);
            fg::FriComponentInspector ui;
            ui.registry = registry;
            if(ui.EntityField(property.name.c_str(), ref))
            {
                value.intValue = ref.id == fr::NullEntity ? -1 : static_cast<std::int64_t>(ref.id);
            }
            break;
        }
        }
        ImGui::PopID();
    }
} // namespace

HierarchyLayer::HierarchyLayer(
    skr::Arc<fr::Registry> registry, skr::Arc<fg::Scene> scene,
    skr::Arc<fg::PrimitiveMeshFactory> primitives, skr::Arc<fg::AssetRegistry> assets,
    skr::Arc<SelectionContext> selection, skr::Arc<fg::SceneSimulationState> simulation,
    skr::Arc<fra::Window> window, skr::Arc<fg::UserComponentRegistry> userComponents,
    skr::Arc<ResourcesLayer> resources, skr::Arc<fg::AudioController> audioController,
    skr::Arc<MaterialPicker> materialPicker, skr::Arc<TerrainPanel> terrain,
    skr::Arc<EditorPreferences> preferences)
    : mRegistry(std::move(registry)), mScene(std::move(scene)), mPrimitives(std::move(primitives)),
      mAssets(std::move(assets)), mSelection(std::move(selection)),
      mSimulation(std::move(simulation)), mWindow(std::move(window)),
      mUserComponents(std::move(userComponents)), mResources(std::move(resources)),
      mAudioController(std::move(audioController)), mMaterialPicker(std::move(materialPicker)),
      mTerrain(std::move(terrain)), mPreferences(std::move(preferences)),
      nodeToRename(SelectionContext::Invalid)
{
    mSceneUnloading = mRegistry->AddEventListener<fg::SceneUnloading>(
        [selection = mSelection, simulation = mSimulation](const fg::SceneUnloading &) {
            // The game switched scenes: the selected ids will belong to other entities.
            if(simulation->IsPlaying())
            {
                selection->Clear();
            }
        });
}

const char *HierarchyLayer::getLightDisplayName(fra::LightType type)
{
    switch(type)
    {
    case fra::LightType::Point:
        return "Point Light";
    case fra::LightType::Directional:
        return "Directional Light";
    case fra::LightType::Spot:
        return "Spot Light";
    case fra::LightType::Area:
        return "Area Light";
    }
    return "Light";
}

const char *HierarchyLayer::getLightIcon(fra::LightType type)
{
    switch(type)
    {
    case fra::LightType::Point:
        return ICON_FG_POINT_LIGHT;
    case fra::LightType::Directional:
        return ICON_FG_DIRECTIONAL_LIGHT;
    case fra::LightType::Spot:
        return ICON_FG_LIGHT;
    case fra::LightType::Area:
        return ICON_FG_BOUNDING_BOX;
    }
    return ICON_FG_LIGHT;
}

fg::LightComponent HierarchyLayer::makeDefaultLight(fra::LightType type)
{
    fg::LightComponent light{.type = type};
    switch(type)
    {
    case fra::LightType::Point:
        light.intensity   = 15.0f;
        light.radius      = 30.0f;
        light.castShadows = true;
        break;
    case fra::LightType::Directional:
        light.intensity   = 0.8f;
        light.castShadows = true;
        break;
    case fra::LightType::Spot:
        light.intensity         = 12.0f;
        light.radius            = 40.0f;
        light.innerAngleDegrees = 18.0f;
        light.outerAngleDegrees = 28.0f;
        light.castShadows       = true;
        break;
    case fra::LightType::Area:
        light.intensity  = 3.0f;
        light.color      = {1.0f, 0.95f, 0.9f};
        light.halfWidth  = 0.8f;
        light.halfHeight = 0.8f;
        break;
    }
    return light;
}

fg::TransformComponent HierarchyLayer::makeDefaultLightTransform(fra::LightType type)
{
    switch(type)
    {
    case fra::LightType::Point:
        return fg::TransformComponent{
            .position = {2.0f, 3.0f, 2.0f},
              .scale = {1.0f, 1.0f, 1.0f},
              .rotation = LookDown()
        };
    case fra::LightType::Directional: {
        const fra::Vec3 dir = fra::Normalize(fra::Vec3{-0.4f, -1.0f, -0.3f});
        return fg::TransformComponent{
            .position = {0.0f, 4.0f, 0.0f},
            .scale    = {1.0f, 1.0f, 1.0f},
            .rotation = fra::LookRotation(dir, fra::Vec3{0.0f, 1.0f, 0.0f}
              )
        };
    }
    case fra::LightType::Spot: {
        const fra::Vec3 position{2.0f, 4.0f, 2.0f};
        const fra::Vec3 dir = fra::Normalize(fra::Vec3{0.0f, 0.0f, 0.0f} - position);
        return fg::TransformComponent{
            .position = position,
            .scale    = {1.0f, 1.0f, 1.0f},
            .rotation = fra::LookRotation(dir, fra::Vec3{0.0f, 1.0f, 0.0f}
                 )
        };
    }
    case fra::LightType::Area:
        return fg::TransformComponent{
            .position = {0.0f, 3.5f, 0.0f},
              .scale = {1.0f, 1.0f, 1.0f},
              .rotation = LookDown()
        };
    }
    return fg::TransformComponent{
        .position = {0.0f, 3.0f, 0.0f},
          .scale = {1.0f, 1.0f, 1.0f},
          .rotation = LookDown()
    };
}

fg::RigidBodyComponent HierarchyLayer::makeDefaultRigidBody(fr::Entity entity) const
{
    fg::RigidBodyComponent rigidBody{};
    mRegistry->TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
        fg::PrimitiveType primitive = fg::PrimitiveType::Cube;
        if(!mPrimitives->TryFindPrimitive(mesh.meshId, primitive))
        {
            return;
        }

        switch(primitive)
        {
        case fg::PrimitiveType::Cube:
            rigidBody.shape = fg::ColliderShape::Box;
            break;
        case fg::PrimitiveType::Sphere:
            rigidBody.shape  = fg::ColliderShape::Sphere;
            rigidBody.radius = 0.5f;
            break;
        case fg::PrimitiveType::Capsule:
            rigidBody.shape  = fg::ColliderShape::Capsule;
            rigidBody.radius = 0.5f;
            rigidBody.height = 1.0f;
            break;
        case fg::PrimitiveType::Cylinder:
        case fg::PrimitiveType::Cone:
        case fg::PrimitiveType::Plane:
        case fg::PrimitiveType::Quad:
        case fg::PrimitiveType::Count:
            // Use mesh hull so scale matches the rendered primitive (Plane is 10x10, not 1x1).
            rigidBody.shape = fg::ColliderShape::Mesh;
            break;
        }
    });
    return rigidBody;
}

fg::RigidBodyComponent HierarchyLayer::makeDefaultCharacterRigidBody() const
{
    fg::RigidBodyComponent rigidBody{};
    rigidBody.motion            = fg::BodyMotionType::Dynamic;
    rigidBody.shape             = fg::ColliderShape::Capsule;
    rigidBody.radius            = 0.5f;
    rigidBody.height            = 1.0f;
    rigidBody.mass              = 70.0f;
    rigidBody.collisionLayer    = 1;
    rigidBody.collideWithLayers = 0xffff;
    return rigidBody;
}

void HierarchyLayer::ensureCharacterRigidBody(fr::Entity entity)
{
    if(!mRegistry->HasComponent<fg::RigidBodyComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultCharacterRigidBody());
        fg::TransformUtil::Flush(*mRegistry);
        return;
    }

    mRegistry->TryGetComponents<fg::RigidBodyComponent>(entity, [&](fg::RigidBodyComponent &rb) {
        rb.motion = fg::BodyMotionType::Dynamic;
        if(rb.shape != fg::ColliderShape::Capsule && rb.shape != fg::ColliderShape::Sphere &&
           rb.shape != fg::ColliderShape::Box)
        {
            rb.shape  = fg::ColliderShape::Capsule;
            rb.radius = rb.radius > 0.0f ? rb.radius : 0.5f;
            rb.height = rb.height > 0.0f ? rb.height : 1.0f;
        }
        if(rb.mass <= 0.0f)
        {
            rb.mass = 70.0f;
        }
    });
}

const char *HierarchyLayer::resolveEntityIcon(fr::Entity entity) const
{
    const char *icon = nullptr;
    mRegistry->TryGetComponents<fg::LightComponent>(
        entity, [&](fg::LightComponent &light) { icon = getLightIcon(light.type); });
    if(icon != nullptr)
    {
        return icon;
    }

    if(mRegistry->HasComponent<fg::CameraComponent>(entity))
    {
        return ICON_FG_VIDEO;
    }
    if(mRegistry->HasComponent<fg::AudioListenerComponent>(entity))
    {
        return ICON_FG_MICROPHONE;
    }
    if(mRegistry->HasComponent<fg::AudioSourceComponent>(entity))
    {
        return ICON_FG_VOLUME_UP;
    }
    if(mRegistry->HasComponent<fg::PostProcessComponent>(entity))
    {
        return ICON_FG_LAYERS;
    }
    if(mRegistry->HasComponent<fg::ParticleEmitterComponent>(entity))
    {
        return ICON_FG_STAR;
    }
    if(mRegistry->HasComponent<fg::BillboardComponent>(entity) ||
       mRegistry->HasComponent<fg::BillboardTextComponent>(entity) ||
       mRegistry->HasComponent<fg::HealthBarComponent>(entity))
    {
        return ICON_FG_IMAGE;
    }
    if(mRegistry->HasComponent<fg::PrefabComponent>(entity))
    {
        return ICON_FG_PREFAB;
    }
    if(mRegistry->HasComponent<fg::MeshComponent>(entity))
    {
        return ICON_FG_CUBE;
    }
    if(mRegistry->HasComponent<fg::RigidBodyComponent>(entity))
    {
        return ICON_FG_BOUNDING_BOX;
    }
    return "";
}

void HierarchyLayer::parentNewEntity(fr::Entity entity)
{
    if(!mSelection->HasSelection())
    {
        return;
    }
    const auto parent = mSelection->Get();
    if(parent == entity)
    {
        return;
    }
    mPendingEntityParents.push_back({.entity = entity, .parent = parent});
}

void HierarchyLayer::processPendingEntityParents()
{
    if(mPendingEntityParents.empty())
    {
        return;
    }

    auto pending = std::move(mPendingEntityParents);
    for(const auto &[entity, parent]: pending)
    {
        fg::TransformUtil::Reparent(*mRegistry, entity, parent, false);
    }
}

void HierarchyLayer::duplicateSelection()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    // Deferred: creating entities while the tree is being drawn would move ECS storage.
    mPendingDuplicate.clear();
    for(const auto entity: mSelection->Roots(*mRegistry))
    {
        mPendingDuplicate.push_back(mRegistry->HandleOf(entity));
    }
}

void HierarchyLayer::processPendingDuplicate()
{
    const auto handles = std::exchange(mPendingDuplicate, {});
    if(handles.empty() || mSimulation->IsPlaying())
    {
        return;
    }

    std::vector<fr::Entity> copies;
    for(const auto &handle: handles)
    {
        fr::Entity copy = fr::NullEntity;
        if(mRegistry->IsAlive(handle) &&
           fg::SceneSerializer::DuplicateEntity(*mScene, handle.entity, copy))
        {
            copies.push_back(copy);
        }
    }
    if(copies.empty())
    {
        return;
    }
    mSelection->Clear();
    for(const auto copy: copies)
    {
        mSelection->Add(copy);
    }
}

void HierarchyLayer::handleHierarchyInput()
{
    const ImGuiIO &io = ImGui::GetIO();
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || io.WantTextInput ||
       io.KeyShift || io.KeyAlt)
    {
        return;
    }
    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
    {
        mFocusSearch = true;
        return;
    }
    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false))
    {
        selectAllRows();
        return;
    }
    if(!mSelection->HasSelection())
    {
        return;
    }

    const fr::Entity selected = mSelection->Get();
    if(io.KeyCtrl)
    {
        if(ImGui::IsKeyPressed(ImGuiKey_D, false))
        {
            duplicateSelection();
        }
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_F, false))
    {
        mSelection->RequestFocus(ImGui::GetFrameCount());
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_Delete, false))
    {
        deleteSelection();
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_F2, false) && !mSimulation->IsPlaying() &&
            (mFilter.Empty() || mFilterVisible.contains(selected)))
    {
        nodeToRename = selected;
        // The row may be collapsed or scrolled away.
        mRevealedSelection = SelectionContext::Invalid;
    }
}

void HierarchyLayer::deleteSelection()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    std::vector<fr::EntityHandle> handles;
    std::size_t count  = 0;
    mDeleteKeepsLocked = false;
    for(const auto root: mSelection->Roots(*mRegistry))
    {
        // Children go too, so a locked camera below also protects its ancestors.
        std::vector<fr::Entity> subtree {root};
        bool locked = false;
        for(std::size_t index = 0; index < subtree.size() && !locked; ++index)
        {
            locked              = isEntityLocked(subtree[index]);
            const auto children = mRegistry->Children(subtree[index]);
            subtree.insert(subtree.end(), children.begin(), children.end());
        }
        if(locked)
        {
            mDeleteKeepsLocked = true;
            continue;
        }
        count += subtree.size();
        handles.push_back(mRegistry->HandleOf(root));
    }
    // There is no undo: ask before removing more than the one entity in view.
    (count > 1 ? mConfirmDelete : mPendingDelete) = std::move(handles);
}

void HierarchyLayer::processPendingDelete()
{
    const auto handles = std::exchange(mPendingDelete, {});
    if(handles.empty() || mSimulation->IsPlaying())
    {
        return;
    }

    for(const auto &handle: handles)
    {
        if(!mRegistry->IsAlive(handle))
        {
            continue;
        }
        mSelection->Retain([&](fr::Entity entity) {
            return entity != handle.entity && !mRegistry->IsDescendantOf(entity, handle.entity);
        });
        // DestroyEntity cascades to the whole subtree.
        mRegistry->DestroyEntity(handle.entity);
    }
    fg::TransformUtil::Flush(*mRegistry);
}

void HierarchyLayer::assignLayer(const std::vector<fr::Entity> &entities, std::string_view layer)
{
    // Deferred: the component is added or removed, which moves ECS storage.
    PendingLayerAssignment pending {.layer = std::string(layer)};
    for(const auto entity: entities)
    {
        pending.entities.push_back(mRegistry->HandleOf(entity));
    }
    mPendingLayers.push_back(std::move(pending));
}

void HierarchyLayer::processPendingLayers()
{
    const auto pending = std::exchange(mPendingLayers, {});
    const auto removal = std::exchange(mPendingLayerRemoval, {});
    const bool playing = mSimulation->IsPlaying();
    if(!playing)
    {
        for(const auto &assignment: pending)
        {
            std::vector<fr::Entity> entities;
            for(const auto &handle: assignment.entities)
            {
                if(mRegistry->IsAlive(handle))
                {
                    entities.push_back(handle.entity);
                }
            }
            fg::SceneLayers::Assign(*mRegistry, entities, assignment.layer);
        }
        if(!removal.empty())
        {
            fg::SceneLayers::Remove(*mScene, *mRegistry, removal);
            mCollapsedLayers.erase(removal);
        }
    }
    // Play shows the whole scene, as the published game does.
    fg::SceneLayers::Refresh(*mScene, *mRegistry, !playing);
}

void HierarchyLayer::requestNewLayer(const std::vector<fr::Entity> &entities)
{
    mLayerDialog      = {};
    mLayerDialog.open = true;
    for(const auto entity: entities)
    {
        mLayerDialog.entities.push_back(mRegistry->HandleOf(entity));
    }
}

void HierarchyLayer::drawLayerDialog()
{
    if(mLayerDialog.open && !ImGui::IsPopupOpen(kLayerPopup))
    {
        ImGui::OpenPopup(kLayerPopup);
    }
    if(!ImGui::BeginPopupModal(kLayerPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    const auto close = [&] {
        mLayerDialog = {};
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    };
    if(!mLayerDialog.open || mSimulation->IsPlaying())
    {
        close();
        return;
    }

    if(ImGui::IsWindowAppearing())
    {
        ImGui::SetKeyboardFocusHere();
    }
    Carbon::TextInput("Layer name", "##LayerName", mLayerDialog.name, sizeof(mLayerDialog.name),
                      Carbon::Px(288));
    const std::string name = mLayerDialog.name;
    const bool renaming    = !mLayerDialog.renaming.empty();
    const bool taken       = name != mLayerDialog.renaming &&
                       fg::SceneLayers::Find(*mScene, name) != nullptr;
    const bool blank = name.find_first_not_of(' ') == std::string::npos;
    // Always present, so the dialog does not change size while typing.
    ImGui::PushStyleColor(ImGuiCol_Text,
                          taken ? Carbon::Color().supportError : Carbon::Color().textHelper);
    ImGui::TextUnformatted(taken ? "A layer with this name already exists."
                                 : "Layers only organize the Editor, not the game.");
    ImGui::PopStyleColor();
    ImGui::Dummy({0.0f, Carbon::Px(8)});

    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        close();
        return;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(blank || taken);
    const bool confirmed =
        Carbon::Button(renaming ? "Rename" : "Create", Carbon::ButtonKind::Primary);
    ImGui::EndDisabled();
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                       ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    if((confirmed || enter) && !blank && !taken)
    {
        if(renaming)
        {
            fg::SceneLayers::Rename(*mScene, *mRegistry, mLayerDialog.renaming, name);
            if(mCollapsedLayers.erase(mLayerDialog.renaming) > 0)
            {
                mCollapsedLayers.insert(name);
            }
        }
        else if(fg::SceneLayers::Create(*mScene, name))
        {
            mPendingLayers.push_back({std::move(mLayerDialog.entities), name});
            if(!mPreferences->appearance.hierarchyGroupByLayer)
            {
                // Otherwise the new layer would not show up anywhere.
                mPreferences->appearance.hierarchyGroupByLayer = true;
                PreferencesStore::Save(*mPreferences);
            }
        }
        close();
        return;
    }
    ImGui::EndPopup();
}

void HierarchyLayer::drawMoveToLayerMenu()
{
    if(!ImGui::BeginMenu("Move to Layer", !mSimulation->IsPlaying()))
    {
        return;
    }
    const auto selected = mSelection->Get();
    const auto current  = fg::SceneLayers::LayerOf(*mRegistry, selected);
    const auto topLevel = fg::SceneLayers::TopLevel(*mRegistry, selected);
    const bool single   = mSelection->Count() == 1;
    if(single && topLevel != selected)
    {
        ImGui::TextDisabled("Moves \"%s\" and everything inside",
                            entityNodeName(topLevel).c_str());
        ImGui::Separator();
    }
    for(const auto &layer: mScene->GetLayers())
    {
        ImGui::PushID(layer.name.c_str());
        if(ImGui::MenuItem(layer.name.c_str(), nullptr, single && layer.name == current))
        {
            assignLayer(mSelection->Items(), layer.name);
        }
        ImGui::PopID();
    }
    if(!mScene->GetLayers().empty())
    {
        ImGui::Separator();
    }
    ImGui::PushID("##LayerActions");
    if(ImGui::MenuItem("No Layer", nullptr, single && current.empty()))
    {
        assignLayer(mSelection->Items(), {});
    }
    if(ImGui::MenuItem("New Layer..."))
    {
        requestNewLayer(mSelection->Items());
    }
    ImGui::PopID();
    ImGui::EndMenu();
}

void HierarchyLayer::drawDeleteDialog()
{
    if(!mConfirmDelete.empty() && !ImGui::IsPopupOpen(kDeleteEntityPopup))
    {
        ImGui::OpenPopup(kDeleteEntityPopup);
    }
    if(!ImGui::BeginPopupModal(kDeleteEntityPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    if(mConfirmDelete.empty() || !mRegistry->IsAlive(mConfirmDelete.front()))
    {
        mConfirmDelete.clear();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    if(mConfirmDelete.size() == 1)
    {
        ImGui::Text("Delete \"%s\" and everything inside it?",
                    entityNodeName(mConfirmDelete.front().entity).c_str());
    }
    else
    {
        ImGui::Text("Delete %zu entities and everything inside them?", mConfirmDelete.size());
    }
    if(mDeleteKeepsLocked)
    {
        ImGui::TextUnformatted("The main camera and other locked entities are kept.");
    }
    ImGui::TextUnformatted("This cannot be undone.");
    ImGui::Dummy({0.0f, Carbon::Px(8)});
    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        mConfirmDelete.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(Carbon::Button("Delete", Carbon::ButtonKind::Danger))
    {
        mPendingDelete = std::exchange(mConfirmDelete, {});
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void HierarchyLayer::createPrefabFromSelection()
{
    if(mSimulation->IsPlaying() || !mSelection->HasSelection())
    {
        return;
    }
    requestSavePrefabDialog(mSelection->Get());
}

void HierarchyLayer::requestSavePrefabDialog(fr::Entity entity)
{
    if(mFileDialog.Busy()) return;
    std::string name = "Prefab";
    mRegistry->TryGetComponents<fg::NameComponent>(
        entity, [&](fg::NameComponent &component) { name = component.name; });
    const auto stem = fg::Prefab::SanitizeFileStem(name);
    const auto path = (fg::Prefab::DefaultDirectory(*mAssets) / stem).replace_extension(".prefab");

    mPendingPrefabEntity = mRegistry->HandleOf(entity);

    std::error_code ec;
    std::filesystem::create_directories(fg::Prefab::DefaultDirectory(*mAssets), ec);
    mFileDialog.Show(fra::FileDialogKind::SaveFile, mWindow.get(),
                     kPrefabFilters, path.string(), mAssets->CatalogGeneration(),
                     onPrefabSaveDialog, this);
}

void HierarchyLayer::onPrefabSaveDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<HierarchyLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingPrefabPath = path;
}

void HierarchyLayer::processPendingPrefabSave()
{
    if(!mPendingPrefabPath)
    {
        return;
    }

    auto path = std::move(*mPendingPrefabPath);
    mPendingPrefabPath.reset();
    if(!mRegistry->IsAlive(mPendingPrefabEntity))
    {
        return;
    }
    const auto entity = mPendingPrefabEntity.entity;
    if(path.extension().empty())
    {
        path.replace_extension(".prefab");
    }

    if(fg::Prefab::Save(*mAssets, *mScene, entity, path))
    {
        if(mResources)
        {
            mResources->MarkDirty();
        }
        if(!mRegistry->HasComponent<fg::PrefabComponent>(entity))
        {
            auto relative = mAssets->MakeRelativeToResources(path);
            if(relative.empty())
            {
                relative = path.generic_string();
            }
            mRegistry->AddComponents(entity,
                                     fg::PrefabComponent{.source = relative.generic_string()});
        }
        else
        {
            auto relative = mAssets->MakeRelativeToResources(path);
            mRegistry->TryGetComponents<fg::PrefabComponent>(
                entity, [&](fg::PrefabComponent &prefab) {
                    prefab.source =
                        relative.empty() ? path.generic_string() : relative.generic_string();
                });
        }
    }
}

void HierarchyLayer::createEmptyEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    mRegistry->CreateEntity(
        [this](auto entity, fg::NameComponent &name) {
            std::stringstream entity_name;
            entity_name << "Empty(" << entity << ")";
            name.name = entity_name.str();
            parentNewEntity(entity);
        },
        fg::NameComponent{});
}

void HierarchyLayer::createPrimitiveEntity(fg::PrimitiveType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto *displayName = fg::PrimitiveMeshFactory::GetDisplayName(type);
    const auto meshId       = mPrimitives->GetMesh(type);
    const auto materialId   = mPrimitives->GetDefaultMaterial();

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{.name = displayName}, fg::TransformComponent{},
        fg::MeshComponent{.meshId = meshId}, fg::MaterialComponent{.materialId = materialId});
    parentNewEntity(entity);
}

void HierarchyLayer::createCameraEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Camera"
    },
        fg::TransformComponent{.position = {0.0f, 1.5f, -5.0f}}, fg::CameraComponent{});
    parentNewEntity(entity);
}

void HierarchyLayer::createAudioSourceEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity =
        mRegistry->CreateEntity(fg::NameComponent{.name = "Audio Source"}, fg::TransformComponent{},
                                fg::AudioSourceComponent{});
    parentNewEntity(entity);
}

void HierarchyLayer::createAudioListenerEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity =
        mRegistry->CreateEntity(fg::NameComponent{.name = "Audio Listener"},
                                fg::TransformComponent{}, fg::AudioListenerComponent{});
    parentNewEntity(entity);
}

void HierarchyLayer::createLightEntity(fra::LightType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity =
        mRegistry->CreateEntity(fg::NameComponent{.name = getLightDisplayName(type)},
                                makeDefaultLightTransform(type), makeDefaultLight(type));
    parentNewEntity(entity);
}

void HierarchyLayer::createTerrainEntity()
{
    if(mSimulation->IsPlaying()) return;
    const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = "Terrain"},
                                                fg::TransformComponent{}, fg::TerrainComponent{});
    parentNewEntity(entity);
    mSelection->Select(entity);
}

void HierarchyLayer::addTerrainToSelection()
{
    if(mSimulation->IsPlaying() || !mSelection->HasSelection()) return;
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    if(!mRegistry->HasComponent<fg::TerrainComponent>(entity))
    {
        mTerrain->Reset();
        mRegistry->AddComponents(entity, fg::TerrainComponent{});
    }
}

void HierarchyLayer::createBillboardEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Billboard"
    },
        fg::TransformComponent{.position = {0.0f, 1.0f, 0.0f}}, fg::BillboardComponent{});
    parentNewEntity(entity);
}

void HierarchyLayer::createParticleEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Particles"
    },
        fg::TransformComponent{.position = {0.0f, 0.5f, 0.0f}}, fg::ParticleEmitterComponent{});
    parentNewEntity(entity);
}

void HierarchyLayer::createPostProcessEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    fg::PostProcessComponent fx;
    if(mSelection->HasSelection() &&
       mRegistry->HasComponent<fg::CameraComponent>(mSelection->Get()))
    {
        fx.scope = fg::PostProcessScope::Camera;
    }
    const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = "Post Process"}, fx);
    parentNewEntity(entity);
}

void HierarchyLayer::addRigidBodyToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    // CharacterController requires RigidBody — keep both when CC is present.
    if(!mRegistry->HasComponent<fg::RigidBodyComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultRigidBody(entity));
    }
}

void HierarchyLayer::addCharacterControllerToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    ensureCharacterRigidBody(entity);
    if(hasUserComponentType(kCharacterControllerTypeId))
    {
        addUserComponentToEntity(entity, kCharacterControllerTypeId);
    }
}

void HierarchyLayer::addThirdPersonCameraToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::CameraComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::CameraComponent{});
    }
    if(hasUserComponentType(kThirdPersonCameraTypeId))
    {
        addUserComponentToEntity(entity, kThirdPersonCameraTypeId);
    }
}

void HierarchyLayer::addBillboardToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::BillboardComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::BillboardComponent{});
    }
}

void HierarchyLayer::addParticleEmitterToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::ParticleEmitterComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::ParticleEmitterComponent{});
    }
}

void HierarchyLayer::addHealthBarToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::HealthBarComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::HealthBarComponent{});
    }
}

void HierarchyLayer::addBillboardTextToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::BillboardTextComponent>(entity))
    {
        fg::BillboardTextComponent label{};
        if(mAssets)
        {
            label.fontId = mAssets->DefaultBillboardFontId();
        }
        mRegistry->AddComponents(entity, label);
    }
}

void HierarchyLayer::addPostProcessToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    addPostProcess(mSelection->Get());
}

void HierarchyLayer::addPostProcess(fr::Entity entity)
{
    if(!mRegistry->HasComponent<fg::PostProcessComponent>(entity))
    {
        fg::PostProcessComponent fx;
        if(mRegistry->HasComponent<fg::CameraComponent>(entity))
        {
            fx.scope = fg::PostProcessScope::Camera;
        }
        else if(mRegistry->HasComponent<fg::MaterialComponent>(entity))
        {
            fx.scope    = fg::PostProcessScope::Highlight;
            fx.kind     = fg::PostProcessKind::Outline;
            fx.fragment = fg::PostProcessFragmentPath(fx.kind, {});
            fx.name     = "Outline";
        }
        mRegistry->AddComponents(entity, fx);
    }
}

void HierarchyLayer::addAudioSourceToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::AudioSourceComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::AudioSourceComponent{});
    }
}

void HierarchyLayer::addAudioListenerToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
    if(!mRegistry->HasComponent<fg::AudioListenerComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::AudioListenerComponent{});
    }
}

void HierarchyLayer::addLightToSelection(fra::LightType type)
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    addLightToEntity(mSelection->Get(), type);
}

void HierarchyLayer::addUserComponentToSelection(std::string_view typeId)
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    addUserComponentToEntity(mSelection->Get(), typeId);
}

void HierarchyLayer::addUserComponentToEntity(fr::Entity entity, std::string_view typeId)
{
    if(mSimulation->IsPlaying() || typeId.empty() || !mUserComponents)
    {
        return;
    }

    const auto ops = mUserComponents->Find(typeId);
    if(!ops || !ops->addDefault || !ops->has)
    {
        return;
    }

    if(ops->has(*mRegistry, entity))
    {
        return;
    }

    if(typeId == kCharacterControllerTypeId)
    {
        if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
        {
            mRegistry->AddComponents(entity, fg::TransformComponent{});
        }
        ensureCharacterRigidBody(entity);
    }
    else if(typeId == kThirdPersonCameraTypeId)
    {
        if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
        {
            mRegistry->AddComponents(entity, fg::TransformComponent{});
        }
        if(!mRegistry->HasComponent<fg::CameraComponent>(entity))
        {
            mRegistry->AddComponents(entity, fg::CameraComponent{});
        }
    }

    ops->addDefault(*mRegistry, entity);
    fg::TransformUtil::Flush(*mRegistry);
}

bool HierarchyLayer::hasUserComponentType(std::string_view typeId) const
{
    return mUserComponents && mUserComponents->Has(typeId);
}

void HierarchyLayer::drawModuleAddComponentMenus(fr::Entity entity)
{
    if(!mUserComponents)
    {
        return;
    }

    const auto types = mUserComponents->GetTypes();
    struct ModuleGroup
    {
        std::string id;
        std::string name;
        std::vector<fg::RuntimeComponentOps> components;
    };
    std::vector<ModuleGroup> groups;
    std::map<std::string, std::size_t> indexById;
    for(const auto &ops: types)
    {
        const auto id = ops.moduleId.empty() ? std::string("modules") : ops.moduleId;
        auto found    = indexById.find(id);
        if(found == indexById.end())
        {
            indexById.emplace(id, groups.size());
            groups.push_back(ModuleGroup{
                .id   = id,
                .name = ops.moduleName.empty() ? id : ops.moduleName,
            });
            found = indexById.find(id);
        }
        groups[found->second].components.push_back(ops);
    }
    if(groups.empty())
    {
        return;
    }

    ImGui::Separator();
    for(const auto &group: groups)
    {
        ImGui::PushID(group.id.c_str());
        if(ImGui::BeginMenu(group.name.c_str()))
        {
            for(const auto &ops: group.components)
            {
                ImGui::PushID(ops.typeId.c_str());
                const bool alreadyHas = ops.has && ops.has(*mRegistry, entity);
                ImGui::BeginDisabled(alreadyHas);
                const auto label =
                    ops.fields.empty() ? std::format("{} (tag)", ops.displayName) : ops.displayName;
                if(ImGui::MenuItem(label.c_str()))
                {
                    addUserComponentToEntity(entity, ops.typeId);
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndMenu();
        }
        ImGui::PopID();
    }
}

void HierarchyLayer::addLightToEntity(fr::Entity entity, fra::LightType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultLightTransform(type));
    }
    if(!mRegistry->HasComponent<fg::LightComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultLight(type));
    }
    else
    {
        mRegistry->TryGetComponents<fg::LightComponent>(
            entity, [type](fg::LightComponent &light) { light.type = type; });
    }
}

bool HierarchyLayer::isEntityLocked(fr::Entity entity) const
{
    if(mScene->IsMainCamera(entity))
    {
        return true;
    }

    bool locked = false;
    mRegistry->TryGetComponents<fg::CameraComponent>(
        entity, [&locked](fg::CameraComponent &camera) { locked = camera.locked; });
    return locked;
}

void HierarchyLayer::setPrimaryCamera(fr::Entity entity)
{
    mRegistry->CreateMutation()->Each([entity](fr::Entity candidate, fg::CameraComponent &camera) {
        camera.primary = (candidate == entity);
    });
}

void HierarchyLayer::drawTextureSlot(const char *label, PendingTextureSlot slot,
                                     std::optional<std::uint32_t> &textureId, bool &changed)
{
    std::string pathLabel = "(none)";
    if(textureId)
    {
        if(mTexturePathLabelCatalogSize != mAssets->GetTextures().size())
        {
            mTexturePathLabels.clear();
            mTexturePathLabelCatalogSize = mAssets->GetTextures().size();
        }
        if(const auto it = mTexturePathLabels.find(*textureId);
           it != mTexturePathLabels.end())
        {
            pathLabel = it->second;
        }
        else
        {
            std::string path;
            if(mAssets->TryGetTexturePath(*textureId, path))
            {
                pathLabel = path;
            }
            else
            {
                pathLabel = std::format("id {}", *textureId);
            }
            mTexturePathLabels[*textureId] = pathLabel;
        }
    }

    ImGui::PushID(label);
    ImGui::Text("%s", label);
    ImGui::SameLine();
    ImGui::TextDisabled("%s", pathLabel.c_str());
    if(ImGui::Button("Import..."))
    {
        requestTextureForSlot(slot);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!textureId.has_value());
    if(ImGui::Button("Clear"))
    {
        textureId.reset();
        changed = true;
    }
    ImGui::EndDisabled();

    if(ImGui::BeginCombo("##pick", "From library..."))
    {
        const auto &textures = mAssets->GetTextures();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(textures.size()));
        while(clipper.Step())
        {
            for(int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
            {
                const auto &texture  = textures[static_cast<std::size_t>(i)];
                const bool selected = textureId && *textureId == texture.textureId;
                if(ImGui::Selectable(texture.relativePath.c_str(), selected))
                {
                    textureId = texture.textureId;
                    changed   = true;
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

void HierarchyLayer::requestTextureForSlot(PendingTextureSlot slot)
{
    if(mFileDialog.Busy()) return;
    mPendingTextureSlot   = slot;
    mPendingTextureEntity = mRegistry->HandleOf(mSelection->Get());
    mPendingTexturePath.reset();

    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     kTextureFilters, {}, mAssets->CatalogGeneration(), onTextureDialog, this);
}

void HierarchyLayer::onTextureDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<HierarchyLayer *>(userdata);
    if(path.empty())
    {
        self->mPendingTextureSlot = PendingTextureSlot::None;
        return;
    }

    self->mPendingTexturePath = path;
}

void HierarchyLayer::processPendingTextureImport()
{
    if(mPendingTextureSlot == PendingTextureSlot::None || !mPendingTexturePath)
    {
        return;
    }
    const auto slot = std::exchange(mPendingTextureSlot, PendingTextureSlot::None);
    const auto path = std::move(*mPendingTexturePath);
    mPendingTexturePath.reset();

    if(!mRegistry->IsAlive(mPendingTextureEntity) || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mPendingTextureEntity.entity;

    const auto texture = mAssets->ImportTexture(path);
    if(!texture)
    {
        return;
    }

    mRegistry->TryGetComponents<fg::MaterialComponent>(
        entity, [&](fg::MaterialComponent &material) {
            if(material.materialId == mPrimitives->GetDefaultMaterial() ||
               mAssets->IsSharedMaterial(material.materialId))
            {
                material.materialId =
                    mAssets->DuplicateMaterial(material.materialId, "Unique Material");
            }

            auto info = mPrimitives->GetMaterialCreateInfo(material.materialId);
            switch(slot)
            {
            case PendingTextureSlot::Albedo:
                info.albedo = fg::AsTextureHandle(texture->textureId);
                break;
            case PendingTextureSlot::Normal:
                info.normal = fg::AsTextureHandle(texture->textureId);
                break;
            case PendingTextureSlot::Roughness:
                info.roughness = fg::AsTextureHandle(texture->textureId);
                break;
            case PendingTextureSlot::Emissive:
                info.emissive = fg::AsTextureHandle(texture->textureId);
                break;
            case PendingTextureSlot::Metalness:
                info.metalness = fg::AsTextureHandle(texture->textureId);
                break;
            case PendingTextureSlot::Occlusion:
                info.occlusion = fg::AsTextureHandle(texture->textureId);
                break;
            case PendingTextureSlot::Billboard:
            case PendingTextureSlot::Particle:
            case PendingTextureSlot::None:
                break;
            }
            mPrimitives->UpdateMaterial(material.materialId, info);
        });

    if(slot == PendingTextureSlot::Billboard)
    {
        mRegistry->TryGetComponents<fg::BillboardComponent>(
            entity,
            [&](fg::BillboardComponent &billboard) { billboard.textureId = texture->textureId; });
    }
    if(slot == PendingTextureSlot::Particle)
    {
        mRegistry->TryGetComponents<fg::ParticleEmitterComponent>(
            entity, [&](fg::ParticleEmitterComponent &particles) {
                particles.textureId = texture->textureId;
            });
    }
}

void HierarchyLayer::onUpdate()
{
    // Stop recreates every entity with new ids: a group left selected would mean others.
    const bool playing = mSimulation->IsPlaying();
    if(std::exchange(mWasPlaying, playing) != playing && mSelection->Count() > 1)
    {
        mSelection->Clear();
    }
    if(mSelection->Count() > 1)
    {
        mSelection->Retain([this](fr::Entity entity) { return mRegistry->IsAlive(entity); });
    }

    mFileDialog.Poll(mAssets->CatalogGeneration());
    processPendingTextureImport();
    processPendingPrefabSave();
    processPendingEntityParents();
    processPendingDuplicate();
    processPendingDelete();
    processPendingLayers();
}

void HierarchyLayer::drawEntityAndComponentMenus()
{
    if(ImGui::BeginMenu("Entity"))
    {
        drawEntityMenuItems();
        ImGui::EndMenu();
    }
    drawComponentMenu();
}

void HierarchyLayer::drawEntityMenuItems()
{
    ImGui::BeginDisabled(mSimulation->IsPlaying());
    if(ImGui::MenuItem("Create Empty"))
    {
        createEmptyEntity();
    }
    if(ImGui::BeginMenu("Create Geometry"))
    {
        using fg::PrimitiveType;
        for(auto type: {PrimitiveType::Cube, PrimitiveType::Sphere, PrimitiveType::Capsule,
                        PrimitiveType::Cylinder, PrimitiveType::Cone, PrimitiveType::Plane,
                        PrimitiveType::Quad})
        {
            if(ImGui::MenuItem(fg::PrimitiveMeshFactory::GetDisplayName(type)))
            {
                createPrimitiveEntity(type);
            }
        }
        ImGui::EndMenu();
    }
    ImGui::SeparatorText("Rendering");
    if(ImGui::MenuItem("Create Camera"))
    {
        createCameraEntity();
    }
    if(ImGui::MenuItem("Create Terrain"))
    {
        createTerrainEntity();
    }
    if(ImGui::BeginMenu(ICON_FG_LIGHT " Create Light"))
    {
        for(auto type: {fra::LightType::Point, fra::LightType::Directional, fra::LightType::Spot,
                        fra::LightType::Area})
        {
            const auto label = std::format("{} {}", getLightIcon(type), getLightDisplayName(type));
            if(ImGui::MenuItem(label.c_str()))
            {
                createLightEntity(type);
            }
        }
        ImGui::EndMenu();
    }
    if(ImGui::MenuItem(ICON_FG_IMAGE " Create Billboard"))
    {
        createBillboardEntity();
    }
    if(ImGui::MenuItem(ICON_FG_STAR " Create Particles"))
    {
        createParticleEntity();
    }
    if(ImGui::MenuItem(ICON_FG_LAYERS " Create Post Process"))
    {
        createPostProcessEntity();
    }
    ImGui::SeparatorText("Audio");
    if(ImGui::MenuItem(ICON_FG_VOLUME_UP " Create Audio Source"))
    {
        createAudioSourceEntity();
    }
    if(ImGui::MenuItem(ICON_FG_MICROPHONE " Create Audio Listener"))
    {
        createAudioListenerEntity();
    }
    ImGui::Separator();
    if(ImGui::MenuItem(ICON_FG_PREFAB " Create Prefab from Selection", nullptr, false,
                       mSelection->HasSelection()))
    {
        createPrefabFromSelection();
    }
    ImGui::EndDisabled();
}

void HierarchyLayer::drawComponentMenu()
{
    if(ImGui::BeginMenu("Component"))
    {
        ImGui::BeginDisabled(mActiveComponentKind.empty() || !mSelection->HasSelection() ||
                             mSimulation->IsPlaying());
        if(ImGui::MenuItem("Copy Component", "Ctrl+C"))
        {
            copyActiveComponent();
        }
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!canPasteComponent());
        if(ImGui::MenuItem("Paste Component", "Ctrl+V"))
        {
            pasteComponent();
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        if(ImGui::BeginMenu("Add Component",
                            mSelection->HasSelection() && !mSimulation->IsPlaying()))
        {
            ImGui::SeparatorText("General");
            const auto entity = mSelection->Get();
            if(ImGui::MenuItem("Transform"))
            {
                if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
                {
                    mRegistry->AddComponents(entity, fg::TransformComponent{});
                }
            }

            if(ImGui::MenuItem("Animator"))
            {
                if(!mRegistry->HasComponent<fg::AnimatorComponent>(entity))
                {
                    fg::AnimatorComponent animator{};
                    animator.modelSource = ResolveAnimatorModelSource(*mAssets, entity, *mRegistry);
                    mRegistry->AddComponents(entity, std::move(animator));
                }
            }

            ImGui::SeparatorText("Physics");
            if(ImGui::MenuItem("Rigid Body"))
            {
                addRigidBodyToSelection();
            }
            drawNavigationMenu(entity);
            ImGui::SeparatorText("Rendering");
            if(ImGui::MenuItem("Mesh"))
            {
                if(!mRegistry->HasComponent<fg::MeshComponent>(entity))
                {
                    mRegistry->AddComponents(
                        entity,
                        fg::MeshComponent{.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)});
                }
                if(!mRegistry->HasComponent<fg::MaterialComponent>(entity))
                {
                    mRegistry->AddComponents(
                        entity,
                        fg::MaterialComponent{.materialId = mPrimitives->GetDefaultMaterial()});
                }
            }

            if(ImGui::MenuItem("Material"))
            {
                if(!mRegistry->HasComponent<fg::MaterialComponent>(entity))
                {
                    mRegistry->AddComponents(
                        entity,
                        fg::MaterialComponent{.materialId = mPrimitives->GetDefaultMaterial()});
                }
            }

            if(ImGui::MenuItem("Camera"))
            {
                if(!mRegistry->HasComponent<fg::CameraComponent>(entity))
                {
                    mRegistry->AddComponents(entity, fg::CameraComponent{});
                }
            }

            if(ImGui::MenuItem("Terrain", nullptr, false,
                               !mRegistry->HasComponent<fg::TerrainComponent>(entity)))
            {
                addTerrainToSelection();
            }

            if(ImGui::BeginMenu(ICON_FG_IMAGE " Billboards"))
            {
                if(ImGui::MenuItem("Billboard"))
                {
                    addBillboardToSelection();
                }
                if(ImGui::MenuItem("Billboard Text"))
                {
                    addBillboardTextToSelection();
                }
                if(ImGui::MenuItem("Health Bar"))
                {
                    addHealthBarToSelection();
                }
                ImGui::EndMenu();
            }
            if(ImGui::MenuItem("Particle Emitter"))
            {
                addParticleEmitterToSelection();
            }
            if(ImGui::MenuItem("Post Process"))
            {
                addPostProcessToSelection();
            }
            if(ImGui::BeginMenu(ICON_FG_LIGHT " Light"))
            {
                for(auto type: {fra::LightType::Point, fra::LightType::Directional,
                                fra::LightType::Spot, fra::LightType::Area})
                {
                    const auto label =
                        std::format("{} {}", getLightIcon(type), getLightDisplayName(type));
                    if(ImGui::MenuItem(label.c_str()))
                    {
                        addLightToSelection(type);
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::SeparatorText("Audio");
            if(ImGui::MenuItem(ICON_FG_VOLUME_UP " Audio Source"))
            {
                addAudioSourceToSelection();
            }
            if(ImGui::MenuItem(ICON_FG_MICROPHONE " Audio Listener"))
            {
                addAudioListenerToSelection();
            }
            drawModuleAddComponentMenus(entity);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
}

void HierarchyLayer::drawHierarchyToolbar()
{
    const auto &style       = ImGui::GetStyle();
    const float optionWidth = ImGui::CalcTextSize(ICON_FG_SETTINGS_ADJUST).x +
                              style.FramePadding.x * 2.0f + style.ItemSpacing.x;
    if(std::exchange(mFocusSearch, false))
    {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-optionWidth);
    ImGui::InputTextWithHint("##HierarchySearch", ICON_FG_SEARCH " Search",
                             mSearch, sizeof(mSearch), ImGuiInputTextFlags_EscapeClearsAll);
    // Mouse only: keyboard focus would show it over the results.
    if(!ImGui::IsItemActive() &&
       ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_NoNavOverride))
    {
        ImGui::SetTooltip("Words match the name; t:light, t:mesh... match components.\n"
                          "Ctrl+F to search, Esc to clear.");
    }

    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_SETTINGS_ADJUST "##HierarchyOptions"))
    {
        ImGui::OpenPopup("##HierarchyOptionsPopup");
    }
    ImGui::SetItemTooltip("Filter, sort and layers");
    if(ImGui::BeginPopup("##HierarchyOptionsPopup"))
    {
        if(ImGui::MenuItem("Sort by Name", nullptr, mPreferences->appearance.hierarchySortByName))
        {
            mPreferences->appearance.hierarchySortByName =
                !mPreferences->appearance.hierarchySortByName;
            PreferencesStore::Save(*mPreferences);
        }
        if(ImGui::MenuItem("Group by Layer", nullptr,
                           mPreferences->appearance.hierarchyGroupByLayer))
        {
            mPreferences->appearance.hierarchyGroupByLayer =
                !mPreferences->appearance.hierarchyGroupByLayer;
            PreferencesStore::Save(*mPreferences);
        }
        if(ImGui::MenuItem("New Layer...", nullptr, false, !mSimulation->IsPlaying()))
        {
            requestNewLayer({});
        }
        if(ImGui::MenuItem("Collapse All"))
        {
            collapseAll();
        }
        ImGui::SeparatorText("Show only");
        drawSearchTypeMenus();
        ImGui::EndPopup();
    }
}

void HierarchyLayer::drawSearchTypeMenus()
{
    const auto current  = EditorHierarchy::Filter::Parse(mSearch);
    const auto drawType = [&](const char *label, std::string_view type) {
        // Several types can be picked in a row.
        ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
        if(ImGui::MenuItem(label, nullptr, current.HasType(type)))
        {
            const auto query = EditorHierarchy::Filter::ToggleType(mSearch, type);
            if(query.size() < sizeof(mSearch))
            {
                std::snprintf(mSearch, sizeof(mSearch), "%s", query.c_str());
            }
        }
        ImGui::PopItemFlag();
    };
    for(const auto &type: kHierarchyTypes)
    {
        drawType(type.label, type.key);
    }

    // Gameplay components, one submenu per module as in Add Component.
    std::map<std::string, std::vector<const fg::RuntimeComponentOps *>> modules;
    for(const auto &ops: mUserComponents->GetTypesRef())
    {
        modules[ops.moduleName.empty() ? ops.moduleId : ops.moduleName].push_back(&ops);
    }
    if(!modules.empty())
    {
        ImGui::Separator();
    }
    for(auto &[module, components]: modules)
    {
        std::ranges::sort(components, {}, &fg::RuntimeComponentOps::displayName);
        ImGui::PushID(module.c_str());
        if(ImGui::BeginMenu(module.empty() ? "Modules" : module.c_str()))
        {
            for(const auto *ops: components)
            {
                ImGui::PushID(ops->typeId.c_str());
                drawType(ops->displayName.c_str(), ops->displayName);
                ImGui::PopID();
            }
            ImGui::EndMenu();
        }
        ImGui::PopID();
    }
}

std::vector<std::string> HierarchyLayer::knownTypeKeys() const
{
    std::vector<std::string> keys;
    for(const auto &type: kHierarchyTypes)
    {
        keys.emplace_back(type.key);
    }
    for(const auto &ops: mUserComponents->GetTypesRef())
    {
        keys.push_back(EditorHierarchy::TypeKey(ops.displayName));
    }
    return keys;
}

std::vector<std::string> HierarchyLayer::entityTypeKeys(fr::Entity entity) const
{
    std::vector<std::string> keys;
    for(const auto &type: kHierarchyTypes)
    {
        if(type.has(*mRegistry, entity))
        {
            keys.emplace_back(type.key);
        }
    }
    for(const auto &ops: mUserComponents->GetTypesRef())
    {
        if(ops.has && ops.has(*mRegistry, entity))
        {
            keys.push_back(EditorHierarchy::TypeKey(ops.displayName));
        }
    }
    return keys;
}

void HierarchyLayer::updateFilterResults()
{
    mFilter = EditorHierarchy::Filter::Parse(mSearch);
    mFilterMatches.clear();
    mFilterVisible.clear();
    if(mFilter.Empty())
    {
        return;
    }

    const auto knownTypes = mFilter.types.empty() ? std::vector<std::string> {} : knownTypeKeys();
    std::vector<fr::Entity> candidates;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(mFilter.MatchesName(name.name))
        {
            candidates.push_back(entity);
        }
    });
    for(const auto entity: candidates)
    {
        if(!mFilter.types.empty() && !mFilter.MatchesTypes(entityTypeKeys(entity), knownTypes))
        {
            continue;
        }
        mFilterMatches.insert(entity);
        for(fr::Entity it = entity; it != fr::NullEntity && mFilterVisible.insert(it).second;
            it            = mRegistry->GetParent(it))
        {
        }
    }
}

std::vector<HierarchyLayer::HierarchyRow> HierarchyLayer::hierarchyRows(
    const std::vector<fr::Entity> &siblings, const std::string &parentPath) const
{
    struct SortedRow
    {
        std::string key;
        HierarchyRow row;
    };
    const bool sorted = mPreferences->appearance.hierarchySortByName;
    std::vector<SortedRow> rows;
    rows.reserve(siblings.size());
    std::unordered_map<std::string, int> seen;
    for(const auto entity: siblings)
    {
        const auto name = entityNodeName(entity);
        auto path       = childNodePath(parentPath, name, seen);
        if(mFilter.Empty() || mFilterVisible.contains(entity))
        {
            rows.push_back({sorted ? EditorHierarchy::FoldCase(name) : std::string {},
                            {entity, std::move(path)}});
        }
    }
    if(sorted)
    {
        std::ranges::stable_sort(rows, EditorHierarchy::NaturalLess, &SortedRow::key);
    }

    std::vector<HierarchyRow> result;
    result.reserve(rows.size());
    for(auto &sortedRow: rows)
    {
        result.push_back(std::move(sortedRow.row));
    }
    return result;
}

void HierarchyLayer::clickRow(fr::Entity entity)
{
    const ImGuiIO &io = ImGui::GetIO();
    const auto from   = std::ranges::find(mVisibleRows, mRangeAnchor);
    const auto to     = std::ranges::find(mVisibleRows, entity);
    if(io.KeyShift && from != mVisibleRows.end() && to != mVisibleRows.end())
    {
        if(!io.KeyCtrl)
        {
            mSelection->Clear();
        }
        for(auto it = std::min(from, to); it <= std::max(from, to); ++it)
        {
            mSelection->Add(*it);
        }
        // The clicked end is active; the anchor stays for the next Shift+click.
        mSelection->Add(entity);
    }
    else
    {
        if(io.KeyCtrl)
        {
            mSelection->Toggle(entity);
        }
        else
        {
            mSelection->Select(entity);
        }
        mRangeAnchor = entity;
    }
    selectionChangedInPanel(entity);
}

void HierarchyLayer::selectForMenu(fr::Entity entity)
{
    if(mSelection->Contains(entity))
    {
        mSelection->Add(entity);
    }
    else
    {
        mSelection->Select(entity);
        mRangeAnchor = entity;
    }
    selectionChangedInPanel(entity);
}

void HierarchyLayer::selectAllRows()
{
    mSelection->Clear();
    for(const auto entity: mVisibleRows)
    {
        mSelection->Add(entity);
    }
    // Every row is in view already: do not scroll to the last one.
    mRevealedSelection = mSelection->Get();
}

void HierarchyLayer::selectionChangedInPanel(fr::Entity clicked)
{
    if(mSelection->Get() != clicked)
    {
        // Ctrl+click removed the row and made another one active; do not scroll to it.
        mRevealedSelection = mSelection->Get();
    }
    mSelectedInPanel = mSelection->Get() != mRevealedSelection;
}

void HierarchyLayer::reparentDragged(fr::Entity dragged, fr::Entity parent)
{
    const auto entities = mSelection->Contains(dragged) ? mSelection->Roots(*mRegistry)
                                                        : std::vector<fr::Entity> {dragged};
    for(const auto entity: entities)
    {
        // An entity leaving its parent stays in the layer it was in.
        const auto layer = fg::SceneLayers::LayerOf(*mRegistry, entity);
        if(fg::TransformUtil::Reparent(*mRegistry, entity, parent, true) &&
           parent == fr::NullEntity)
        {
            assignLayer({entity}, layer);
        }
    }
}

void HierarchyLayer::collapseAll()
{
    mExpandedPaths.clear();
    mAutoExpandedPaths.clear();
    if(mPreferences->appearance.hierarchyGroupByLayer)
    {
        mCollapsedLayers.insert("");
        for(const auto &layer: mScene->GetLayers())
        {
            mCollapsedLayers.insert(layer.name);
        }
    }
}

void HierarchyLayer::drawRows(const std::vector<HierarchyRow> &rows)
{
    for(const auto &row: rows)
    {
        mRegistry->TryGetComponents<fg::NameComponent>(row.entity, [&](fg::NameComponent &name) {
            drawEntityNode(row.entity, name, row.path);
        });
    }
}

void HierarchyLayer::drawRowsByLayer(std::vector<HierarchyRow> rows)
{
    std::unordered_map<std::string, std::vector<HierarchyRow>> groups;
    for(auto &row: rows)
    {
        groups[fg::SceneLayers::LayerOf(*mRegistry, row.entity)].push_back(std::move(row));
    }
    // While searching, only groups with results.
    const bool all = mFilter.Empty();
    for(auto &layer: mScene->GetLayers())
    {
        const auto &members = groups[layer.name];
        if(all || !members.empty())
        {
            drawLayerGroup(&layer, members);
        }
    }
    const auto &rest = groups[{}];
    if(all || !rest.empty())
    {
        drawLayerGroup(nullptr, rest);
    }
}

void HierarchyLayer::drawLayerGroup(fg::SceneLayer *layer, const std::vector<HierarchyRow> &rows)
{
    const std::string name = layer != nullptr ? layer->name : std::string {};
    const bool filtering   = !mFilter.Empty();
    const bool expanded    = filtering || !mCollapsedLayers.contains(name);
    const bool playing     = mSimulation->IsPlaying();
    const bool dimmed      = layer == nullptr || (!layer->visible && !playing);

    // The name gives way to the buttons at the right edge.
    const auto &style       = ImGui::GetStyle();
    const float buttonWidth = ImGui::CalcTextSize(ICON_FG_VIEW).x + EditorUiScale::S(8.0f);
    const float buttons     = buttonWidth * 2.0f + style.ItemInnerSpacing.x;
    const auto count        = std::format(" ({})", rows.size());
    const float available   = ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing() -
                            ImGui::CalcTextSize(ICON_FG_LAYERS " ").x -
                            ImGui::CalcTextSize(count.c_str()).x - buttons;
    const auto label = elideText(layer != nullptr ? name : "No Layer", available);

    ImGui::PushID("##Layer");
    ImGui::PushID(name.c_str());
    ImGui::SetNextItemOpen(expanded, ImGuiCond_Always);
    if(dimmed)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().textHelper);
    }
    const bool opened = ImGui::TreeNodeEx(
        "##Header", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap,
        ICON_FG_LAYERS " %s%s", label.c_str(), count.c_str());
    if(dimmed)
    {
        ImGui::PopStyleColor();
    }
    if(!filtering && opened != expanded)
    {
        if(opened)
        {
            mCollapsedLayers.erase(name);
        }
        else
        {
            mCollapsedLayers.insert(name);
        }
    }

    const ImVec2 rowMin = ImGui::GetItemRectMin();
    const ImVec2 rowMax = ImGui::GetItemRectMax();
    if(!playing && ImGui::BeginDragDropTarget())
    {
        if(const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(kDragPayloadId))
        {
            const auto dragged = *static_cast<const fr::Entity *>(payload->Data);
            assignLayer(mSelection->Contains(dragged) ? mSelection->Items()
                                                      : std::vector<fr::Entity> {dragged},
                        name);
        }
        ImGui::EndDragDropTarget();
    }
    if(layer != nullptr)
    {
        if(label != name)
        {
            ImGui::SetItemTooltip("%s", name.c_str());
        }
        drawLayerMenu(*layer, rows);

        ImGui::SameLine();
        ImGui::SetCursorScreenPos({rowMax.x - buttons, rowMin.y});
        ImGui::BeginDisabled(playing);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0.0f, 0.0f});
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0.5f, 0.5f});
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        const auto toggle = [&](const char *id, const char *icon, const char *tooltip,
                                bool changed) {
            // A layer in its usual state keeps quiet icons.
            ImGui::PushStyleColor(ImGuiCol_Text, changed ? Carbon::Color().textPrimary
                                                         : Carbon::Color().textHelper);
            ImGui::PushID(id);
            const bool clicked = ImGui::Button(icon, {buttonWidth, rowMax.y - rowMin.y});
            ImGui::PopID();
            ImGui::PopStyleColor();
            ImGui::SetItemTooltip("%s", tooltip);
            return clicked;
        };
        if(toggle("##Visible", layer->visible ? ICON_FG_VIEW : ICON_FG_VIEW_OFF,
                  layer->visible ? "Hide in the viewport (Play still shows it)"
                                 : "Show in the viewport",
                  !layer->visible))
        {
            layer->visible = !layer->visible;
        }
        ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
        if(toggle("##Locked", layer->locked ? ICON_FG_LOCKED : ICON_FG_UNLOCKED,
                  layer->locked ? "Allow selecting in the viewport"
                                : "Ignore clicks in the viewport",
                  layer->locked))
        {
            layer->locked = !layer->locked;
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        ImGui::EndDisabled();
    }

    if(opened)
    {
        drawRows(rows);
        ImGui::TreePop();
    }
    ImGui::PopID();
    ImGui::PopID();
}

void HierarchyLayer::drawLayerMenu(fg::SceneLayer &layer, const std::vector<HierarchyRow> &rows)
{
    if(!ImGui::BeginPopupContextItem("##LayerMenu"))
    {
        return;
    }
    if(ImGui::MenuItem("Select Entities", nullptr, false, !rows.empty()))
    {
        mSelection->Clear();
        for(const auto &row: rows)
        {
            mSelection->Add(row.entity);
        }
        // Keep the list where it is.
        mRevealedSelection = mSelection->Get();
    }
    ImGui::Separator();
    ImGui::BeginDisabled(mSimulation->IsPlaying());
    if(ImGui::MenuItem("Hide Other Layers"))
    {
        for(auto &other: mScene->GetLayers())
        {
            other.visible = &other == &layer;
        }
    }
    if(ImGui::MenuItem("Show All Layers"))
    {
        for(auto &other: mScene->GetLayers())
        {
            other.visible = true;
        }
    }
    ImGui::Separator();
    if(ImGui::MenuItem("New Layer..."))
    {
        requestNewLayer({});
    }
    if(ImGui::MenuItem("Rename..."))
    {
        mLayerDialog          = {};
        mLayerDialog.open     = true;
        mLayerDialog.renaming = layer.name;
        std::snprintf(mLayerDialog.name, sizeof(mLayerDialog.name), "%s", layer.name.c_str());
    }
    if(ImGui::MenuItem("Delete Layer"))
    {
        mPendingLayerRemoval = layer.name;
    }
    ImGui::SetItemTooltip("Its entities stay in the scene, without a layer");
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void HierarchyLayer::drawHierarchyTree()
{
    // Clear empty-space selection on release so mouse-down can start a drag without
    // wiping the Components panel target mid-gesture.
    if(ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsWindowHovered() &&
       !ImGui::IsAnyItemHovered() && !mHierarchyEntityDragActive && !ImGui::GetIO().KeyCtrl &&
       !ImGui::GetIO().KeyShift)
    {
        mSelection->Clear();
    }

    std::vector<fr::Entity> roots;
    roots.reserve(128);
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &) {
        if(mRegistry->GetParent(entity) == fr::NullEntity) roots.push_back(entity);
    });
    if(mFilter.Empty())
    {
        revealSelectionInHierarchy(roots);
    }
    else
    {
        // Reveal the selection in the full tree once the search is cleared.
        mRevealedSelection = SelectionContext::Invalid;
        if(mFilterMatches.empty())
        {
            ImGui::TextDisabled("No entities found");
        }
    }

    // No ImGuiListClipper here: expanded subtrees make rows taller than one line, which the
    // clipper assumes away, so it would skip rows and break the scroll range.
    mDrawnRows.clear();
    if(mPreferences->appearance.hierarchyGroupByLayer)
    {
        drawRowsByLayer(hierarchyRows(roots, {}));
    }
    else
    {
        drawRows(hierarchyRows(roots, {}));
    }

    mVisibleRows.swap(mDrawnRows);

    if(ImGui::BeginPopupContextWindow("##HierarchyContext", ImGuiPopupFlags_NoOpenOverItems))
    {
        drawEntityMenuItems();
        ImGui::Separator();
        if(ImGui::MenuItem("New Layer...", nullptr, false, !mSimulation->IsPlaying()))
        {
            requestNewLayer({});
        }
        if(ImGui::MenuItem("Collapse All"))
        {
            collapseAll();
        }
        ImGui::EndPopup();
    }
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x,
                        std::max(EditorUiScale::S(24.0f), ImGui::GetContentRegionAvail().y)));
    if(ImGui::BeginDragDropTarget())
    {
        if(const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(kDragPayloadId))
        {
            const auto child = *static_cast<const fr::Entity *>(payload->Data);
            reparentDragged(child, fr::NullEntity);
        }
        ImGui::EndDragDropTarget();
    }

    if(ImGui::IsMouseReleased(ImGuiMouseButton_Left))
    {
        mHierarchyEntityDragActive = false;
    }
}

void HierarchyLayer::onGui()
{
    const auto hierarchyTitle  = EditorDock::WindowId("Hierarchy");
    const auto componentsTitle = EditorDock::WindowId("Components");

    ImGui::Begin(hierarchyTitle.c_str());
    handleHierarchyInput();

    drawHierarchyToolbar();
    updateFilterResults();
    if(ImGui::BeginChild("##HierarchyTree"))
    {
        drawHierarchyTree();
    }
    ImGui::EndChild();
    drawDeleteDialog();
    drawLayerDialog();

    ImGui::End();

    ImGui::Begin(componentsTitle.c_str());

    if(mSelection->HasSelection())
    {
        drawComponents();
        handleComponentClipboardInput();

        if(ImGui::BeginPopupContextWindow("##ComponentsPanelCtx", ImGuiPopupFlags_NoOpenOverItems))
        {
            ImGui::BeginDisabled(!canPasteComponent());
            if(ImGui::MenuItem("Paste Component", "Ctrl+V"))
            {
                pasteComponent();
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
    }

    ImGui::End();
}

void HierarchyLayer::copyComponent(std::string_view kind)
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    if(ComponentClipboard::Copy(*mScene, mSelection->Get(), kind))
    {
        mActiveComponentKind = std::string{kind};
    }
}

void HierarchyLayer::pasteComponent()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const fr::Entity entity = mSelection->Get();
    ensureTransformForPaste(entity);
    (void)ComponentClipboard::Paste(*mScene, entity);
    fg::TransformUtil::Flush(*mRegistry);
}

void HierarchyLayer::copyActiveComponent()
{
    if(mActiveComponentKind.empty())
    {
        return;
    }
    copyComponent(mActiveComponentKind);
}

bool HierarchyLayer::canPasteComponent() const
{
    return !mSimulation->IsPlaying() && mSelection->HasSelection() && ComponentClipboard::HasData();
}

void HierarchyLayer::drawComponentContextMenu(std::string_view kind)
{
    ImGui::PushID(kind.data(), kind.data() + kind.size());
    if(ImGui::BeginPopupContextItem("##ComponentCtx"))
    {
        mActiveComponentKind = std::string{kind};

        if(ImGui::MenuItem("Copy Component", "Ctrl+C"))
        {
            copyComponent(kind);
        }

        ImGui::BeginDisabled(!canPasteComponent());
        if(ImGui::MenuItem("Paste Component", "Ctrl+V"))
        {
            pasteComponent();
        }
        ImGui::EndDisabled();

        ImGui::EndPopup();
    }
    else if(ImGui::IsItemClicked(ImGuiMouseButton_Left))
    {
        mActiveComponentKind = std::string{kind};
    }
    ImGui::PopID();
}

bool HierarchyLayer::drawComponentHeader(const char *label, std::string_view kind, bool *open)
{
    const bool expanded =
        open != nullptr ? ImGui::CollapsingHeader(label, open, ImGuiWindowFlags_ChildWindow)
                        : ImGui::CollapsingHeader(label, nullptr, ImGuiWindowFlags_ChildWindow);
    drawComponentContextMenu(kind);
    return expanded;
}

bool HierarchyLayer::entityHasVisibleComponents(fr::Entity entity) const
{
    if(mRegistry->HasComponent<fg::TransformComponent>(entity) ||
       mRegistry->HasComponent<fg::CameraComponent>(entity) ||
       mRegistry->HasComponent<fg::LightComponent>(entity) ||
       mRegistry->HasComponent<fg::MeshComponent>(entity) ||
       mRegistry->HasComponent<fg::MaterialComponent>(entity) ||
       mRegistry->HasComponent<fg::RigidBodyComponent>(entity) ||
       mRegistry->HasComponent<fg::AnimatorComponent>(entity) ||
       mRegistry->HasComponent<fg::BillboardComponent>(entity) ||
       HasAny<fg::NavMeshSurfaceComponent, fg::NavAgentComponent, fg::NavFollowComponent, fg::NavPatrolComponent, fg::PhysicsJointComponent>(*mRegistry, entity) ||
       mRegistry->HasComponent<fg::ParticleEmitterComponent>(entity) ||
       mRegistry->HasComponent<fg::HealthBarComponent>(entity) ||
       mRegistry->HasComponent<fg::BillboardTextComponent>(entity) ||
       mRegistry->HasComponent<fg::PostProcessComponent>(entity) ||
       mRegistry->HasComponent<fg::PrefabComponent>(entity) ||
       mRegistry->HasComponent<fg::AudioSourceComponent>(entity) ||
       mRegistry->HasComponent<fg::AudioListenerComponent>(entity))
    {
        return true;
    }

    if(!mUserComponents)
    {
        return false;
    }

    for(const auto &ops: mUserComponents->GetTypes())
    {
        if(ops.has && ops.has(*mRegistry, entity))
        {
            return true;
        }
    }

    return false;
}

void HierarchyLayer::ensureTransformForPaste(fr::Entity entity)
{
    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }
}

void HierarchyLayer::drawComponentsPanelActions()
{
    if(mSimulation->IsPlaying() || entityHasVisibleComponents(mSelection->Get()))
    {
        return;
    }

    ImGui::TextDisabled("No components on this entity.");
    ImGui::TextDisabled("Right-click to paste or use Component → Add Component.");
}

void HierarchyLayer::handleComponentClipboardInput()
{
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || mSimulation->IsPlaying() ||
       !mSelection->HasSelection())
    {
        return;
    }

    const ImGuiIO &io = ImGui::GetIO();
    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C) && !mActiveComponentKind.empty())
    {
        copyActiveComponent();
    }
    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V) && canPasteComponent())
    {
        pasteComponent();
    }
}

std::string HierarchyLayer::entityNodeName(fr::Entity entity) const
{
    std::string result;
    mRegistry->TryGetComponents<fg::NameComponent>(
        entity, [&](fg::NameComponent &name) { result = name.name; });
    return result;
}

std::string HierarchyLayer::childNodePath(const std::string &parentPath, const std::string &name,
                                          std::unordered_map<std::string, int> &seen)
{
    // '\x1f' (unit separator) cannot be typed into a name, so segments never collide.
    const int duplicate = seen[name]++;
    return std::format("{}\x1f{}#{}", parentPath, name, duplicate);
}

void HierarchyLayer::revealSelectionInHierarchy(const std::vector<fr::Entity> &roots)
{
    const fr::Entity selected = mSelection->Get();
    if(selected == mRevealedSelection)
    {
        return;
    }
    mRevealedSelection       = selected;
    const bool selectedInPanel = std::exchange(mSelectedInPanel, false);
    if(selected == SelectionContext::Invalid || !mRegistry->IsAlive(selected))
    {
        return;
    }

    mCollapsedLayers.erase(fg::SceneLayers::LayerOf(*mRegistry, selected));

    // Ctrl+clicking several objects in the viewport keeps their branches open together.
    if(!selectedInPanel && mSelection->Count() == 1)
    {
        for(const auto &opened: mAutoExpandedPaths)
        {
            mExpandedPaths.erase(opened);
        }
        mAutoExpandedPaths.clear();
    }

    std::vector<fr::Entity> chain;
    for(fr::Entity it = mRegistry->GetParent(selected); it != fr::NullEntity;
        it            = mRegistry->GetParent(it))
    {
        chain.push_back(it);
    }

    // Walk root → parent of the selection, expanding each ancestor.
    std::string path;
    const std::vector<fr::Entity> *siblings = &roots;
    std::vector<fr::Entity> children;
    for(auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        std::unordered_map<std::string, int> seen;
        std::string segment;
        for(const auto sibling: *siblings)
        {
            auto candidate = childNodePath(path, entityNodeName(sibling), seen);
            if(sibling == *it)
            {
                segment = std::move(candidate);
                break;
            }
        }
        if(segment.empty())
        {
            return;
        }
        path = std::move(segment);
        if(selectedInPanel)
        {
            // Working inside this branch: it stays open from now on.
            mAutoExpandedPaths.erase(path);
        }
        if(mExpandedPaths.insert(path).second && !selectedInPanel)
        {
            mAutoExpandedPaths.insert(path);
        }

        const auto range = mRegistry->Children(*it);
        children.assign(range.begin(), range.end());
        siblings = &children;
    }
    mScrollToRevealed = true;
}

void HierarchyLayer::drawEntityNode(fr::Entity entity, fg::NameComponent &name,
                                    const std::string &path)
{
    // Copy: drag-drop below may reparent while the tree is drawn. Freyr keeps insertion order.
    const auto childRange = mRegistry->Children(entity);
    const auto children =
        hierarchyRows(std::vector<fr::Entity>(childRange.begin(), childRange.end()), path);

    const bool filtering = !mFilter.Empty();
    const bool renaming  = nodeToRename == entity;

    ImGuiTreeNodeFlags flags = (mSelection->Contains(entity) ? ImGuiTreeNodeFlags_Selected : 0) |
                               ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow;
    // Search results are always shown; the user's own expanded state comes back afterwards.
    const bool expanded      = filtering || mExpandedPaths.contains(path);
    if(children.empty())
    {
        flags |= ImGuiTreeNodeFlags_Leaf;
    }
    else
    {
        // Entity ids change when Stop restores the edit snapshot, so ImGui's per-id open
        // state cannot be trusted; drive it from the path-keyed set instead.
        ImGui::SetNextItemOpen(expanded, ImGuiCond_Always);
    }
    if(renaming)
    {
        flags |= ImGuiTreeNodeFlags_AllowOverlap;
    }

    const char *icon = resolveEntityIcon(entity);
    bool opened      = false;
    // Ancestors only give context to the results below them.
    const bool contextOnly = filtering && !mFilterMatches.contains(entity);
    const bool dimmed = contextOnly || fg::SceneLayers::IsHidden(*mRegistry, entity);
    if(!contextOnly)
    {
        mDrawnRows.push_back(entity);
    }
    if(dimmed)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().textHelper);
    }
    if(renaming)
    {
        // Keep the icon in the row; the name is drawn by the overlay InputText.
        opened = icon[0] != '\0'
                     ? ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<uintptr_t>(entity)),
                                         flags, "%s", icon)
                     : ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<uintptr_t>(entity)),
                                         flags, "");
    }
    else
    {
        opened = icon[0] != '\0'
                     ? ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<uintptr_t>(entity)),
                                         flags, "%s %s", icon, name.name.c_str())
                     : ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<uintptr_t>(entity)),
                                         flags, "%s", name.name.c_str());
    }

    if(dimmed)
    {
        ImGui::PopStyleColor();
    }

    // Scroll the newly selected row into view (only when it is not fully visible, so clicking
    // a visible row does not jump the list).
    if(mScrollToRevealed && mSelection->Get() == entity)
    {
        // IsItemVisible() is also true for a row cut in half by the panel edge.
        const ImDrawList *drawList = ImGui::GetWindowDrawList();
        if(ImGui::GetItemRectMin().y < drawList->GetClipRectMin().y ||
           ImGui::GetItemRectMax().y > drawList->GetClipRectMax().y)
        {
            ImGui::SetScrollHereY(0.5f);
        }
        mScrollToRevealed = false;
    }

    if(!children.empty() && !filtering && opened != expanded)
    {
        mAutoExpandedPaths.erase(path);
        if(opened)
        {
            mExpandedPaths.insert(path);
        }
        else
        {
            mExpandedPaths.erase(path);
        }
    }

    if(ImGui::BeginDragDropSource())
    {
        mHierarchyEntityDragActive = true;
        ImGui::SetDragDropPayload(HierarchyLayer::kDragPayloadId, &entity, sizeof(entity));
        if(mSelection->Contains(entity) && mSelection->Count() > 1)
        {
            ImGui::Text("%zu entities", mSelection->Count());
        }
        else
        {
            ImGui::TextUnformatted(name.name.c_str());
        }
        ImGui::EndDragDropSource();
    }
    if(ImGui::BeginDragDropTarget())
    {
        if(const ImGuiPayload *payload = ImGui::AcceptDragDropPayload(kDragPayloadId))
        {
            const auto child = *static_cast<const fr::Entity *>(payload->Data);
            reparentDragged(child, entity);
        }
        if(const ImGuiPayload *payload =
               ImGui::AcceptDragDropPayload(ResourcesLayer::kDragPayloadId))
        {
            const auto *drag =
                static_cast<const ResourcesLayer::ResourceDragPayload *>(payload->Data);
            if(mResources)
            {
                mResources->HandleDrop(*drag, entity);
            }
        }
        ImGui::EndDragDropTarget();
    }

    const ImVec2 rowMin       = ImGui::GetItemRectMin();
    const ImVec2 rowMax       = ImGui::GetItemRectMax();
    const ImVec2 backupCursor = ImGui::GetCursorScreenPos();

    const std::string popUpId  = std::format("##PopUp{}", entity);
    const std::string renameId = std::format("##Rename{}", entity);
    if(ImGui::BeginPopupContextItem(popUpId.data()))
    {
        if(ImGui::IsWindowAppearing())
        {
            selectForMenu(entity);
        }
        drawEntityAndComponentMenus();
        ImGui::Separator();
        const std::size_t count = mSelection->Count();
        const bool group        = count > 1;
        const auto groupLabel   = [&](const char *action) {
            return group ? std::format("{} {} Entities", action, count) : std::string(action);
        };
        const bool locked     = !group && isEntityLocked(entity);
        const bool playLocked = mSimulation->IsPlaying();

        if(ImGui::MenuItem("Focus in Viewport", "F", false, !playLocked))
        {
            mSelection->RequestFocus(ImGui::GetFrameCount());
        }

        if(ImGui::MenuItem(groupLabel("Duplicate").c_str(), "Ctrl+D", false, !playLocked))
        {
            duplicateSelection();
        }

        if(ImGui::MenuItem(groupLabel("Delete").c_str(), "Del", false, !locked && !playLocked))
        {
            deleteSelection();
        }
        else if((locked || playLocked) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip(playLocked ? "Stop Play mode to delete entities"
                                         : "Main Camera cannot be removed");
        }

        if(ImGui::MenuItem("Rename...", "F2", false, !playLocked && !group)) nodeToRename = entity;

        const auto parent = mRegistry->GetParent(entity);
        if(ImGui::MenuItem(groupLabel("Unparent").c_str(), nullptr, false,
                           !playLocked && (group || parent != fr::NullEntity)))
        {
            reparentDragged(entity, fr::NullEntity);
        }
        drawMoveToLayerMenu();

        ImGui::EndPopup();
    }

    // Select on mouse-up so a press+drag to Components does not steal selection.
    if(!renaming && ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
       !mHierarchyEntityDragActive)
    {
        clickRow(entity);
    }
    if(!renaming && ImGui::IsItemClicked(ImGuiMouseButton_Right))
    {
        selectForMenu(entity);
    }

    if(!renaming && !mSimulation->IsPlaying() && ImGui::IsItemHovered() &&
       ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyCtrl &&
       !ImGui::GetIO().KeyShift)
    {
        nodeToRename = entity;
    }

    if(renaming)
    {
        static char buffer[65]{};
        static fr::Entity bufferEntity = SelectionContext::Invalid;
        static bool needsFocus         = false;
        if(bufferEntity != entity)
        {
            bufferEntity = entity;
            needsFocus   = true;
            buffer[0]    = '\0';
            mRegistry->TryGetComponents<fg::NameComponent>(entity, [](fg::NameComponent &name) {
                std::strncpy(buffer, name.name.c_str(), sizeof(buffer) - 1);
                buffer[sizeof(buffer) - 1] = '\0';
            });
        }

        float labelX = rowMin.x + ImGui::GetTreeNodeToLabelSpacing();
        if(icon[0] != '\0')
        {
            labelX += ImGui::CalcTextSize(icon).x + ImGui::CalcTextSize(" ").x;
        }

        const float rowHeight = rowMax.y - rowMin.y;
        const float framePadY = std::max(0.0f, (rowHeight - ImGui::GetFontSize()) * 0.5f);

        ImGui::SetCursorScreenPos(ImVec2(labelX, rowMin.y));
        ImGui::PushItemWidth(std::max(EditorUiScale::S(24.0f), rowMax.x - labelX));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, framePadY));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);

        // Blend with the selected tree-row background.
        const ImVec4 header = ImGui::GetStyleColorVec4(
            mSelection->Contains(entity) ? ImGuiCol_Header : ImGuiCol_FrameBg);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, header);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, header);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, header);

        if(needsFocus)
        {
            ImGui::SetKeyboardFocusHere();
            needsFocus = false;
        }

        const bool committed = ImGui::InputText(renameId.data(), buffer, sizeof(buffer),
                                                ImGuiInputTextFlags_AutoSelectAll |
                                                    ImGuiInputTextFlags_EnterReturnsTrue);

        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        ImGui::PopItemWidth();
        ImGui::SetCursorScreenPos(backupCursor);

        if(committed)
        {
            // Move this subtree's expanded keys to the new name (best effort: assumes the
            // renamed node is the first sibling with that name).
            const auto parentPath  = path.substr(0, path.rfind('\x1f'));
            const auto renamedPath = std::format("{}\x1f{}#0", parentPath, buffer);
            if(renamedPath != path)
            {
                std::vector<std::string> moved;
                std::erase_if(mExpandedPaths, [&](const std::string &key) {
                    const bool inSubtree =
                        key == path || (key.starts_with(path) && key[path.size()] == '\x1f');
                    if(inSubtree)
                    {
                        moved.push_back(renamedPath + key.substr(path.size()));
                    }
                    return inSubtree;
                });
                mExpandedPaths.insert(moved.begin(), moved.end());
            }
            mRegistry->TryGetComponents<fg::NameComponent>(
                entity, [](fg::NameComponent &name) { name.name = buffer; });
            nodeToRename = SelectionContext::Invalid;
            bufferEntity = SelectionContext::Invalid;
        }
        else if(ImGui::IsItemDeactivated())
        {
            nodeToRename = SelectionContext::Invalid;
            bufferEntity = SelectionContext::Invalid;
        }
    }

    if(opened)
    {
        for(const auto &child: children)
        {
            mRegistry->TryGetComponents<fg::NameComponent>(
                child.entity, [&](fg::NameComponent &childName) {
                    drawEntityNode(child.entity, childName, child.path);
                });
        }
        ImGui::TreePop();
    }
}

void HierarchyLayer::drawComponents()
{
    const fr::Entity selection = mSelection->Get();
    if(mSelection->Count() > 1)
    {
        ImGui::TextWrapped("%zu entities selected", mSelection->Count());
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().textHelper);
        ImGui::TextWrapped("Editing only \"%s\"", entityNodeName(selection).c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
    }

    mRegistry->TryGetComponents<fg::PrefabComponent>(selection, [](fg::PrefabComponent &prefab) {
        if(ImGui::CollapsingHeader("Prefab", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextWrapped("Source: Resources/%s", prefab.source.c_str());
            ImGui::TextDisabled("Double-click the prefab in Resources to spawn another copy.");
        }
    });

    mRegistry->TryGetComponents<fg::TransformComponent>(
        selection, [this, selection](fg::TransformComponent &transform) {
            const bool hasParent = mRegistry->GetParent(selection) != fr::NullEntity;
            const char *header   = hasParent ? "Transform (Local)" : "Transform Component";

            if(drawComponentHeader(header, "transform"))
            {
                bool changed = ImGui::DragFloat3("Position", &transform.position[0], 0.1f, 0.0f, 0.0f, "%.3f",
                                                        ImGuiSliderFlags_ColorMarkers);
                fg::DragCursorLock::HoldForLastItem();

                fra::Vec3 &degrees = mRotationEdit.Sync(selection, transform.rotation);
                const bool rotated = ImGui::DragFloat3("Rotation", &degrees[0], 0.1f, 0.0f, 0.0f, "%.3f",
                                                        ImGuiSliderFlags_ColorMarkers);
                fg::DragCursorLock::HoldForLastItem();
                if(rotated)
                {
                    transform.rotation = mRotationEdit.Commit();
                    changed            = true;
                }
                changed |= ImGui::DragFloat3("Scale", &transform.scale[0], 0.1f, 0.0f, 0.0f, "%.3f",
                                                        ImGuiSliderFlags_ColorMarkers);
                fg::DragCursorLock::HoldForLastItem();
                if(changed)
                {
                    fg::TransformUtil::MarkDirty(*mRegistry, selection);
                }
            }
        });

    mRegistry->TryGetComponents<fg::CameraComponent>(
        selection, [this, selection](fg::CameraComponent &camera) {
            if(drawComponentHeader("Camera Component", "camera"))
            {
                ImGui::DragFloat("FOV", &camera.fovDegrees, 0.1f, 1.0f, 179.0f);
                ImGui::DragFloat("Near", &camera.nearPlane, 0.01f, 0.001f, 100.0f);
                ImGui::DragFloat("Far", &camera.farPlane, 1.0f, 1.0f, 10000.0f);

                bool primary = camera.primary;
                ImGui::BeginDisabled(camera.locked && camera.primary);
                if(Carbon::Checkbox("Primary", &primary))
                {
                    if(primary)
                    {
                        setPrimaryCamera(selection);
                    }
                    else if(!camera.locked)
                    {
                        camera.primary = false;
                    }
                }
                ImGui::EndDisabled();

                if(camera.locked)
                {
                    ImGui::TextDisabled("Locked (Main Camera)");
                }
            }
        });

    drawNavigationInspector(selection);

    mRegistry->TryGetComponents<fg::AudioListenerComponent>(
        selection, [this, selection](fg::AudioListenerComponent &listener) {
            bool open = true;
            if(drawComponentHeader("Audio Listener", "audioListener", &open))
            {
                EditorAudioUi::DrawListenerFields(listener, mSimulation->IsPlaying());
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AudioListenerComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::AudioSourceComponent>(
        selection, [this, selection](fg::AudioSourceComponent &source) {
            bool open = true;
            if(drawComponentHeader("Audio Source", "audioSource", &open))
            {
                EditorAudioUi::DrawSourceFields(source, mAssets, mAudioController, selection,
                                                mSimulation->IsPlaying(), true);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AudioSourceComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::TerrainComponent>(
        selection, [this, selection](fg::TerrainComponent &terrain) {
            bool open = true;
            if(ImGui::CollapsingHeader("Terrain", &open, ImGuiTreeNodeFlags_DefaultOpen) &&
               !mSimulation->IsPlaying())
            {
                ImGui::PushID("terrain");
                mTerrain->Select(selection);
                mTerrain->Draw(terrain.data, mWindow.get(),
                               mAssets->CatalogGeneration());
                ImGui::PopID();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mTerrain->Reset();
                mRegistry->RemoveComponent<fg::TerrainComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::BillboardComponent>(
        selection, [this, selection](fg::BillboardComponent &billboard) {
            bool open = true;
            if(drawComponentHeader("Billboard", "billboard", &open))
            {
                ImGui::DragFloat2("Size", &billboard.size[0], 0.01f, 0.01f, 50.0f);
                ImGui::ColorEdit4("Color", &billboard.color[0]);
                ImGui::DragFloat4("UV Rect", &billboard.uvRect[0], 0.01f, 0.0f, 1.0f);
                ImGui::DragFloat2("Local Offset", &billboard.localOffset[0], 0.01f);
                int align = static_cast<int>(billboard.align);
                if(ImGui::Combo("Align", &align, "Screen\0Cylindrical\0"))
                {
                    billboard.align = static_cast<fra::BillboardAlign>(align);
                }
                int blend = static_cast<int>(billboard.blend);
                if(ImGui::Combo("Blend", &blend, "Alpha\0Additive\0"))
                {
                    billboard.blend = static_cast<fra::BillboardBlend>(blend);
                }
                int layer = static_cast<int>(billboard.layer);
                if(ImGui::Combo("Layer", &layer, "Vfx\0Ui\0"))
                {
                    billboard.layer = static_cast<fra::BillboardLayer>(layer);
                }
                Carbon::Checkbox("Depth Test", &billboard.depthTest);
                Carbon::Checkbox("SDF", &billboard.sdf);
                ImGui::DragFloat("Clip Max", &billboard.clipMax, 0.01f, 0.0f, 1.0f);
                bool texChanged = false;
                drawTextureSlot("Texture", PendingTextureSlot::Billboard, billboard.textureId,
                                texChanged);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::BillboardComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::ParticleEmitterComponent>(
        selection, [this, selection](fg::ParticleEmitterComponent &particles) {
            bool open = true;
            if(drawComponentHeader("Particle Emitter", "particles", &open))
            {
                auto &emitter = particles.runtime;
                Carbon::Checkbox("Playing", &particles.playing);
                ImGui::DragFloat3("Velocity", &emitter.velocity[0], 0.01f);
                ImGui::DragFloat3("Jitter", &emitter.velocityJitter[0], 0.01f);
                ImGui::DragFloat("Spawn Rate", &emitter.spawnRate, 0.1f, 0.0f, 500.0f);
                ImGui::DragFloat("Lifetime", &emitter.lifetime, 0.01f, 0.05f, 10.0f);
                ImGui::DragFloat("Size Start", &emitter.size0, 0.01f, 0.0f, 5.0f);
                ImGui::DragFloat("Size End", &emitter.size1, 0.01f, 0.0f, 5.0f);
                ImGui::ColorEdit4("Color Start", &emitter.color0[0]);
                ImGui::ColorEdit4("Color End", &emitter.color1[0]);
                int blend = static_cast<int>(emitter.blend);
                if(ImGui::Combo("Blend", &blend, "Alpha\0Additive\0"))
                {
                    emitter.blend = static_cast<fra::BillboardBlend>(blend);
                }
                int maxParticles = static_cast<int>(emitter.maxParticles);
                if(ImGui::DragInt("Max Particles", &maxParticles, 1.0f, 1, 4096))
                {
                    emitter.maxParticles = static_cast<std::uint32_t>(maxParticles);
                }
                bool texChanged = false;
                drawTextureSlot("Texture", PendingTextureSlot::Particle, particles.textureId,
                                texChanged);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::ParticleEmitterComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::HealthBarComponent>(
        selection, [this, selection](fg::HealthBarComponent &bar) {
            bool open = true;
            if(drawComponentHeader("Health Bar", "healthBar", &open))
            {
                ImGui::SliderFloat("Fill", &bar.fill, 0.0f, 1.0f);
                ImGui::DragFloat("Width", &bar.width, 0.01f, 0.05f, 10.0f);
                ImGui::DragFloat("Height", &bar.height, 0.01f, 0.01f, 2.0f);
                ImGui::DragFloat3("Offset", &bar.offset[0], 0.01f);
                ImGui::ColorEdit4("Background", &bar.background[0]);
                ImGui::ColorEdit4("Foreground", &bar.foreground[0]);
                int align = static_cast<int>(bar.align);
                if(ImGui::Combo("Align", &align, "Screen\0Cylindrical\0"))
                {
                    bar.align = static_cast<fra::BillboardAlign>(align);
                }
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::HealthBarComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::BillboardTextComponent>(
        selection, [this, selection](fg::BillboardTextComponent &label) {
            bool open = true;
            if(drawComponentHeader("Billboard Text", "billboardText", &open))
            {
                char textBuf[256];
                std::snprintf(textBuf, sizeof(textBuf), "%s", label.text.c_str());
                if(ImGui::InputText("Text", textBuf, sizeof(textBuf)))
                {
                    label.text = textBuf;
                }
                EditorFontUi::DrawFontCombo("Font", label.fontId, mAssets,
                                            mSimulation->IsPlaying());
                ImGui::DragFloat("Height", &label.heightMeters, 0.01f, 0.02f, 5.0f);
                ImGui::DragFloat3("Offset", &label.offset[0], 0.01f);
                ImGui::ColorEdit4("Color", &label.color[0]);
                ImGui::DragFloat("Border Width", &label.borderWidth, 0.1f, 0.0f, 8.0f);
                ImGui::ColorEdit4("Border Color", &label.borderColor[0]);
                int align = static_cast<int>(label.align);
                if(ImGui::Combo("Align", &align, "Screen\0Cylindrical\0"))
                {
                    label.align = static_cast<fra::BillboardAlign>(align);
                }
                int layer = static_cast<int>(label.layer);
                if(ImGui::Combo("Layer", &layer, "Vfx\0Ui\0"))
                {
                    label.layer = static_cast<fra::BillboardLayer>(layer);
                }
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::BillboardTextComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::PostProcessComponent>(
        selection, [this, selection](fg::PostProcessComponent &fx) {
            bool open = true;
            if(drawComponentHeader("Post Process", "postProcess", &open))
            {
                int scope = static_cast<int>(fx.scope);
                if(ImGui::Combo("Scope", &scope,
                                "Scene profile\0Camera override\0Material highlight\0"))
                {
                    fx.scope = static_cast<fg::PostProcessScope>(scope);
                    if(fx.scope == fg::PostProcessScope::Highlight &&
                       !fg::SupportsHighlight(fx.kind))
                    {
                        fx.kind     = fg::PostProcessKind::Outline;
                        fx.fragment = fg::PostProcessFragmentPath(fx.kind, {});
                    }
                }
                ImGui::InputInt("Order", &fx.order);
                ImGui::TextDisabled("Lower orders run first.");
                const bool highlight = fx.scope == fg::PostProcessScope::Highlight;
                if(fx.scope == fg::PostProcessScope::Camera)
                {
                    const auto parent = mRegistry->GetParent(selection);
                    if(!mRegistry->HasComponent<fg::CameraComponent>(selection) &&
                       (parent == fr::NullEntity ||
                        !mRegistry->HasComponent<fg::CameraComponent>(parent)))
                        ImGui::TextWrapped("Requires a camera on this entity or its parent.");
                    else
                        ImGui::TextWrapped(
                            "Replaces scene passes of this preset when the camera is active.");
                }
                int kindIndex = static_cast<int>(fx.kind);
                if(highlight)
                {
                    constexpr const char *labels[] = {"Outline", "Glow", "Mu Item Glow",
                                                      "Heat Haze"};
                    static_assert(std::size(labels) == fg::kHighlightKinds.size());
                    const auto &kinds = fg::kHighlightKinds;
                    const auto it     = std::ranges::find(kinds, fx.kind);
                    int index = it == kinds.end() ? -1 : static_cast<int>(it - kinds.begin());
                    if(ImGui::Combo("Preset", &index, labels, IM_ARRAYSIZE(labels)))
                    {
                        fx.kind     = kinds[index];
                        fx.fragment = fg::PostProcessFragmentPath(fx.kind, {});
                    }
                }
                else if(ImGui::Combo("Preset", &kindIndex,
                                     "Cell\0Outline\0Color Grade\0Underwater\0Heat Haze\0Glow\0Mu "
                                     "Item Glow\0Custom\0"))
                {
                    fx.kind     = static_cast<fg::PostProcessKind>(kindIndex);
                    fx.fragment = fg::PostProcessFragmentPath(fx.kind, fx.fragment);
                }

                char nameBuf[64];
                std::snprintf(nameBuf, sizeof(nameBuf), "%s", fx.name.c_str());
                if(ImGui::InputText("Name", nameBuf, sizeof(nameBuf)))
                {
                    fx.name = nameBuf;
                }

                if(fx.kind == fg::PostProcessKind::Custom)
                {
                    char fragBuf[256];
                    std::snprintf(fragBuf, sizeof(fragBuf), "%s", fx.fragment.c_str());
                    if(ImGui::InputText("Fragment", fragBuf, sizeof(fragBuf)))
                    {
                        fx.fragment = fragBuf;
                    }
                }
                else
                {
                    ImGui::TextDisabled("Fragment: %s", fx.fragment.c_str());
                }

                Carbon::Checkbox("Enabled", &fx.enabled);
                ImGui::Separator();
                if(highlight)
                {
                    if(!mRegistry->HasComponent<fg::MaterialComponent>(selection))
                        ImGui::TextWrapped("Requires a Material component on this entity.");
                    else
                        ImGui::TextWrapped("Uses the material automatically. Shared materials and "
                                           "matching 8-bit IDs also receive the highlight. Use "
                                           "Make Unique in Material to separate shared materials.");
                }
                else if(fx.kind == fg::PostProcessKind::ColorGrade)
                {
                    ImGui::TextDisabled("Full screen. Color Grade ignores material masks.");
                }
                else
                {
                    ImGui::TextDisabled("Screen pass. The owner does not limit the effect.");
                    if(fx.kind == fg::PostProcessKind::Glow ||
                       fx.kind == fg::PostProcessKind::MuItemGlow)
                    {
                        ImGui::TextDisabled("Glow requires at least one G-buffer ID.");
                    }
                    else if(fx.kind == fg::PostProcessKind::Custom)
                    {
                        ImGui::TextDisabled("Mask support depends on the shader.");
                    }
                    else
                    {
                        ImGui::TextDisabled("Empty mask includes all materials.");
                    }
                    if(ImGui::Button("Add G-buffer ID"))
                    {
                        fx.materialMaskIds.push_back(0);
                    }
                    ImGui::SameLine();
                    if(ImGui::Button("Clear Masks"))
                    {
                        fx.materialMaskIds.clear();
                    }
                    for(std::size_t maskIndex = 0; maskIndex < fx.materialMaskIds.size(); ++maskIndex)
                    {
                        ImGui::PushID(static_cast<int>(maskIndex));
                        int maskId = static_cast<int>(fx.materialMaskIds[maskIndex]);
                        if(ImGui::DragInt("##mask", &maskId, 1.0f, 0, 255))
                        {
                            fx.materialMaskIds[maskIndex] =
                                static_cast<std::uint32_t>(std::clamp(maskId, 0, 255));
                        }
                        ImGui::SameLine();
                        if(ImGui::Button("Remove"))
                        {
                            fx.materialMaskIds.erase(fx.materialMaskIds.begin() +
                                                     static_cast<std::ptrdiff_t>(maskIndex));
                            ImGui::PopID();
                            break;
                        }
                        ImGui::PopID();
                    }
                }

                ImGui::Separator();
                switch(fx.kind)
                {
                case fg::PostProcessKind::Cell:
                    ImGui::TextDisabled("Cell shader parameters");
                    ImGui::DragFloat("Bands", &fx.bands, 0.1f, 1.0f, 16.0f);
                    ImGui::DragFloat("Edge Depth", &fx.edgeDepthScale, 0.5f, 0.0f, 400.0f);
                    ImGui::DragFloat("Edge Normal", &fx.edgeNormalScale, 0.05f, 0.0f, 20.0f);
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 1.0f);
                    ImGui::ColorEdit4("Edge Color", &fx.edgeColor[0]);
                    ImGui::DragFloat("Shadow Lift", &fx.shadowLift, 0.01f, 0.0f, 1.0f);
                    ImGui::DragFloat("Edge Width", &fx.edgeWidth, 0.05f, 0.0f, 8.0f);
                    break;
                case fg::PostProcessKind::Outline:
                    ImGui::TextDisabled("Outline parameters");
                    ImGui::DragFloat("Edge Depth", &fx.edgeDepthScale, 0.5f, 0.0f, 400.0f);
                    ImGui::DragFloat("Edge Normal", &fx.edgeNormalScale, 0.05f, 0.0f, 20.0f);
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 1.0f);
                    ImGui::ColorEdit4("Edge Color", &fx.edgeColor[0]);
                    ImGui::DragFloat("Edge Width", &fx.edgeWidth, 0.05f, 0.0f, 8.0f);
                    break;
                case fg::PostProcessKind::ColorGrade:
                    ImGui::TextDisabled("Color grade parameters");
                    ImGui::DragFloat("Contrast", &fx.contrast, 0.01f, 0.0f, 4.0f);
                    ImGui::DragFloat("Saturation", &fx.saturation, 0.01f, 0.0f, 4.0f);
                    ImGui::DragFloat("Exposure", &fx.exposure, 0.01f, -4.0f, 4.0f);
                    ImGui::DragFloat("Vignette", &fx.vignette, 0.01f, 0.0f, 1.0f);
                    break;
                case fg::PostProcessKind::Underwater:
                    ImGui::TextDisabled("Underwater parameters");
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 2.0f);
                    ImGui::DragFloat("Tint Strength", &fx.tintStrength, 0.01f, 0.0f, 1.0f);
                    ImGui::DragFloat("Fog Density", &fx.fogDensity, 0.01f, 0.0f, 8.0f);
                    ImGui::ColorEdit4("Tint Color", &fx.tintColor[0]);
                    ImGui::DragFloat("Max Depth", &fx.maxDepth, 0.01f, 0.0f, 1.0f);
                    break;
                case fg::PostProcessKind::HeatHaze:
                    ImGui::TextDisabled("Heat haze parameters");
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 2.0f);
                    ImGui::DragFloat("Speed", &fx.heatSpeed, 0.01f, 0.0f, 8.0f);
                    break;
                case fg::PostProcessKind::Glow:
                    ImGui::TextDisabled("Glow parameters");
                    ImGui::DragFloat("Intensity", &fx.glowIntensity, 0.05f, 0.0f, 16.0f);
                    ImGui::DragFloat("Radius", &fx.glowRadius, 0.1f, 0.0f, 32.0f);
                    ImGui::DragFloat("Fill", &fx.glowFill, 0.01f, 0.0f, 1.0f);
                    ImGui::ColorEdit4("Color", &fx.glowColor[0]);
                    break;
                case fg::PostProcessKind::MuItemGlow:
                    ImGui::TextDisabled("Mu item glow parameters");
                    ImGui::DragFloat("Level", &fx.muGlowLevel, 0.1f, 0.0f, 32.0f);
                    ImGui::DragFloat("Intensity", &fx.glowIntensity, 0.05f, 0.0f, 16.0f);
                    ImGui::DragFloat("Radius", &fx.glowRadius, 0.1f, 0.0f, 32.0f);
                    break;
                case fg::PostProcessKind::Custom:
                    ImGui::TextDisabled("Custom SPIR-V — push constants depend on shader");
                    break;
                }
                ImGui::TextDisabled("Inserted before Freya BillboardVfx");
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::PostProcessComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::LightComponent>(
        selection, [this, selection](fg::LightComponent &light) {
            bool open = true;
            if(drawComponentHeader("Light Component", "light", &open))
            {
                int typeIndex = static_cast<int>(light.type);
                if(ImGui::Combo("Type", &typeIndex, "Point\0Directional\0Spot\0Area\0"))
                {
                    light.type = static_cast<fra::LightType>(typeIndex);
                }

                ImGui::ColorEdit3("Color", &light.color[0]);
                ImGui::DragFloat("Intensity", &light.intensity, 0.1f, 0.0f, 1000.0f);
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Relative to IBL / exposure (Dir ~0.5–1, Area ~2–4, Point ~10–20)");
                }

                if(light.type == fra::LightType::Point || light.type == fra::LightType::Spot)
                {
                    ImGui::DragFloat("Radius", &light.radius, 0.1f, 0.1f, 1000.0f);
                }

                if(light.type == fra::LightType::Spot)
                {
                    ImGui::DragFloat("Inner Angle", &light.innerAngleDegrees, 0.1f, 0.0f, 89.0f);
                    ImGui::DragFloat("Outer Angle", &light.outerAngleDegrees, 0.1f, 0.0f, 89.0f);
                    if(light.outerAngleDegrees < light.innerAngleDegrees)
                    {
                        light.outerAngleDegrees = light.innerAngleDegrees;
                    }
                }

                if(light.type == fra::LightType::Area)
                {
                    ImGui::DragFloat("Half Width", &light.halfWidth, 0.01f, 0.01f, 100.0f);
                    ImGui::DragFloat("Half Height", &light.halfHeight, 0.01f, 0.01f, 100.0f);
                }

                Carbon::Checkbox("Cast Shadows", &light.castShadows);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::LightComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::MeshComponent>(selection, [this,
                                                               selection](fg::MeshComponent &mesh) {
        bool open = true;
        if(drawComponentHeader("Mesh Component", "mesh", &open))
        {
            fg::PrimitiveType currentPrimitive = fg::PrimitiveType::Cube;
            const bool isPrimitive = mPrimitives->TryFindPrimitive(mesh.meshId, currentPrimitive);

            const fg::ModelAsset *currentModel = nullptr;
            std::uint32_t         currentSubmesh = 0;
            const bool isImported = !isPrimitive && mAssets->TryFindModelByMeshId(
                                                        mesh.meshId, currentModel, currentSubmesh);

            std::string preview = "Unknown";
            if(isPrimitive)
            {
                preview = fg::PrimitiveMeshFactory::GetDisplayName(currentPrimitive);
            }
            else if(isImported)
            {
                preview = currentModel->submeshes.size() == 1
                              ? currentModel->label
                              : std::format("{} [{}]", currentModel->label, currentSubmesh);
            }

            if(ImGui::BeginCombo("Mesh", preview.c_str()))
            {
                if(ImGui::BeginMenu("Primitives"))
                {
                    for(std::uint8_t i = 0; i < static_cast<std::uint8_t>(fg::PrimitiveType::Count);
                        ++i)
                    {
                        const auto type     = static_cast<fg::PrimitiveType>(i);
                        const bool selected = isPrimitive && type == currentPrimitive;
                        if(ImGui::Selectable(fg::PrimitiveMeshFactory::GetDisplayName(type),
                                             selected))
                        {
                            mesh.meshId = mPrimitives->GetMesh(type);
                        }
                        if(selected)
                        {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndMenu();
                }

                if(ImGui::BeginMenu("Imported"))
                {
                    if(mAssets->GetModels().empty())
                    {
                        ImGui::TextDisabled("Import models in Resources");
                    }
                    for(const auto &model: mAssets->GetModels())
                    {
                        for(std::size_t i = 0; i < model.submeshes.size(); ++i)
                        {
                            const auto label    = model.submeshes.size() == 1
                                                      ? model.label
                                                      : std::format("{} [{}]", model.label, i);
                            const bool selected = isImported &&
                                                  model.relativePath == currentModel->relativePath &&
                                                  static_cast<std::uint32_t>(i) == currentSubmesh;
                            if(ImGui::Selectable(label.c_str(), selected))
                            {
                                mesh.meshId = model.submeshes[i].meshId;
                            }
                            if(selected)
                            {
                                ImGui::SetItemDefaultFocus();
                            }
                        }
                    }
                    ImGui::EndMenu();
                }
                ImGui::EndCombo();
            }

            Carbon::Checkbox("Cast Shadows", &mesh.castShadows);

            if(!mRegistry->HasComponent<fg::AnimatorComponent>(selection) &&
               HasAncestorAnimator(*mRegistry, selection))
            {
                ImGui::TextDisabled("Skin from parent Animator");
            }

            if(!isPrimitive)
            {
                ImGui::TextDisabled("Mesh ID: %u", mesh.meshId);
                if(isImported)
                {
                    ImGui::TextWrapped("Source: Resources/%s", currentModel->relativePath.c_str());
                }
            }
        }
        if(!open && !mSimulation->IsPlaying())
        {
            mRegistry->RemoveComponent<fg::MeshComponent>(selection);
            fg::TransformUtil::Flush(*mRegistry);
        }
    });

    mRegistry->TryGetComponents<fg::MaterialComponent>(
        selection, [this, selection](fg::MaterialComponent &material) {
            bool open = true;
            if(drawComponentHeader("Material Component", "material", &open))
            {
                ImGui::BeginDisabled(mSimulation->IsPlaying());

                const auto defaultMaterial = mPrimitives->GetDefaultMaterial();
                const bool isDefault       = material.materialId == defaultMaterial;
                const bool isShared = isDefault || mAssets->IsSharedMaterial(material.materialId);

                ImGui::Text("Material ID: %u%s", material.materialId, isShared ? " (shared)" : "");
                if(isShared)
                {
                    ImGui::TextDisabled("Make Unique before editing factors/maps.");
                }

                if(ImGui::Button("Assign Default"))
                {
                    material.materialId = defaultMaterial;
                }
                ImGui::SameLine();
                if(ImGui::Button("Make Unique"))
                {
                    material.materialId =
                        mAssets->DuplicateMaterial(material.materialId, "Unique Material");
                }

                if(ImGui::Button("Choose Material..."))
                {
                    // The picker outlives this frame, so the callback re-finds the component
                    // through the entity instead of holding a reference into the registry.
                    mMaterialPicker->Open(
                        "Choose Material", material.materialId,
                        [registry = mRegistry, selection](std::uint32_t materialId) {
                            registry->TryGetComponents<fg::MaterialComponent>(
                                selection, [materialId](fg::MaterialComponent &component) {
                                    component.materialId = materialId;
                                });
                        });
                }

                ImGui::BeginDisabled(isShared);
                auto info = mPrimitives->GetMaterialCreateInfo(material.materialId);

                EditorMaterialUi::TextureSlotContext textureCtx{
                    .assets        = mAssets,
                    .editingLocked = mSimulation->IsPlaying() || isShared,
                    .requestImport =
                        [this](EditorMaterialUi::TextureSlot slot) {
                            switch(slot)
                            {
                            case EditorMaterialUi::TextureSlot::Albedo:
                                requestTextureForSlot(PendingTextureSlot::Albedo);
                                break;
                            case EditorMaterialUi::TextureSlot::Normal:
                                requestTextureForSlot(PendingTextureSlot::Normal);
                                break;
                            case EditorMaterialUi::TextureSlot::Roughness:
                                requestTextureForSlot(PendingTextureSlot::Roughness);
                                break;
                            case EditorMaterialUi::TextureSlot::Emissive:
                                requestTextureForSlot(PendingTextureSlot::Emissive);
                                break;
                            case EditorMaterialUi::TextureSlot::Metalness:
                                requestTextureForSlot(PendingTextureSlot::Metalness);
                                break;
                            case EditorMaterialUi::TextureSlot::Occlusion:
                                requestTextureForSlot(PendingTextureSlot::Occlusion);
                                break;
                            }
                        },
                };

                if(EditorMaterialUi::DrawMaterialCreateInfo(
                       info, mSimulation->IsPlaying() || isShared, textureCtx))
                {
                    mPrimitives->UpdateMaterial(material.materialId, info);
                }
                ImGui::EndDisabled();

                ImGui::EndDisabled();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::MaterialComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::RigidBodyComponent>(
        selection, [this, selection](fg::RigidBodyComponent &rigidBody) {
            bool open = true;
            if(drawComponentHeader("Rigid Body Component", "rigidBody", &open))
            {
                ImGui::BeginDisabled(mSimulation->IsPlaying());
                int motion = static_cast<int>(rigidBody.motion);
                if(ImGui::Combo("Motion", &motion, "Static\0Kinematic\0Dynamic\0"))
                {
                    rigidBody.motion = static_cast<fg::BodyMotionType>(motion);
                    if(rigidBody.motion == fg::BodyMotionType::Static)
                    {
                        rigidBody.collisionLayer = 0;
                    }
                    else if(rigidBody.collisionLayer == 0)
                    {
                        rigidBody.collisionLayer = 1;
                    }
                }

                int shape = static_cast<int>(rigidBody.shape);
                if(ImGui::Combo("Collider", &shape, "Box\0Sphere\0Capsule\0Mesh\0"))
                {
                    rigidBody.shape = static_cast<fg::ColliderShape>(shape);
                }

                switch(rigidBody.shape)
                {
                case fg::ColliderShape::Box:
                    ImGui::DragFloat3("Half Extents", &rigidBody.halfExtents[0], 0.01f, 0.001f,
                                      1000.0f, "%.3f", ImGuiSliderFlags_ColorMarkers);
                    break;
                case fg::ColliderShape::Sphere:
                    ImGui::DragFloat("Radius", &rigidBody.radius, 0.01f, 0.001f, 1000.0f);
                    break;
                case fg::ColliderShape::Capsule:
                    ImGui::DragFloat("Radius", &rigidBody.radius, 0.01f, 0.001f, 1000.0f);
                    ImGui::DragFloat("Height", &rigidBody.height, 0.01f, 0.001f, 1000.0f);
                    break;
                case fg::ColliderShape::Mesh:
                    ImGui::TextDisabled("Convex hull of the entity's mesh and its children");
                    break;
                }

                ImGui::DragFloat3("Center Offset", &rigidBody.centerOffset[0], 0.01f, 0.0f, 0.0f,
                                  "%.3f", ImGuiSliderFlags_ColorMarkers);
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Local-space offset of the collider relative to the entity transform.");
                }

                ImGui::BeginDisabled(rigidBody.motion == fg::BodyMotionType::Static);
                ImGui::DragFloat("Mass", &rigidBody.mass, 0.01f, 0.001f, 100000.0f);
                ImGui::EndDisabled();
                ImGui::DragFloat("Friction", &rigidBody.friction, 0.01f, 0.0f, 10.0f);
                ImGui::DragFloat("Restitution", &rigidBody.restitution, 0.01f, 0.0f, 1.0f);
                Carbon::Checkbox("Is Sensor", &rigidBody.isSensor);
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Trigger volume: no collision response; emits enter/stay/exit events.");
                }

                int layer = rigidBody.collisionLayer;
                if(ImGui::SliderInt("Collision Layer", &layer, 0, 15))
                {
                    rigidBody.collisionLayer = static_cast<std::uint8_t>(layer);
                }
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Object layer 0..15. Static bodies are remapped to layer 0 on Play.");
                }

                ImGui::Text("Collide With Layers");
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Collision is mutual: both layers must include each other in their masks.");
                }
                for(int bit = 0; bit < 16; ++bit)
                {
                    if(bit % 8 != 0)
                    {
                        ImGui::SameLine();
                    }
                    bool value = (rigidBody.collideWithLayers & (1u << bit)) != 0;
                    ImGui::PushID(bit);
                    const auto label = std::format("{}", bit);
                    if(Carbon::Checkbox(label.c_str(), &value))
                    {
                        if(value)
                        {
                            rigidBody.collideWithLayers |= static_cast<std::uint16_t>(1u << bit);
                        }
                        else
                        {
                            rigidBody.collideWithLayers &= static_cast<std::uint16_t>(~(1u << bit));
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::TextDisabled("Mask: 0x%04X", rigidBody.collideWithLayers);
                ImGui::EndDisabled();

                if(rigidBody.body.IsValid())
                {
                    ImGui::TextDisabled("Body ID: %u", rigidBody.body.id);
                }
                else if(mSimulation->IsPlaying())
                {
                    ImGui::TextDisabled("Collider edits apply after Stop");
                }
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::RigidBodyComponent>(selection);
            }
        });

    mRegistry->TryGetComponents<fg::AnimatorComponent>(
        selection, [this, selection](fg::AnimatorComponent &animator) {
            bool open = true;
            if(drawComponentHeader("Animator Component", "animator", &open))
            {
                ImGui::BeginDisabled(mSimulation->IsPlaying());

                char sourceBuf[256];
                std::snprintf(sourceBuf, sizeof(sourceBuf), "%s", animator.modelSource.c_str());
                if(ImGui::InputText("Model Source", sourceBuf, sizeof(sourceBuf)))
                {
                    animator.modelSource = sourceBuf;
                }

                if(ImGui::BeginCombo("Clip", animator.clipName.empty() ? "(first clip)"
                                                                       : animator.clipName.c_str()))
                {
                    if(ImGui::Selectable("(first clip)", animator.clipName.empty()))
                    {
                        animator.clipName.clear();
                        animator.timeSec = 0.0f;
                    }

                    if(const auto *model = mAssets->FindModel(animator.modelSource);
                       model != nullptr)
                    {
                        for(const auto &clip: model->clips)
                        {
                            const bool selected = animator.clipName == clip.name;
                            if(ImGui::Selectable(clip.name.c_str(), selected))
                            {
                                animator.clipName = clip.name;
                                animator.timeSec  = 0.0f;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }

                ImGui::DragFloat("Speed", &animator.speed, 0.01f, 0.0f, 8.0f, "%.2f");
                Carbon::Checkbox("Playing", &animator.playing);
                ImGui::SameLine();
                Carbon::Checkbox("Loop", &animator.loop);
                Carbon::Checkbox("Use GPU", &animator.useGpu);
                ImGui::SameLine();
                Carbon::Checkbox("Preview in Edit", &animator.previewInEdit);
                Carbon::Checkbox("Use Anim Graph", &animator.useAnimGraph);
                ImGui::Separator();
                ImGui::TextDisabled("Clip events (play mode)");
                Carbon::Checkbox("Route Clip Events", &animator.routeClipEvents);
                char footstepBuf[256];
                std::snprintf(footstepBuf, sizeof(footstepBuf), "%s",
                              animator.footstepEventPath.c_str());
                if(ImGui::InputText("Footstep Event Path", footstepBuf, sizeof(footstepBuf)))
                {
                    animator.footstepEventPath = footstepBuf;
                }
                ImGui::TextDisabled("Footstep.* markers use this audio path when set.");
                ImGui::TextDisabled("Bones: offset %u count %u", animator.boneOffset,
                                    animator.boneCount);
                ImGui::EndDisabled();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AnimatorComponent>(selection);
            }
        });

    if(mUserComponents)
    {
        const auto types = mUserComponents->GetTypes();
        for(std::size_t typeIndex = 0; typeIndex < types.size(); ++typeIndex)
        {
            const auto &ops = types[typeIndex];
            if(!ops.has || !ops.has(*mRegistry, selection))
            {
                continue;
            }

            ImGui::PushID(static_cast<int>(typeIndex));

            bool open                  = true;
            const std::string userKind = std::format("user:{}", ops.typeId);
            if(drawComponentHeader(ops.displayName.c_str(), userKind, &open))
            {
                if(ops.drawInspector)
                {
                    fg::FriComponentInspector ui;
                    ui.entity   = selection;
                    ui.registry = mRegistry.get();
                    ui.playing  = mSimulation->IsPlaying();
                    if(mRegistry->HasComponent<fg::RigidBodyComponent>(selection))
                    {
                        mRegistry->TryGetComponents<fg::RigidBodyComponent>(
                            selection, [&](fg::RigidBodyComponent &rb) {
                                ui.hasCharacter = rb.body.IsValid();
                                ui.characterId  = rb.body.id;
                            });
                    }
                    ops.drawInspector(*mRegistry, selection, ui);
                }
                else
                {
                    fg::UserComponentInstance instance{};
                    if(ops.toInstance && ops.toInstance(*mRegistry, selection, instance))
                    {
                        ImGui::BeginDisabled(mSimulation->IsPlaying());
                        for(auto &property: instance.properties)
                        {
                            DrawNamedProperty(property, mRegistry.get());
                        }
                        ImGui::EndDisabled();
                        if(!mSimulation->IsPlaying() && ops.fromInstance)
                        {
                            ops.fromInstance(*mRegistry, selection, instance);
                        }
                    }
                }
            }

            if(!open && !mSimulation->IsPlaying() && ops.remove)
            {
                ops.remove(*mRegistry, selection);
                fg::TransformUtil::Flush(*mRegistry);
            }
            ImGui::PopID();
        }
    }

    drawComponentsPanelActions();
}

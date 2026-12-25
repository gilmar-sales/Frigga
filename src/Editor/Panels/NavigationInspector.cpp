#include "Editor/Theme/Carbon.hpp"
#include "HierarchyLayer.hpp"
#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include <cstdio>
#include <imgui.h>

namespace
{
    void EntityName(const char *label, std::string &name)
    {
        char buffer[512]{};
        std::snprintf(buffer, sizeof buffer, "%s", name.c_str());
        if(Carbon::TextInput(label, "##name", buffer, sizeof buffer)) name = buffer;
    }
    void Positive(const char *label, float &value, float min = 0.f, float max = 10000.f)
    {
        ImGui::DragFloat(label, &value, 0.05f, min, max, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    }
} // namespace

void HierarchyLayer::drawNavigationMenu(fr::Entity entity)
{
    auto ensure = [&]<class T>(T component) {
        if(!mRegistry->HasComponent<T>(entity)) mRegistry->AddComponents(entity, component);
    };
    if(ImGui::MenuItem("Physics Joint", nullptr, false,
                       !mRegistry->HasComponent<fg::PhysicsJointComponent>(entity)))
    {
        if(!mRegistry->HasComponent<fg::RigidBodyComponent>(entity)) addRigidBodyToSelection();
        ensure(fg::PhysicsJointComponent{});
    }
    ImGui::SeparatorText("Navigation");
    if(ImGui::MenuItem("Nav Mesh Surface", nullptr, false,
                       !mRegistry->HasComponent<fg::NavMeshSurfaceComponent>(entity)))
        ensure(fg::NavMeshSurfaceComponent{});
    auto agent = [&] {
        ensure(fg::TransformComponent{});
        ensure(fg::NavAgentComponent{});
    };
    if(ImGui::MenuItem("Nav Agent", nullptr, false,
                       !mRegistry->HasComponent<fg::NavAgentComponent>(entity)))
        agent();
    const bool behaviour = !mRegistry->HasComponent<fg::NavFollowComponent>(entity) &&
                           !mRegistry->HasComponent<fg::NavPatrolComponent>(entity);
    if(ImGui::MenuItem("Nav Follow", nullptr, false, behaviour))
    {
        agent();
        ensure(fg::NavFollowComponent{});
    }
    if(ImGui::MenuItem("Nav Patrol", nullptr, false, behaviour))
    {
        agent();
        ensure(fg::NavPatrolComponent{});
    }
}

void HierarchyLayer::drawNavigationInspector(fr::Entity entity)
{
    const bool playing = mSimulation->IsPlaying();
    auto section = [&]<class T>(const char *label, const char *kind, void (*fields)(T &, bool)) {
        bool open = true;
        mRegistry->TryGetComponents<T>(entity, [&](T &component) {
            if(drawComponentHeader(label, kind, &open))
            {
                ImGui::PushID(kind);
                fields(component, playing);
                ImGui::PopID();
            }
        });
        if(!open && !playing) mRegistry->RemoveComponent<T>(entity);
    };
    section(
        "Nav Mesh Surface", "navMeshSurface", +[](fg::NavMeshSurfaceComponent &surface, bool play) {
            auto &s = surface.settings;
            ImGui::TextWrapped(
                "Uses static colliders and terrain at Play. Add one surface per scene.");
            ImGui::BeginDisabled(play);
            Positive("Agent radius", s.agentRadius);
            Positive("Agent height", s.agentHeight, 0.01f);
            Positive("Max climb", s.agentMaxClimb);
            Positive("Max slope (degrees)", s.agentMaxSlopeDegrees, 0, 89);
            Positive("Cell size", s.cellSize, 0.01f);
            Positive("Cell height", s.cellHeight, 0.01f);
            ImGui::DragInt("Tile size (cells)", &s.tileSize, 1.0f, 4, 1024);
            ImGui::InputScalar("Layer mask", ImGuiDataType_U16, &surface.includeLayers, nullptr,
                               nullptr, "%04X", ImGuiInputTextFlags_CharsHexadecimal);
            ImGui::EndDisabled();
            Carbon::Checkbox("Draw mesh in Play", &surface.drawDebug);
            if(play) ImGui::Text("Walkable polygons: %d", surface.polygonCount);
        });
    section(
        "Nav Agent", "navAgent", +[](fg::NavAgentComponent &a, bool play) {
            Positive("Radius", a.radius, 0.01f);
            Positive("Height", a.height, 0.01f);
            Positive("Max speed", a.maxSpeed);
            Positive("Acceleration", a.maxAcceleration);
            Positive("Stopping distance", a.stoppingDistance);
            ImGui::DragFloat("Base offset", &a.baseOffset, 0.05f);
            Carbon::Checkbox("Avoid agents", &a.avoidance);
            Carbon::Checkbox("Face movement", &a.updateRotation);
            if(a.updateRotation) Positive("Turn speed (deg/s)", a.turnSpeedDegrees);
            if(play)
            {
                constexpr const char *states[] = {"Idle", "Moving", "Arrived", "Unreachable",
                                                  "Off mesh"};
                ImGui::Text("State: %s", states[static_cast<int>(a.state)]);
            }
        });
    section(
        "Nav Follow", "navFollow", +[](fg::NavFollowComponent &f, bool) {
            EntityName("Target entity", f.targetName);
            Positive("Repath distance", f.repathDistance);
        });
    section(
        "Nav Patrol", "navPatrol", +[](fg::NavPatrolComponent &p, bool play) {
            ImGui::BeginDisabled(play);
            Carbon::Checkbox("Loop", &p.loop);
            Positive("Wait (s)", p.waitSeconds);
            for(int i = 0; i < static_cast<int>(p.points.size()); ++i)
            {
                ImGui::PushID(i);
                ImGui::Text("Point %d", i + 1);
                ImGui::DragFloat3("##point", &p.points[i].x, 0.1f);
                ImGui::SameLine();
                if(Carbon::Button("Remove", Carbon::ButtonKind::DangerGhost))
                    p.points.erase(p.points.begin() + i);
                ImGui::PopID();
            }
            if(Carbon::Button("Add point")) p.points.emplace_back(0.f);
            ImGui::EndDisabled();
        });
    section(
        "Physics Joint", "physicsJoint", +[](fg::PhysicsJointComponent &j, bool play) {
            using Type = fg::PhysicsJointType;
            ImGui::BeginDisabled(play);
            int type = static_cast<int>(j.type);
            if(ImGui::Combo("Type", &type,
                            "Fixed\0Hinge\0Point\0Distance\0Slider\0Cone\0Swing Twist\0"))
                j.type = static_cast<Type>(type);
            EntityName("Connected entity (empty for world)", j.connectedEntity);
            ImGui::DragFloat3("Anchor", &j.anchor.x, 0.01f);
            Carbon::Checkbox("Auto connected anchor", &j.autoConnectedAnchor);
            if(!j.autoConnectedAnchor)
                ImGui::DragFloat3("Connected anchor", &j.connectedAnchor.x, 0.01f);
            bool motor = j.type == Type::Hinge || j.type == Type::Slider;
            if(motor || j.type == Type::Cone || j.type == Type::SwingTwist)
                ImGui::DragFloat3("Axis", &j.axis.x, 0.01f);
            if(j.type == Type::Cone || j.type == Type::SwingTwist)
                Positive("Half angle (rad)", j.coneHalfAngle, 0, 3.14159f);
            if(motor || j.type == Type::Distance || j.type == Type::SwingTwist)
            {
                Carbon::Checkbox("Use limits", &j.useLimits);
                if(j.useLimits)
                    ImGui::DragFloatRange2(j.type == Type::Hinge || j.type == Type::SwingTwist
                                               ? "Limits (rad)"
                                               : "Limits (m)",
                                           &j.limitMin, &j.limitMax, 0.01f);
            }
            if(motor) Positive("Max force / torque", j.motorMaxForce);
            ImGui::EndDisabled();
            if(motor)
            {
                int mode = static_cast<int>(j.motorMode);
                if(ImGui::Combo("Motor", &mode, "Off\0Velocity\0Position\0"))
                    j.motorMode = static_cast<fg::PhysicsJointMotorMode>(mode);
                if(mode) ImGui::DragFloat("Target", &j.motorTarget, 0.01f);
            }
        });
}

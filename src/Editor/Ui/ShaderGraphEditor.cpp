#include "ShaderGraphEditor.hpp"

#include "Editor/Shading/ShaderGraph.hpp"
#include "Editor/Theme/Carbon.hpp"

#include <Frigga/Asset/MaterialParameterCollection.hpp>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <vector>

namespace
{
    using Op   = ShaderGraph::Op;
    using Mode = ShaderGraphCanvas::Mode;
    using animgraph::Rect;
    using animgraph::Vec2;
    using Globals = fg::MaterialParameterCollection;

    constexpr float kWidth  = 160.f;
    constexpr float kHeader = 28.f;
    constexpr float kRow    = 22.f;
    constexpr float kPin    = 5.f;
    /// Stands for the material output node, which lives outside ShaderGraph::nodes.
    constexpr int kOutput = -2;
    constexpr std::array OutputLabels{"Base Color", "Roughness", "Metalness", "Emission"};

    struct Operation
    {
        Op op;
        const char *label;
    };

    constexpr Operation Operations[] = {
        {Op::BaseColor, "Material Base Color"},
        {Op::Roughness, "Material Roughness" },
        {Op::Metalness, "Material Metalness" },
        {Op::Emission,  "Material Emission"  },
        {Op::UV,        "UV"                 },
        {Op::Color,     "Color"              },
        {Op::Scalar,    "Scalar"             },
        {Op::Add,       "Add"                },
        {Op::Multiply,  "Multiply"           },
        {Op::Mix,       "Mix"                },
        {Op::OneMinus,  "One Minus"          },
        {Op::Checker,   "Checker"            },
    };

    std::string NodeLabel(const ShaderGraph &graph, const Globals &globals, int index)
    {
        const auto &node = graph.nodes[index];
        if(node.op == Op::Global)
        {
            const auto *global = globals.FindSlot(node.parameter);
            return std::to_string(index + 1) + "  " +
                   (global ? "Global: " + global->name : std::string("Missing global"));
        }
        if(node.op == Op::Parameter && node.parameter >= 0 &&
           node.parameter < static_cast<int>(graph.parameters.size()))
            return std::to_string(index + 1) + "  " + graph.parameters[node.parameter].name;
        for(const auto &operation: Operations)
        {
            if(operation.op == graph.nodes[index].op)
                return std::to_string(index + 1) + "  " + operation.label;
        }
        return std::to_string(index + 1);
    }

    const char *InputLabel(Op op, int input)
    {
        if(op == Op::Checker) return "UV";
        if(op == Op::OneMinus) return "Value";
        constexpr const char *labels[] = {"A", "B", "Factor"};
        return labels[input];
    }

    int Inputs(const ShaderGraph &graph, int node)
    {
        return node == kOutput ? static_cast<int>(OutputLabels.size())
                               : ShaderGraph::InputCount(graph.nodes[node].op);
    }

    Vec2 Position(const ShaderGraph &graph, int node)
    {
        const auto &p = node == kOutput ? graph.outputPosition : graph.nodes[node].position;
        return {p[0], p[1]};
    }

    Rect Bounds(const ShaderGraph &graph, int node)
    {
        const Vec2 min = Position(graph, node);
        return {
            min, min + Vec2{kWidth, kHeader + kRow * std::max(Inputs(graph, node), 1)}
        };
    }

    Vec2 InputPin(const ShaderGraph &graph, int node, int input)
    {
        return Position(graph, node) + Vec2{0.f, kHeader + kRow * (input + 0.5f)};
    }

    Vec2 OutputPin(const ShaderGraph &graph, int node)
    {
        return Position(graph, node) + Vec2{kWidth, kHeader * 0.5f};
    }

    int Source(const ShaderGraph &graph, int node, int input)
    {
        return node == kOutput ? graph.outputs[input] : graph.nodes[node].inputs[input];
    }

    bool Connect(ShaderGraph &graph, int node, int input, int source)
    {
        if(Source(graph, node, input) == source) return false;
        if(node != kOutput) return graph.Connect(node, input, source);
        graph.outputs[input] = source;
        return true;
    }

    struct Hit
    {
        int node    = -1;
        int input   = -1;
        bool output = false;
    };

    /// Later nodes draw on top, so they are tested first.
    Hit HitTest(const ShaderGraph &graph, Vec2 world, float reach)
    {
        const int count = static_cast<int>(graph.nodes.size());
        for(int step = count; step >= 0; --step)
        {
            const int node = step == count ? kOutput : step;
            for(int input = 0; input < Inputs(graph, node); ++input)
            {
                if(animgraph::Length(InputPin(graph, node, input) - world) <= reach)
                    return {node, input};
            }
            if(node != kOutput && animgraph::Length(OutputPin(graph, node) - world) <= reach)
                return {node, -1, true};
            if(Bounds(graph, node).Contains(world)) return {node};
        }
        return {};
    }

    void Frame(const ShaderGraph &graph, ShaderGraphCanvas &canvas, Vec2 size)
    {
        std::vector<Rect> rects{Bounds(graph, kOutput)};
        for(int node = 0; node < static_cast<int>(graph.nodes.size()); ++node)
            rects.push_back(Bounds(graph, node));
        canvas.view   = animgraph::FrameRect(*animgraph::Bounds(rects), size, Carbon::Px(20.f),
                                             Carbon::Px(1.f));
        canvas.framed = true;
    }

    void AddNode(ShaderGraph &graph, ShaderGraphCanvas &canvas, Op op, int parameter = -1)
    {
        ShaderGraph::Node node;
        node.op        = op;
        node.parameter = parameter;
        node.position  = {canvas.addAt.x, canvas.addAt.y};
        if(op == Op::Checker) node.value[0] = 8.f;
        canvas.selected = static_cast<int>(graph.nodes.size());
        graph.nodes.push_back(node);
    }

    /// One row for the selected node, always present so the canvas does not jump.
    bool DrawProperties(ShaderGraph &graph, ShaderGraphCanvas &canvas, const Globals &globals)
    {
        if(canvas.selected < 0 || canvas.selected >= static_cast<int>(graph.nodes.size()))
        {
            // The output node stays selected while it is dragged; it has no properties.
            if(canvas.selected != kOutput) canvas.selected = -1;
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Select a node to edit it. Right-click the canvas to add one.");
            return false;
        }
        auto &node   = graph.nodes[canvas.selected];
        bool changed = false;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(NodeLabel(graph, globals, canvas.selected).c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(Carbon::Px(200.f));
        if(node.op == Op::Color)
        {
            changed |= ImGui::ColorEdit3("##color", node.value.data());
            ImGui::SameLine();
        }
        else if(node.op == Op::Scalar || node.op == Op::Checker)
        {
            const bool checker = node.op == Op::Checker;
            changed |= ImGui::DragFloat("##value", &node.value[0], checker ? 0.1f : 0.01f, 0.f, 0.f,
                                        checker ? "Scale %.2f" : "%.3f");
            ImGui::SameLine();
        }
        if(Carbon::Button("Remove", Carbon::ButtonKind::DangerGhost, 0.f, Carbon::kSizeSm))
        {
            graph.Remove(canvas.selected);
            canvas = {.view = canvas.view, .framed = true};
            return true;
        }
        return changed;
    }

    /// Named values shared by the nodes of this graph.
    bool DrawBlackboard(ShaderGraph &graph, ShaderGraphCanvas &canvas, Vec2 addAt)
    {
        bool changed    = false;
        const bool full = graph.parameters.size() >= ShaderGraph::MaxParameters;
        Carbon::Heading("Blackboard", 14.f);
        ImGui::BeginDisabled(full);
        for(const bool color: {false, true})
        {
            if(Carbon::Button(color ? "Add Color" : "Add Scalar", Carbon::ButtonKind::Ghost, 0.f,
                              Carbon::kSizeSm))
            {
                graph.AddParameter(color);
                changed = true;
            }
            if(!color) ImGui::SameLine();
        }
        ImGui::EndDisabled();

        int removed = -1;
        for(int index = 0; index < static_cast<int>(graph.parameters.size()); ++index)
        {
            auto &parameter = graph.parameters[index];
            ImGui::PushID(index);
            ImGui::Separator();
            std::array<char, 48> name{};
            parameter.name.copy(name.data(), name.size() - 1);
            ImGui::SetNextItemWidth(-1.f);
            if(ImGui::InputText("##name", name.data(), name.size()))
            {
                parameter.name = name.data();
                changed        = true;
            }
            ImGui::SetNextItemWidth(-1.f);
            changed |= parameter.color ? ImGui::ColorEdit3("##value", parameter.value.data())
                                       : ImGui::DragFloat("##value", &parameter.value[0], 0.01f);
            ImGui::BeginDisabled(graph.nodes.size() >= ShaderGraph::MaxNodes);
            if(Carbon::Button("Place", Carbon::ButtonKind::Ghost, 0.f, Carbon::kSizeSm))
            {
                canvas.addAt = addAt;
                AddNode(graph, canvas, Op::Parameter, index);
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if(Carbon::Button("Remove", Carbon::ButtonKind::DangerGhost, 0.f, Carbon::kSizeSm))
                removed = index;
            ImGui::PopID();
        }
        if(removed >= 0)
        {
            graph.RemoveParameter(removed);
            changed = true;
        }
        return changed;
    }

    /// Values shared by every graph of the project.
    bool DrawGlobals(ShaderGraph &graph, ShaderGraphCanvas &canvas, Globals &globals, Vec2 addAt,
                     bool &globalsChanged)
    {
        bool placed = false;
        Carbon::Heading("Global Parameters", 14.f);
        ImGui::PushID("globals");
        ImGui::BeginDisabled(globals.parameters.size() >= Globals::MaxParameters);
        for(const bool color: {false, true})
        {
            if(Carbon::Button(color ? "Add Color" : "Add Scalar", Carbon::ButtonKind::Ghost, 0.f,
                              Carbon::kSizeSm))
            {
                globals.Add(color);
                globalsChanged = true;
            }
            if(!color) ImGui::SameLine();
        }
        ImGui::EndDisabled();

        int removed = -1;
        for(int index = 0; index < static_cast<int>(globals.parameters.size()); ++index)
        {
            auto &global = globals.parameters[index];
            ImGui::PushID(global.slot);
            ImGui::Separator();
            std::array<char, 48> name{};
            global.name.copy(name.data(), name.size() - 1);
            ImGui::SetNextItemWidth(-1.f);
            if(ImGui::InputText("##name", name.data(), name.size()))
            {
                global.name    = name.data();
                globalsChanged = true;
            }
            ImGui::SetNextItemWidth(-1.f);
            globalsChanged |= global.color ? ImGui::ColorEdit3("##value", global.value.data())
                                           : ImGui::DragFloat("##value", &global.value[0], 0.01f);
            ImGui::BeginDisabled(graph.nodes.size() >= ShaderGraph::MaxNodes);
            if(Carbon::Button("Place", Carbon::ButtonKind::Ghost, 0.f, Carbon::kSizeSm))
            {
                canvas.addAt = addAt;
                AddNode(graph, canvas, Op::Global, global.slot);
                placed = true;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if(Carbon::Button("Remove", Carbon::ButtonKind::DangerGhost, 0.f, Carbon::kSizeSm))
                removed = index;
            ImGui::PopID();
        }
        if(removed >= 0)
        {
            globals.Remove(removed);
            globalsChanged = true;
        }
        ImGui::PopID();
        return placed;
    }

    bool HandleInput(ShaderGraph &graph, ShaderGraphCanvas &canvas, ImVec2 origin)
    {
        ImGuiIO &io = ImGui::GetIO();
        const Vec2 local{io.MousePos.x - origin.x, io.MousePos.y - origin.y};
        const Vec2 world   = canvas.view.ToWorld(local);
        const Hit hit      = HitTest(graph, world, kPin * 2.f);
        const bool hovered = ImGui::IsItemHovered();
        bool changed       = false;

        if(hovered)
        {
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
            if(io.MouseWheel != 0.f)
                canvas.view.ZoomAt(local, canvas.view.zoom * std::pow(1.15f, io.MouseWheel));
        }

        if(ImGui::IsItemActivated())
        {
            canvas.mode = Mode::Pan;
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsKeyDown(ImGuiKey_Space))
            {
                if(hit.output)
                {
                    canvas.mode     = Mode::Link;
                    canvas.linkFrom = hit.node;
                }
                else if(hit.input >= 0 && Source(graph, hit.node, hit.input) >= 0)
                {
                    // Pulling a connected input detaches the link and carries it along.
                    canvas.mode     = Mode::Link;
                    canvas.linkFrom = Source(graph, hit.node, hit.input);
                    changed |= Connect(graph, hit.node, hit.input, -1);
                }
                else if(hit.node != -1)
                {
                    canvas.mode     = Mode::Move;
                    canvas.selected = hit.node;
                }
                else
                    canvas.selected = -1;
            }
        }

        if(ImGui::IsItemActive())
        {
            const Vec2 delta{io.MouseDelta.x, io.MouseDelta.y};
            if(canvas.mode == Mode::Pan) canvas.view.pan += delta;
            if(canvas.mode == Mode::Move && (delta.x != 0.f || delta.y != 0.f))
            {
                auto &position = canvas.selected == kOutput ? graph.outputPosition
                                                            : graph.nodes[canvas.selected].position;
                position[0] += delta.x / canvas.view.Scale();
                position[1] += delta.y / canvas.view.Scale();
                changed = true;
            }
        }

        if(ImGui::IsItemDeactivated())
        {
            if(canvas.mode == Mode::Link && hit.input >= 0)
                changed |= Connect(graph, hit.node, hit.input, canvas.linkFrom);
            // A right click that did not pan opens the node menu.
            const float threshold = io.MouseDragThreshold * io.MouseDragThreshold;
            if(hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
               io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < threshold)
            {
                canvas.addAt = world;
                ImGui::OpenPopup("Add Node");
            }
            canvas.mode = Mode::Idle;
        }

        if(ImGui::IsWindowFocused() && !io.WantTextInput && canvas.selected >= 0 &&
           (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)))
        {
            graph.Remove(canvas.selected);
            canvas  = {.view = canvas.view, .framed = true};
            changed = true;
        }
        return changed;
    }

    void Draw(const ShaderGraph &graph, const ShaderGraphCanvas &canvas, const Globals &globals,
              ImVec2 origin, ImVec2 size)
    {
        ImDrawList *draw   = ImGui::GetWindowDrawList();
        const auto &tokens = Carbon::Color();
        const float scale  = canvas.view.Scale();
        const float font   = ImGui::GetFontSize() * canvas.view.zoom;
        const auto screen  = [&](Vec2 world) {
            const Vec2 p = canvas.view.ToScreen(world);
            return ImVec2{origin.x + p.x, origin.y + p.y};
        };
        const auto link = [&](ImVec2 from, ImVec2 to) {
            const float bend = std::max(std::abs(to.x - from.x) * 0.5f, 40.f * scale);
            draw->AddBezierCubic(from, {from.x + bend, from.y}, {to.x - bend, to.y}, to,
                                 Carbon::U32(tokens.interactive), Carbon::Px(2.f));
        };
        const auto text = [&](ImVec2 at, const ImVec4 &color, const std::string &value) {
            draw->AddText(ImGui::GetFont(), font, at, Carbon::U32(color), value.c_str());
        };

        const ImVec2 max{origin.x + size.x, origin.y + size.y};
        draw->PushClipRect(origin, max, true);
        draw->AddRectFilled(origin, max, Carbon::U32(tokens.background));

        const int count = static_cast<int>(graph.nodes.size());
        for(int step = -1; step < count; ++step)
        {
            const int node = step < 0 ? kOutput : step;
            for(int input = 0; input < Inputs(graph, node); ++input)
            {
                const int source = Source(graph, node, input);
                if(source >= 0)
                    link(screen(OutputPin(graph, source)), screen(InputPin(graph, node, input)));
            }
        }

        for(int step = 0; step <= count; ++step)
        {
            const int node    = step == count ? kOutput : step;
            const Rect bounds = Bounds(graph, node);
            const ImVec2 min  = screen(bounds.min);
            draw->AddRectFilled(min, screen(bounds.max), Carbon::U32(tokens.layer01));
            draw->AddRect(min, screen(bounds.max),
                          Carbon::U32(node == canvas.selected ? tokens.focus : tokens.borderSubtle),
                          0.f, 0, Carbon::Px(node == canvas.selected ? 2.f : 1.f));
            const float pad = 10.f * scale;
            draw->PushClipRect(min, screen(bounds.max), true);
            text({min.x + pad, min.y + 6.f * scale}, tokens.textPrimary,
                 node == kOutput ? std::string("Material Output")
                                 : NodeLabel(graph, globals, node));
            draw->PopClipRect();
            for(int input = 0; input < Inputs(graph, node); ++input)
            {
                const ImVec2 pin = screen(InputPin(graph, node, input));
                if(Source(graph, node, input) >= 0)
                    draw->AddCircleFilled(pin, kPin * scale, Carbon::U32(tokens.interactive));
                else
                    draw->AddCircle(pin, kPin * scale, Carbon::U32(tokens.textSecondary), 0,
                                    Carbon::Px(1.5f));
                text({pin.x + pad, pin.y - font * 0.5f}, tokens.textSecondary,
                     node == kOutput ? OutputLabels[input]
                                     : InputLabel(graph.nodes[node].op, input));
            }
            if(node == kOutput) continue;
            draw->AddCircleFilled(screen(OutputPin(graph, node)), kPin * scale,
                                  Carbon::U32(tokens.interactive));
            const auto &data = graph.nodes[node];
            const ImVec2 row = screen(bounds.min + Vec2{10.f, kHeader + 3.f});
            if(data.op == Op::Color)
                draw->AddRectFilled(row,
                                    screen(bounds.min + Vec2{kWidth - 10.f, kHeader + kRow - 3.f}),
                                    ImGui::ColorConvertFloat4ToU32(
                                        {data.value[0], data.value[1], data.value[2], 1.f}));
            if(data.op == Op::Scalar)
                text(row, tokens.textPrimary, std::format("{:.3f}", data.value[0]));
            if(data.op == Op::Parameter && data.parameter >= 0 &&
               data.parameter < static_cast<int>(graph.parameters.size()))
            {
                const auto &parameter = graph.parameters[data.parameter];
                const auto &v         = parameter.value;
                if(parameter.color)
                    draw->AddRectFilled(
                        row, screen(bounds.min + Vec2{kWidth - 10.f, kHeader + kRow - 3.f}),
                        ImGui::ColorConvertFloat4ToU32({v[0], v[1], v[2], 1.f}));
                else
                    text(row, tokens.textPrimary, std::format("{:.3f}", v[0]));
            }
        }

        if(canvas.mode == Mode::Link)
            link(screen(OutputPin(graph, canvas.linkFrom)), ImGui::GetIO().MousePos);
        draw->PopClipRect();
    }
} // namespace

bool DrawShaderGraphEditor(ShaderGraph &graph, ShaderGraphCanvas &canvas, Globals &globals,
                           bool &globalsChanged)
{
    bool changed    = false;
    const bool full = graph.nodes.size() >= ShaderGraph::MaxNodes;
    ImGui::PushID("ShaderGraph");
    if(ImGui::BeginChild("##blackboard", ImVec2(Carbon::Px(200.f), 0)))
    {
        // New nodes land near the top left of the visible canvas.
        const Vec2 addAt = canvas.view.ToWorld({Carbon::Px(48.f), Carbon::Px(48.f)});
        changed |= DrawBlackboard(graph, canvas, addAt);
        ImGui::Spacing();
        changed |= DrawGlobals(graph, canvas, globals, addAt, globalsChanged);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if(!ImGui::BeginChild("##graph", ImVec2(0, 0)))
    {
        ImGui::EndChild();
        ImGui::PopID();
        return changed;
    }
    ImGui::BeginDisabled(full);
    const bool addPressed =
        Carbon::Button("Add Node", Carbon::ButtonKind::Secondary, 0.f, Carbon::kSizeSm);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool framePressed =
        Carbon::Button("Frame all", Carbon::ButtonKind::Ghost, 0.f, Carbon::kSizeSm);
    // Fixed height: the canvas must not move when the selection changes.
    if(ImGui::BeginChild("##properties", ImVec2(0, Carbon::Px(Carbon::kSizeSm)),
                         ImGuiChildFlags_None,
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        changed |= DrawProperties(graph, canvas, globals);
    ImGui::EndChild();

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 size         = ImGui::GetContentRegionAvail();
    size                = {std::max(size.x, Carbon::Px(64.f)), std::max(size.y, Carbon::Px(240.f))};
    canvas.view.unit    = Carbon::Px(1.f);
    if(!canvas.framed || framePressed) Frame(graph, canvas, {size.x, size.y});
    if(addPressed)
    {
        canvas.addAt = canvas.view.ToWorld({size.x * 0.35f, size.y * 0.35f});
        ImGui::OpenPopup("Add Node");
    }
    ImGui::InvisibleButton("##canvas", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                               ImGuiButtonFlags_MouseButtonRight);
    changed |= HandleInput(graph, canvas, origin);
    Draw(graph, canvas, globals, origin, size);

    if(ImGui::BeginPopup("Add Node"))
    {
        for(const auto &operation: Operations)
        {
            if(ImGui::Selectable(
                   operation.label, false,
                   graph.nodes.size() >= ShaderGraph::MaxNodes ? ImGuiSelectableFlags_Disabled : 0))
            {
                AddNode(graph, canvas, operation.op);
                changed = true;
            }
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopID();
    return changed;
}

#include "AudioEventLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/AudioCurveEditor.hpp"
#include "Editor/Ui/AudioWidgets.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>

using editoraudio::NodePath;
using EditorAudioUi::Help;

namespace
{
    constexpr const char *kNodeDragId = "FRIGGA_AUDIO_NODE";

    constexpr fg::AudioNodeKind kContainers[] = {
        fg::AudioNodeKind::Random, fg::AudioNodeKind::Shuffle, fg::AudioNodeKind::Sequence,
        fg::AudioNodeKind::Layers, fg::AudioNodeKind::Blend,   fg::AudioNodeKind::Switch};

    const char *KindHelp(fg::AudioNodeKind kind)
    {
        switch(kind)
        {
        case fg::AudioNodeKind::Clip:
            return "One audio file.";
        case fg::AudioNodeKind::Random:
            return "Each play picks one child, by weight.";
        case fg::AudioNodeKind::Shuffle:
            return "Each play picks one child; all are heard before any repeats.";
        case fg::AudioNodeKind::Sequence:
            return "Each play takes the next child, in order.";
        case fg::AudioNodeKind::Layers:
            return "Each play starts every child together.";
        case fg::AudioNodeKind::Blend:
            return "Every child plays; a parameter crossfades between them.";
        case fg::AudioNodeKind::Switch:
            return "A parameter chooses which child plays, such as the ground under a step.";
        }
        return "";
    }

    bool Range(const char *label, fg::AudioRange &range, float speed, float min, float max,
               const char *format)
    {
        return ImGui::DragFloatRange2(label, &range.min, &range.max, speed, min, max, format,
                                      nullptr, ImGuiSliderFlags_AlwaysClamp);
    }

    template<typename Enum, std::size_t N>
    bool EnumCombo(const char *label, Enum &value, const char *const (&names)[N])
    {
        int index = static_cast<int>(value);
        if(ImGui::Combo(label, &index, names, static_cast<int>(N)))
        {
            value = static_cast<Enum>(index);
            return true;
        }
        return false;
    }

    std::string PackPath(const NodePath &path)
    {
        std::string text;
        for(const int index: path)
        {
            text += std::to_string(index) + " ";
        }
        return text;
    }

    NodePath UnpackPath(const char *text)
    {
        NodePath path;
        std::istringstream stream(text);
        for(int index = 0; stream >> index;)
        {
            path.push_back(index);
        }
        return path;
    }
} // namespace

AudioEventLayer::AudioEventLayer(skr::Arc<AudioEditorSession> session)
    : Layer("Event"), mSession(std::move(session))
{
}

void AudioEventLayer::edit(std::function<void(fg::AudioNodeDef &, NodePath &)> action)
{
    mSession->Defer([session = mSession, action = std::move(action)] {
        if(auto *event = session->document.SelectedEvent())
        {
            action(event->root, session->document.selection.node);
        }
    });
}

std::pair<float, float> AudioEventLayer::parameterRange(const std::string &name) const
{
    for(const auto &parameter: mSession->Mixer().parameters)
    {
        if(parameter.name == name && parameter.max > parameter.min)
        {
            return {parameter.min, parameter.max};
        }
    }
    return {0.0f, 1.0f};
}

void AudioEventLayer::onGui()
{
    if(!ImGui::Begin(EditorDock::WindowId(getName().c_str()).c_str()))
    {
        ImGui::End();
        return;
    }
    mSession->HandleShortcuts();

    auto *event = mSession->document.SelectedEvent();
    if(!event)
    {
        ImGui::TextWrapped("Pick an event in Audio Banks, or drop audio clips there to make one.");
        ImGui::End();
        return;
    }

    const auto &selection = mSession->document.selection;
    for(const auto &warning: mSession->Warnings())
    {
        if(warning.bank == selection.bank && warning.event == selection.event)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportWarning);
            ImGui::TextWrapped(ICON_FG_CLOSE_CIRCLE " %s", warning.message.c_str());
            ImGui::PopStyleColor();
            drawFix(warning);
        }
    }
    if(!mSession->Editable())
    {
        ImGui::TextDisabled("Stop the game to edit.");
    }

    ImGui::BeginDisabled(!mSession->Editable());
    // Widgets keep state per event.
    ImGui::PushID(selection.bank.c_str());
    ImGui::PushID(selection.event);
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
    drawBasics(*event);
    const bool simple = event->root.kind == fg::AudioNodeKind::Clip;
    if(ImGui::CollapsingHeader(simple ? "Variation" : "Composition",
                               simple ? 0 : ImGuiTreeNodeFlags_DefaultOpen))
    {
        drawComposition(*event);
    }
    if(ImGui::CollapsingHeader("Routing and fades"))
    {
        drawRouting(*event);
    }
    if(ImGui::CollapsingHeader("Parameter curves"))
    {
        drawModulations(*event);
    }
    if(ImGui::CollapsingHeader("3D attenuation"))
    {
        drawAttenuation(*event);
    }
    drawPlayback(*event);
    ImGui::PopItemWidth();
    ImGui::PopID();
    ImGui::PopID();
    ImGui::EndDisabled();
    ImGui::End();
}

void AudioEventLayer::drawFix(const editoraudio::EventWarning &warning)
{
    ImGui::PushID(warning.message.c_str());
    ImGui::BeginDisabled(!mSession->Editable());
    if(warning.unknownParameter && ImGui::Button("Declare in Mixer"))
    {
        mSession->declareParameter(
            editoraudio::SuggestParameter(mSession->document.Banks(), *warning.unknownParameter));
        mSession->status = "Declared " + *warning.unknownParameter + ". Save it in the Mixer.";
    }
    if(warning.unknownBus)
    {
        std::string bus;
        const auto buses = mSession->BusPaths();
        ImGui::SetNextItemWidth(Carbon::Px(200.0f));
        if(EditorAudioUi::SearchCombo("##fix", bus, buses, "Use bus..."))
        {
            mSession->Defer([session = mSession, from = *warning.unknownBus, bus] {
                if(auto *event = session->document.SelectedEvent())
                {
                    editoraudio::ReplaceBus(*event, from, bus);
                }
            });
        }
    }
    ImGui::EndDisabled();
    ImGui::PopID();
}

void AudioEventLayer::drawBasics(fg::AudioBankEventDef &event)
{
    EditorAudioUi::InputText("Path", event.path);
    Help("The name gameplay uses. '/' makes folders.");

    if(event.root.kind == fg::AudioNodeKind::Clip)
    {
        const auto clips = mSession->ClipPaths();
        EditorAudioUi::SearchCombo("Clip", event.root.clip, clips);
        Help("Drop more clips here to add variations.");
        acceptDrop({}, false);
    }
    ImGui::SliderFloat("Volume", &event.volume, 0.0f, 2.0f, "%.2f");
    Help("1 plays the clips as recorded.");
    ImGui::SliderFloat("Pitch", &event.pitch, 0.1f, 4.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
    Help("Playback speed: 2 is an octave up and half as long.");
    Carbon::Checkbox("Loop", &event.loop);
    const auto buses = mSession->BusPaths();
    EditorAudioUi::SearchCombo("Bus", event.bus, buses);
    Help("The mixer channel the event plays through.");
}

void AudioEventLayer::acceptDrop(const NodePath &path, bool container)
{
    if(!mSession->Editable() || !ImGui::BeginDragDropTarget())
    {
        return;
    }
    const auto add = [this, &path](std::vector<std::string> clips) {
        edit([path, clips = std::move(clips)](fg::AudioNodeDef &root, NodePath &selected) {
            NodePath parent = path;
            for(const auto &clip: clips)
            {
                selected = editoraudio::AddChild(root, parent, editoraudio::ClipNode(clip));
                // Once the clip became a container, the next one joins it.
            }
        });
    };
    if(const auto *payload = ImGui::AcceptDragDropPayload(EditorAudioUi::kClipsDragId))
    {
        std::vector<std::string> clips;
        std::istringstream stream(static_cast<const char *>(payload->Data));
        for(std::string line; std::getline(stream, line);)
        {
            clips.push_back(line);
        }
        add(std::move(clips));
    }
    if(const auto *payload = ImGui::AcceptDragDropPayload(kAssetDragPayloadId))
    {
        const auto handle  = *static_cast<const AssetDragPayload *>(payload->Data);
        const auto *record = mSession->Library().Database().Resolve(handle);
        if(record && record->type == editorassets::AssetType::AudioClip)
        {
            add({record->path});
        }
    }
    // A node: into a container, or before / after a sibling by the half it is dropped on.
    const auto min     = ImGui::GetItemRectMin();
    const auto max     = ImGui::GetItemRectMax();
    const float height = max.y - min.y;
    const float at     = ImGui::GetIO().MousePos.y - min.y;
    const bool into  = container && (path.empty() || (at > height * 0.25f && at < height * 0.75f));
    const bool after = at > height * 0.5f;
    if(const auto *payload = ImGui::AcceptDragDropPayload(
           kNodeDragId,
           ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
       payload && (into || !path.empty()))
    {
        const auto color = Carbon::U32(Carbon::Color().interactive);
        if(into)
        {
            ImGui::GetWindowDrawList()->AddRect(min, max, color);
        }
        else
        {
            const float y = after ? max.y : min.y;
            ImGui::GetWindowDrawList()->AddLine({min.x, y}, {max.x, y}, color, Carbon::Px(2.0f));
        }
        if(payload->IsDelivery())
        {
            const auto from = UnpackPath(static_cast<const char *>(payload->Data));
            edit([from, path, into, after](fg::AudioNodeDef &root, NodePath &selected) {
                const NodePath parent = into ? path : NodePath(path.begin(), path.end() - 1);
                const auto *target    = editoraudio::FindNode(root, parent);
                if(!target)
                {
                    return;
                }
                const int index = into ? static_cast<int>(target->children.size())
                                       : path.back() + (after ? 1 : 0);
                if(editoraudio::MoveNode(root, from, parent, index))
                {
                    selected.clear();
                }
            });
        }
    }
    ImGui::EndDragDropTarget();
}

void AudioEventLayer::drawTree(const fg::AudioNodeDef &node, const NodePath &path)
{
    auto &selection          = mSession->document.selection;
    const bool container     = editoraudio::IsContainer(node.kind);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if(!container)
    {
        flags |= ImGuiTreeNodeFlags_Leaf;
    }
    if(selection.node == path)
    {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    const char *icon = container ? ICON_FG_LAYERS : ICON_FG_MUSIC;
    auto label       = std::string(icon) + " " + editoraudio::NodeLabel(node);
    if(container && !node.name.empty())
    {
        label += std::string("  (") + editoraudio::KindName(node.kind) + ")";
    }
    ImGui::PushID(path.empty() ? 0 : path.back() + 1);
    const bool open = ImGui::TreeNodeEx("node", flags, "%s", label.c_str());
    if(ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
    {
        selection.node = path;
        mSession->browsedClip.clear();
    }
    Help(KindHelp(node.kind));
    if(!path.empty() && ImGui::BeginDragDropSource())
    {
        const auto packed = PackPath(path);
        ImGui::SetDragDropPayload(kNodeDragId, packed.c_str(), packed.size() + 1);
        ImGui::TextUnformatted(label.c_str());
        ImGui::EndDragDropSource();
    }
    acceptDrop(path, container);
    if(ImGui::BeginPopupContextItem())
    {
        selection.node = path;
        drawNodeMenu(path);
        ImGui::EndPopup();
    }
    if(open)
    {
        for(int i = 0; i < static_cast<int>(node.children.size()); ++i)
        {
            auto child = path;
            child.push_back(i);
            drawTree(node.children[static_cast<std::size_t>(i)], child);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void AudioEventLayer::drawNodeMenu(const NodePath &path)
{
    const auto *event = mSession->document.SelectedEvent();
    const auto *node  = event ? editoraudio::FindNode(event->root, path) : nullptr;
    if(!node)
    {
        return;
    }
    const auto add = [this, &path](fg::AudioNodeDef child, fg::AudioNodeKind wrap) {
        edit([path, child, wrap](fg::AudioNodeDef &root, NodePath &selected) {
            selected = editoraudio::AddChild(root, path, child, wrap);
        });
    };
    if(ImGui::BeginMenu(editoraudio::IsContainer(node->kind) ? "Add clip" : "Add variation"))
    {
        for(const auto &clip: mSession->ClipPaths())
        {
            if(ImGui::MenuItem(clip.c_str()))
            {
                add(editoraudio::ClipNode(clip), fg::AudioNodeKind::Random);
            }
        }
        ImGui::EndMenu();
    }
    if(editoraudio::IsContainer(node->kind) && ImGui::BeginMenu("Add container"))
    {
        for(const auto kind: kContainers)
        {
            if(ImGui::MenuItem(editoraudio::KindName(kind)))
            {
                fg::AudioNodeDef child;
                child.kind = kind;
                add(child, kind);
            }
            Help(KindHelp(kind));
        }
        ImGui::EndMenu();
    }
    if(ImGui::BeginMenu("Wrap in"))
    {
        for(const auto kind: kContainers)
        {
            if(ImGui::MenuItem(editoraudio::KindName(kind)))
            {
                edit([path, kind](fg::AudioNodeDef &root, NodePath &selected) {
                    editoraudio::WrapNode(root, path, kind);
                    selected = path;
                });
            }
            Help(KindHelp(kind));
        }
        ImGui::EndMenu();
    }
    if(ImGui::MenuItem("Unwrap", nullptr, false, node->children.size() == 1))
    {
        edit([path](fg::AudioNodeDef &root, NodePath &) { editoraudio::UnwrapNode(root, path); });
    }
    const bool hasParent = !path.empty();
    const auto move      = [this, &path](int offset) {
        edit([path, offset](fg::AudioNodeDef &root, NodePath &selected) {
            const NodePath parent(path.begin(), path.end() - 1);
            const auto *node = editoraudio::FindNode(root, parent);
            const int target = path.back() + offset;
            if(node && target >= 0 && target < static_cast<int>(node->children.size()) &&
               editoraudio::MoveNode(root, path, parent, offset > 0 ? target + 1 : target))
            {
                selected        = path;
                selected.back() = target;
            }
        });
    };
    if(ImGui::MenuItem("Move up", nullptr, false, hasParent))
    {
        move(-1);
    }
    if(ImGui::MenuItem("Move down", nullptr, false, hasParent))
    {
        move(1);
    }
    if(ImGui::MenuItem("Remove", nullptr, false, hasParent))
    {
        edit([path](fg::AudioNodeDef &root, NodePath &selected) {
            editoraudio::RemoveNode(root, path);
            selected.assign(path.begin(), path.end() - 1);
        });
    }
}

void AudioEventLayer::drawComposition(fg::AudioBankEventDef &event)
{
    auto &selection = mSession->document.selection;
    if(!editoraudio::FindNode(event.root, selection.node))
    {
        selection.node.clear();
    }
    drawTree(event.root, {});
    if(ImGui::Button("Edit node..."))
    {
        ImGui::OpenPopup("##nodeMenu");
    }
    Help("Add, wrap, move or remove. Nodes and clips can also be dragged onto the tree.");
    if(ImGui::BeginPopup("##nodeMenu"))
    {
        drawNodeMenu(selection.node);
        ImGui::EndPopup();
    }

    auto *node = editoraudio::FindNode(event.root, selection.node);
    const auto *parent =
        selection.node.empty()
            ? nullptr
            : editoraudio::FindNode(event.root,
                                    NodePath(selection.node.begin(), selection.node.end() - 1));
    ImGui::SeparatorText(editoraudio::KindName(node->kind));
    ImGui::PushID(PackPath(selection.node).c_str());
    drawNode(*node, parent);
    ImGui::PopID();
}

void AudioEventLayer::drawNode(fg::AudioNodeDef &node, const fg::AudioNodeDef *parent)
{
    EditorAudioUi::InputText("Name", node.name, "(optional)");

    if(node.kind == fg::AudioNodeKind::Clip)
    {
        const auto clips = mSession->ClipPaths();
        EditorAudioUi::SearchCombo("Clip##node", node.clip, clips);
        ImGui::DragFloat("Trim start", &node.startSec, 0.01f, 0.0f, 3600.0f, "%.3f s",
                         ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("Trim end", &node.endSec, 0.01f, 0.0f, 3600.0f,
                         node.endSec > 0.0f ? "%.3f s" : "end of file",
                         ImGuiSliderFlags_AlwaysClamp);
        Help("The Waveform panel has handles for both.");
    }
    else
    {
        if(ImGui::BeginCombo("Kind", editoraudio::KindName(node.kind)))
        {
            for(const auto kind: kContainers)
            {
                if(ImGui::Selectable(editoraudio::KindName(kind), kind == node.kind))
                {
                    node.kind = kind;
                }
                Help(KindHelp(kind));
            }
            ImGui::EndCombo();
        }
        if(node.kind == fg::AudioNodeKind::Random)
        {
            int avoid = static_cast<int>(node.avoidRepeat);
            if(ImGui::DragInt("Avoid repeating", &avoid, 0.05f, 0, 32, "last %d",
                              ImGuiSliderFlags_AlwaysClamp))
            {
                node.avoidRepeat = static_cast<std::uint32_t>(avoid);
            }
            Help("How many of the latest picks cannot be picked again.");
        }
        if(node.kind == fg::AudioNodeKind::Blend || node.kind == fg::AudioNodeKind::Switch)
        {
            const auto names = mSession->ParameterNames();
            EditorAudioUi::SearchCombo("Parameter", node.parameter, names);
            Help("A value the game sets, declared in the Mixer.");
        }
        if(node.kind == fg::AudioNodeKind::Blend)
        {
            drawBlendAxis(node);
        }
    }

    Range("Volume (dB)", node.volumeDb, 0.1f, -80.0f, 24.0f, "%.1f");
    Help("A random value in this range is added on each play. Equal ends mean no randomness.");
    Range("Pitch (semitones)", node.pitchSemitones, 0.05f, -24.0f, 24.0f, "%.2f");
    Help("12 semitones are one octave.");
    Range("Delay (s)", node.delaySec, 0.01f, 0.0f, 60.0f, "%.2f");
    Help("Wait before it starts.");

    if(parent && parent->kind == fg::AudioNodeKind::Random)
    {
        ImGui::DragFloat("Weight", &node.weight, 0.05f, 0.0f, 100.0f, "%.2f",
                         ImGuiSliderFlags_AlwaysClamp);
        Help("Chance relative to the other children; 0 never plays.");
    }
    if(parent && parent->kind == fg::AudioNodeKind::Switch)
    {
        ImGui::DragInt("Switch value", &node.switchValue, 0.05f);
        Help("Plays when the parameter rounds to this number.");
    }
}

void AudioEventLayer::drawBlendAxis(fg::AudioNodeDef &blend)
{
    if(blend.children.empty())
    {
        ImGui::TextDisabled("Add children to lay them along the parameter.");
        return;
    }
    auto [min, max] = parameterRange(blend.parameter);
    for(const auto &child: blend.children)
    {
        min = std::min(min, child.blendMin);
        max = std::max(max, child.blendMax);
    }

    const auto &colors   = Carbon::Color();
    ImDrawList *drawList = ImGui::GetWindowDrawList();
    const float width    = std::max(ImGui::GetContentRegionAvail().x, Carbon::Px(160.0f));
    const float height   = Carbon::Px(32.0f);
    const float grab     = Carbon::Px(8.0f);
    for(std::size_t i = 0; i < blend.children.size(); ++i)
    {
        auto &child = blend.children[i];
        ImGui::PushID(static_cast<int>(i));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const auto x = [&](float value) { return origin.x + (value - min) / (max - min) * width; };
        drawList->AddRectFilled(origin, {origin.x + width, origin.y + height},
                                Carbon::U32(colors.field));
        const float bottom    = origin.y + height;
        const ImVec2 shape[4] = {
            {x(child.blendMin),     bottom         },
            {x(child.blendFadeIn),  origin.y + grab},
            {x(child.blendFadeOut), origin.y + grab},
            {x(child.blendMax),     bottom         }
        };
        drawList->AddPolyline(shape, 4, Carbon::U32(colors.interactive), 0, Carbon::Px(2.0f));
        drawList->AddText({origin.x + Carbon::Px(4.0f), origin.y + grab},
                          Carbon::U32(colors.textSecondary), editoraudio::NodeLabel(child).c_str());

        // Fade edges sit at the top and outer edges at the bottom, so equal values stay apart.
        constexpr editoraudio::BlendEdge kEdges[] = {
            editoraudio::BlendEdge::Min, editoraudio::BlendEdge::FadeIn,
            editoraudio::BlendEdge::FadeOut, editoraudio::BlendEdge::Max};
        for(int edge = 0; edge < 4; ++edge)
        {
            const float ey = edge == 1 || edge == 2 ? origin.y : origin.y + height - grab * 2.0f;
            ImGui::PushID(edge);
            ImGui::SetCursorScreenPos({shape[edge].x - grab * 0.5f, ey});
            ImGui::InvisibleButton("edge", {grab, grab * 2.0f});
            if(ImGui::IsItemActive() && ImGui::GetIO().MouseDelta.x != 0.0f)
            {
                const float value =
                    min + (ImGui::GetIO().MousePos.x - origin.x) / width * (max - min);
                editoraudio::MoveBlendEdge(child, kEdges[edge], std::clamp(value, min, max));
            }
            if(ImGui::IsItemHovered() || ImGui::IsItemActive())
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                const float values[] = {child.blendMin, child.blendFadeIn, child.blendFadeOut,
                                        child.blendMax};
                static constexpr const char *kNames[] = {"Starts to be heard", "Full from",
                                                         "Full until", "Silent from"};
                ImGui::SetTooltip("%s %.2f", kNames[edge], values[edge]);
            }
            drawList->AddCircleFilled({shape[edge].x, shape[edge].y}, Carbon::Px(4.0f),
                                      Carbon::U32(colors.interactive));
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy({width, height});
        ImGui::PopID();
    }
    ImGui::Text("%g", min);
    char text[32];
    std::snprintf(text, sizeof(text), "%g", max);
    ImGui::SameLine(width - ImGui::CalcTextSize(text).x);
    ImGui::TextUnformatted(text);
    if(ImGui::Button("Spread evenly"))
    {
        editoraudio::SpreadBlendRanges(blend, min, max);
    }
}

void AudioEventLayer::drawRouting(fg::AudioBankEventDef &event)
{
    const auto buses = mSession->BusPaths();
    ImGui::SeparatorText("Sends");
    Help("A copy of the sound that also goes to another bus, such as a reverb.");
    int remove = -1;
    for(int i = 0; i < static_cast<int>(event.sends.size()); ++i)
    {
        auto &send = event.sends[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4f);
        EditorAudioUi::SearchCombo("##bus", send.bus, buses);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(Carbon::Px(96.0f));
        ImGui::DragFloat("##gain", &send.gainDb, 0.1f, -80.0f, 12.0f, "%.1f dB");
        ImGui::SameLine();
        if(ImGui::Button(ICON_FG_TRASH))
        {
            remove = i;
        }
        ImGui::PopID();
    }
    if(remove >= 0)
    {
        event.sends.erase(event.sends.begin() + remove);
    }
    ImGui::BeginDisabled(event.sends.size() >= fg::kMaxAudioSends);
    if(ImGui::Button("Add send"))
    {
        const auto reverb = std::ranges::find(buses, std::string("bus:/Reverb"));
        event.sends.push_back(
            {.bus = reverb != buses.end() ? *reverb : std::string{}, .gainDb = -12.0f});
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Fades");
    ImGui::DragFloat("Fade in", &event.fadeInSec, 0.01f, 0.0f, 60.0f, "%.2f s",
                     ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("Fade out", &event.fadeOutSec, 0.01f, 0.0f, 60.0f, "%.2f s",
                     ImGuiSliderFlags_AlwaysClamp);
    Carbon::Checkbox("Stream", &event.stream);
    Help("Decode while playing instead of loading whole. For music and long ambiences.");
}

void AudioEventLayer::drawModulations(fg::AudioBankEventDef &event)
{
    static constexpr const char *kTargets[] = {"Volume", "Pitch", "Low-pass", "High-pass", "Sends"};
    const auto names                        = mSession->ParameterNames();
    ImGui::TextWrapped("A curve makes a game value, such as speed or health, change the sound.");
    int remove = -1;
    for(int i = 0; i < static_cast<int>(event.modulations.size()); ++i)
    {
        auto &modulation = event.modulations[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        ImGui::Separator();
        EditorAudioUi::SearchCombo("Parameter", modulation.parameter, names, "(choose)");
        const auto target = modulation.target;
        if(EnumCombo("Changes", modulation.target, kTargets) && target != modulation.target)
        {
            // The old values mean nothing in the new unit.
            modulation.curve.clear();
        }
        const auto [min, max] = parameterRange(modulation.parameter);
        EditorAudioUi::CurveAxis y{"Volume", "dB", -60.0f, 12.0f};
        switch(modulation.target)
        {
        case fg::AudioModTarget::VolumeDb:
            break;
        case fg::AudioModTarget::PitchSemitones:
            y = {"Pitch", "st", -24.0f, 24.0f};
            break;
        case fg::AudioModTarget::LowPassHz:
            y = {"Low-pass", "Hz", 20.0f, 20000.0f, true};
            break;
        case fg::AudioModTarget::HighPassHz:
            y = {"High-pass", "Hz", 20.0f, 20000.0f, true};
            break;
        case fg::AudioModTarget::SendDb:
            y = {"Send", "dB", -60.0f, 12.0f};
            break;
        }
        const char *axis =
            modulation.parameter.empty() ? "parameter" : modulation.parameter.c_str();
        EditorAudioUi::CurveEditor("curve", modulation.curve, {axis, "", min, max}, y,
                                   Carbon::Px(120.0f));
        if(ImGui::Button(ICON_FG_TRASH " Remove curve"))
        {
            remove = i;
        }
        ImGui::PopID();
    }
    if(remove >= 0)
    {
        event.modulations.erase(event.modulations.begin() + remove);
    }
    if(ImGui::Button("Add curve"))
    {
        fg::AudioModulationDef modulation;
        modulation.parameter  = names.empty() ? std::string{} : names.front();
        const auto [min, max] = parameterRange(modulation.parameter);
        modulation.curve      = {
            {min, -24.0f},
            {max, 0.0f  }
        };
        event.modulations.push_back(std::move(modulation));
    }
}

void AudioEventLayer::drawAttenuation(fg::AudioBankEventDef &event)
{
    static constexpr const char *kRolloffs[] = {"Inverse", "Linear", "Exponential", "Custom"};
    auto &def                                = event.attenuation;
    Carbon::Checkbox("The event sets its own 3D settings", &def.overrideSource);
    Help("How the sound fades with distance. Off: each AudioSource sets min and max distance.");

    if(ImGui::BeginCombo("Preset", "Choose..."))
    {
        for(const auto &preset: editoraudio::AttenuationPresets())
        {
            if(ImGui::Selectable(preset.name))
            {
                def = preset.value;
            }
            Help(preset.description);
        }
        ImGui::EndCombo();
    }
    ImGui::BeginDisabled(!def.overrideSource);
    EnumCombo("Rolloff", def.rolloff, kRolloffs);
    Help("The shape of the fade. Inverse is realistic, Linear reaches silence at max distance.");
    if(ImGui::DragFloat("Min distance", &def.minDistance, 0.1f, 0.1f, 1000.0f, "%.1f m",
                        ImGuiSliderFlags_AlwaysClamp))
    {
        def.maxDistance = std::max(def.maxDistance, def.minDistance);
    }
    Help("Closer than this it plays at full volume.");
    if(ImGui::DragFloat("Max distance", &def.maxDistance, 0.5f, 0.1f, 10000.0f, "%.1f m",
                        ImGuiSliderFlags_AlwaysClamp))
    {
        def.minDistance = std::min(def.minDistance, def.maxDistance);
    }
    if(def.rolloff != fg::AudioRolloff::Custom)
    {
        ImGui::DragFloat("Rolloff factor", &def.rolloffFactor, 0.05f, 0.0f, 10.0f, "%.2f",
                         ImGuiSliderFlags_AlwaysClamp);
    }
    const EditorAudioUi::CurveAxis gain{"Volume", "", 0.0f, 1.0f};
    if(def.rolloff == fg::AudioRolloff::Custom)
    {
        if(def.customCurve.empty())
        {
            def.customCurve = {
                {0.0f, 1.0f},
                {1.0f, 0.0f}
            };
        }
        EditorAudioUi::CurveEditor("custom", def.customCurve, {"distance / max", "", 0.0f, 1.0f},
                                   gain, Carbon::Px(120.0f));
    }
    EditorAudioUi::CurvePlot(
        "preview", [&def](float distance) { return editoraudio::AttenuationGain(def, distance); },
        {"distance", "m", 0.0f, def.maxDistance * 1.25f}, gain, Carbon::Px(96.0f));
    ImGui::SliderFloat("Air absorption", &def.airAbsorption, 0.0f, 1.0f);
    Help("Far sounds lose their highs.");
    ImGui::SliderFloat("Occlusion", &def.occlusion, 0.0f, 1.0f);
    Help("How much walls between source and listener muffle it.");
    ImGui::SliderFloat("Doppler", &def.dopplerFactor, 0.0f, 4.0f);
    Help("Pitch shift from movement; 0 turns it off.");
    ImGui::SliderFloat("Cone inner angle", &def.coneInnerDegrees, 0.0f, 360.0f, "%.0f deg");
    Help("Inside this angle in front of the source it is at full volume.");
    def.coneOuterDegrees = std::max(def.coneOuterDegrees, def.coneInnerDegrees);
    ImGui::SliderFloat("Cone outer angle", &def.coneOuterDegrees, 0.0f, 360.0f, "%.0f deg");
    def.coneInnerDegrees = std::min(def.coneInnerDegrees, def.coneOuterDegrees);
    ImGui::SliderFloat("Cone outer volume", &def.coneOuterGain, 0.0f, 1.0f);
    Help("Volume behind the source, outside the outer angle.");
    ImGui::EndDisabled();
}

void AudioEventLayer::drawPlayback(fg::AudioBankEventDef &event)
{
    if(ImGui::CollapsingHeader("Concurrency"))
    {
        static constexpr const char *kRules[] = {"Stop oldest", "Stop quietest", "Stop farthest",
                                                 "Reject new"};
        auto &def                             = event.concurrency;
        int instances                         = static_cast<int>(def.maxInstances);
        if(ImGui::DragInt("Max instances", &instances, 0.05f, 0, 256,
                          instances == 0 ? "unlimited" : "%d", ImGuiSliderFlags_AlwaysClamp))
        {
            def.maxInstances = static_cast<std::uint32_t>(instances);
        }
        Help("How many plays of this event may sound at once.");
        EnumCombo("When full", def.rule, kRules);
        ImGui::DragFloat("Cooldown", &def.cooldownSec, 0.01f, 0.0f, 60.0f, "%.2f s",
                         ImGuiSliderFlags_AlwaysClamp);
        Help("Minimum time between two starts.");
        ImGui::SliderInt("Priority", &def.priority, 0, 100);
        Help("When the engine runs out of voices, low priority goes silent first.");
    }
    if(ImGui::CollapsingHeader("Retrigger"))
    {
        static constexpr const char *kModes[] = {"Off", "Pulse", "Offset"};
        auto &def                             = event.retrigger;
        EnumCombo("Mode", def.mode, kModes);
        Help("Plays again while the event runs. Pulse times from start to start (gunfire); "
             "Offset from the end of one to the next (ambience).");
        ImGui::BeginDisabled(def.mode == fg::AudioRetriggerMode::Off);
        Range("Interval (s)", def.intervalSec, 0.01f, 0.01f, 600.0f, "%.2f");
        int count = static_cast<int>(def.count);
        if(ImGui::DragInt("Count", &count, 0.05f, 0, 1000, count == 0 ? "until stopped" : "%d",
                          ImGuiSliderFlags_AlwaysClamp))
        {
            def.count = static_cast<std::uint32_t>(count);
        }
        ImGui::DragFloat("Scatter radius", &def.scatterRadius, 0.1f, 0.0f, 1000.0f, "%.1f m",
                         ImGuiSliderFlags_AlwaysClamp);
        Help("Each play of a 3D event comes from a random point this far around the source.");
        ImGui::EndDisabled();
    }
    if(ImGui::CollapsingHeader("Tempo"))
    {
        ImGui::DragFloat("BPM", &event.bpm, 0.5f, 0.0f, 400.0f,
                         event.bpm > 0.0f ? "%.1f" : "unknown", ImGuiSliderFlags_AlwaysClamp);
        Help("For music: lets changes wait for the next beat or bar.");
        ImGui::SliderInt("Beats per bar", &event.beatsPerBar, 1, 16);
    }
}

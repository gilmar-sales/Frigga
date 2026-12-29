#include "AnimationWidgets.hpp"

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <vector>

namespace AnimationUi
{
    namespace
    {
        std::string ModelSourceFromMesh(fg::AssetRegistry &assets, fr::Registry &registry,
                                        fr::Entity entity)
        {
            std::string source;
            registry.TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
                const fg::ModelAsset *model = nullptr;
                std::uint32_t submesh       = 0;
                if(assets.TryFindModelByMeshId(mesh.meshId, model, submesh) && model->skinned)
                {
                    source = model->relativePath;
                }
            });
            return source;
        }

        std::string DurationText(float seconds)
        {
            return std::format("{:.2f} s", seconds);
        }
    } // namespace

    const fra::AnimationClip *ResolveClip(const fg::ModelAsset &model, std::string_view name)
    {
        if(model.clips.empty())
        {
            return nullptr;
        }
        auto clip = std::ranges::find(model.clips, name, &fra::AnimationClip::name);
        if(clip == model.clips.end() && !name.empty())
        {
            clip = std::ranges::find_if(model.clips, [&](const fra::AnimationClip &candidate) {
                return candidate.name.contains(name);
            });
        }
        return clip != model.clips.end() ? &*clip : &model.clips.front();
    }

    const fg::ModelAsset *FindOrLoadModel(fg::AssetRegistry &assets, std::string_view source)
    {
        if(source.empty())
        {
            return nullptr;
        }
        if(const auto *model = assets.FindModel(source))
        {
            return model;
        }
        (void)assets.AcquireModel(source);
        return assets.FindModel(source);
    }

    std::string ResolveModelSource(fg::AssetRegistry &assets, fr::Registry &registry,
                                   fr::Entity entity)
    {
        if(auto source = ModelSourceFromMesh(assets, registry, entity); !source.empty())
        {
            return source;
        }
        for(const auto child: registry.Children(entity))
        {
            if(auto source = ModelSourceFromMesh(assets, registry, child); !source.empty())
            {
                return source;
            }
        }
        return {};
    }

    fr::Entity FindRelatedAnimator(fr::Registry &registry, fr::Entity entity)
    {
        for(auto parent = registry.GetParent(entity); parent != fr::NullEntity;
            parent      = registry.GetParent(parent))
        {
            if(registry.HasComponent<fg::AnimatorComponent>(parent))
            {
                return parent;
            }
        }
        std::vector<fr::Entity> queue{entity};
        for(std::size_t i = 0; i < queue.size(); ++i)
        {
            for(const auto child: registry.Children(queue[i]))
            {
                if(registry.HasComponent<fg::AnimatorComponent>(child))
                {
                    return child;
                }
                queue.push_back(child);
            }
        }
        return fr::NullEntity;
    }

    std::string EntityName(fr::Registry &registry, fr::Entity entity)
    {
        std::string name;
        registry.TryGetComponents<fg::NameComponent>(
            entity, [&](fg::NameComponent &component) { name = component.name; });
        return name.empty() ? std::format("Entity {}", entity) : name;
    }

    void AssignClip(fg::AnimatorComponent &animator, const fg::ModelAsset &model,
                    std::string_view clip)
    {
        animator.modelSource  = model.relativePath;
        animator.clipName     = clip;
        animator.timeSec      = 0.0f;
        animator.clipTimePrev = 0.0f;
    }

    float ClipFps(const fra::AnimationClip &clip)
    {
        // Assimp reports glTF in ticks of a millisecond, which is not a frame rate.
        const float rate = clip.ticksPerSecond;
        return rate >= 12.0f && rate <= 120.0f ? rate : 30.0f;
    }

    bool MatchesSearch(std::string_view text, std::string_view needle)
    {
        const auto lower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
        return needle.empty() || !std::ranges::search(text, needle, {}, lower, lower).empty();
    }

    bool SearchField(const char *id, char *buffer, std::size_t size)
    {
        ImGui::SetNextItemWidth(-FLT_MIN);
        return ImGui::InputTextWithHint(id, ICON_FG_SEARCH " Search", buffer, size);
    }

    bool ClipPicker(const char *id, const fg::ModelAsset &model, std::string_view current,
                    std::string &picked, const ClipPickerOptions &options)
    {
        static char search[128]{};

        ImGui::PushID(id);
        const float width = options.width < 0.0f ? ImGui::GetContentRegionAvail().x : options.width;

        std::string label;
        if(const auto *clip = ResolveClip(model, current))
        {
            label = current.empty() && options.allowFirst
                        ? std::format("(first clip) {}", clip->name)
                        : std::format("{}  ·  {}", clip->name, DurationText(clip->duration));
        }
        else
        {
            label = "No clips";
        }

        ImGui::PushStyleColor(ImGuiCol_Button, Carbon::Color().field);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Carbon::Color().fieldHover);
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2{0.0f, 0.5f});
        const bool open = ImGui::Button(std::format("{}###field", label).c_str(),
                                        ImVec2{std::max(width, Carbon::Px(80.0f)), 0.0f});
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        const ImVec2 fieldMin = ImGui::GetItemRectMin();
        const ImVec2 fieldMax = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddText(
            ImVec2{fieldMax.x - ImGui::GetFontSize() - Carbon::Px(8.0f),
                   fieldMin.y + (fieldMax.y - fieldMin.y - ImGui::GetFontSize()) * 0.5f},
            Carbon::U32(Carbon::Color().textSecondary), ICON_FG_CHEVRON_DOWN);
        ImGui::SetItemTooltip("Choose a clip");

        if(open)
        {
            search[0] = '\0';
            ImGui::OpenPopup("##clips");
        }

        bool chosen            = false;
        const float popupWidth = std::max(fieldMax.x - fieldMin.x, Carbon::Px(260.0f));
        ImGui::SetNextWindowSize(ImVec2{popupWidth, 0.0f});
        if(ImGui::BeginPopup("##clips"))
        {
            if(ImGui::IsWindowAppearing())
            {
                ImGui::SetKeyboardFocusHere();
            }
            const bool enter = [&] {
                ImGui::SetNextItemWidth(-FLT_MIN);
                return ImGui::InputTextWithHint("##search", ICON_FG_SEARCH " Search clips", search,
                                                sizeof(search),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
            }();

            const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
            const float rows      = static_cast<float>(
                std::min<std::size_t>(model.clips.size() + (options.allowFirst ? 1 : 0), 12));
            ImGui::BeginChild("##list", ImVec2{0.0f, std::max(rows, 1.0f) * rowHeight + 2.0f});
            const auto choose = [&](std::string_view name) {
                picked = name;
                chosen = true;
            };
            if(options.allowFirst && search[0] == '\0' &&
               ImGui::Selectable("(first clip)", current.empty()))
            {
                choose({});
            }
            int matches = 0;
            for(const auto &clip: model.clips)
            {
                if(!MatchesSearch(clip.name, search))
                {
                    continue;
                }
                if(enter && matches == 0)
                {
                    choose(clip.name);
                }
                ++matches;
                ImGui::PushID(&clip);
                const float x = ImGui::GetCursorPosX();
                if(ImGui::Selectable(clip.name.c_str(), current == clip.name))
                {
                    choose(clip.name);
                }
                const auto duration = DurationText(clip.duration);
                ImGui::SameLine(x + ImGui::GetContentRegionAvail().x -
                                ImGui::CalcTextSize(duration.c_str()).x);
                ImGui::TextDisabled("%s", duration.c_str());
                ImGui::PopID();
            }
            if(matches == 0)
            {
                ImGui::TextDisabled("No clip matches the search.");
            }
            ImGui::EndChild();
            if(chosen)
            {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        return chosen;
    }

    bool IconButton(const char *icon, const char *id, const char *tooltip, bool enabled,
                    bool selected)
    {
        const float size = ImGui::GetFrameHeight();
        ImGui::BeginDisabled(!enabled);
        ImGui::PushStyleColor(ImGuiCol_Button, selected ? Carbon::Color().layerSelected
                                                        : ImVec4{0.0f, 0.0f, 0.0f, 0.0f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Carbon::Color().layerHover);
        ImGui::PushStyleColor(ImGuiCol_Text,
                              selected ? Carbon::Color().interactive : Carbon::Color().textPrimary);
        const bool pressed =
            ImGui::Button(std::format("{}###{}", icon, id).c_str(), ImVec2{size, size});
        ImGui::PopStyleColor(3);
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip))
        {
            ImGui::SetTooltip("%s", tooltip);
        }
        return pressed;
    }

    void SectionHeading(const char *text)
    {
        ImGui::Dummy(ImVec2{0.0f, Carbon::Px(4.0f)});
        Carbon::Heading(text, 14.0f);
        ImGui::Separator();
    }

    void Hint(const char *text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().textSecondary);
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
    }

    void Notice(const char *text, const ImVec4 &accent)
    {
        const float bar     = Carbon::Px(3.0f);
        const float padding = Carbon::Px(8.0f);
        const ImVec2 start  = ImGui::GetCursorScreenPos();
        const float width   = ImGui::GetContentRegionAvail().x;
        ImDrawList *draw    = ImGui::GetWindowDrawList();

        draw->ChannelsSplit(2);
        draw->ChannelsSetCurrent(1);
        ImGui::SetCursorScreenPos(ImVec2{start.x + bar + padding, start.y + padding * 0.5f});
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - bar - padding * 2.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        const float bottom = ImGui::GetItemRectMax().y + padding * 0.5f;
        draw->ChannelsSetCurrent(0);
        draw->AddRectFilled(start, ImVec2{start.x + width, bottom},
                            Carbon::U32(Carbon::Color().layer01));
        draw->AddRectFilled(start, ImVec2{start.x + bar, bottom}, Carbon::U32(accent));
        draw->ChannelsMerge();
        ImGui::SetCursorScreenPos(ImVec2{start.x, bottom});
        ImGui::Dummy(ImVec2{width, Carbon::Px(4.0f)});
    }

    bool EmptyState(const char *title, const char *description, const char *action,
                    Carbon::ButtonKind kind, bool actionEnabled)
    {
        ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
        Carbon::Heading(title, 16.0f);
        Hint(description);
        if(action == nullptr)
        {
            return false;
        }
        ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
        ImGui::BeginDisabled(!actionEnabled);
        const bool pressed = Carbon::Button(action, kind);
        ImGui::EndDisabled();
        return pressed;
    }

    void ClipDragSource(std::string_view modelPath, const fra::AnimationClip &clip)
    {
        const auto payload = AnimationClipDragPayload::Make(modelPath, clip.name);
        if(!payload || !ImGui::BeginDragDropSource())
        {
            return;
        }
        ImGui::SetDragDropPayload(kAnimationClipDragPayloadId, &*payload, sizeof(*payload));
        ImGui::Text("%s  ·  %s", clip.name.c_str(), DurationText(clip.duration).c_str());
        ImGui::EndDragDropSource();
    }

    std::optional<AnimationClipDragPayload> AcceptClipDrop()
    {
        std::optional<AnimationClipDragPayload> result;
        if(ImGui::BeginDragDropTarget())
        {
            if(const auto *payload = ImGui::AcceptDragDropPayload(kAnimationClipDragPayloadId);
               payload != nullptr && payload->DataSize == sizeof(AnimationClipDragPayload))
            {
                result = *static_cast<const AnimationClipDragPayload *>(payload->Data);
            }
            ImGui::EndDragDropTarget();
        }
        return result;
    }
} // namespace AnimationUi

#include "AudioEventEdit.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>

namespace editoraudio
{
    bool IsContainer(fg::AudioNodeKind kind)
    {
        return kind != fg::AudioNodeKind::Clip;
    }

    const char *KindName(fg::AudioNodeKind kind)
    {
        switch(kind)
        {
        case fg::AudioNodeKind::Clip:
            return "Clip";
        case fg::AudioNodeKind::Random:
            return "Random";
        case fg::AudioNodeKind::Shuffle:
            return "Shuffle";
        case fg::AudioNodeKind::Sequence:
            return "Sequence";
        case fg::AudioNodeKind::Layers:
            return "Layers";
        case fg::AudioNodeKind::Blend:
            return "Blend";
        case fg::AudioNodeKind::Switch:
            return "Switch";
        }
        return "Clip";
    }

    std::string NodeLabel(const fg::AudioNodeDef &node)
    {
        if(!node.name.empty())
        {
            return node.name;
        }
        if(node.kind == fg::AudioNodeKind::Clip && !node.clip.empty())
        {
            return std::filesystem::path(node.clip).filename().string();
        }
        return KindName(node.kind);
    }

    const fg::AudioNodeDef *FindNode(const fg::AudioNodeDef &root, const NodePath &path)
    {
        const fg::AudioNodeDef *node = &root;
        for(const int index: path)
        {
            if(index < 0 || index >= static_cast<int>(node->children.size()))
            {
                return nullptr;
            }
            node = &node->children[static_cast<std::size_t>(index)];
        }
        return node;
    }

    fg::AudioNodeDef *FindNode(fg::AudioNodeDef &root, const NodePath &path)
    {
        return const_cast<fg::AudioNodeDef *>(FindNode(std::as_const(root), path));
    }

    fg::AudioNodeDef ClipNode(std::string clip)
    {
        fg::AudioNodeDef node;
        node.clip = std::move(clip);
        return node;
    }

    namespace
    {
        /// Wraps @p node in place. The container takes over what the old parent read from the node.
        void wrap(fg::AudioNodeDef &node, fg::AudioNodeKind kind)
        {
            fg::AudioNodeDef container;
            container.kind         = kind;
            container.weight       = node.weight;
            container.blendMin     = node.blendMin;
            container.blendFadeIn  = node.blendFadeIn;
            container.blendFadeOut = node.blendFadeOut;
            container.blendMax     = node.blendMax;
            container.switchValue  = node.switchValue;

            const fg::AudioNodeDef defaults;
            node.weight       = defaults.weight;
            node.blendMin     = defaults.blendMin;
            node.blendFadeIn  = defaults.blendFadeIn;
            node.blendFadeOut = defaults.blendFadeOut;
            node.blendMax     = defaults.blendMax;
            node.switchValue  = defaults.switchValue;

            container.children.push_back(std::move(node));
            node = std::move(container);
        }

        int freeSwitchValue(const fg::AudioNodeDef &node)
        {
            int value = 0;
            while(std::ranges::any_of(node.children, [value](const fg::AudioNodeDef &child) {
                return child.switchValue == value;
            }))
            {
                ++value;
            }
            return value;
        }
    } // namespace

    NodePath AddChild(fg::AudioNodeDef &root, const NodePath &parent, fg::AudioNodeDef child,
                      fg::AudioNodeKind wrapKind)
    {
        fg::AudioNodeDef *node = FindNode(root, parent);
        if(!node)
        {
            return {};
        }
        if(!IsContainer(node->kind))
        {
            // An empty clip is a placeholder: the child takes its place.
            if(node->clip.empty())
            {
                *node = std::move(child);
                return parent;
            }
            wrap(*node, wrapKind);
        }
        if(node->kind == fg::AudioNodeKind::Switch)
        {
            child.switchValue = freeSwitchValue(*node);
        }
        node->children.push_back(std::move(child));
        if(node->kind == fg::AudioNodeKind::Blend)
        {
            float min = 0.0f;
            float max = 1.0f;
            for(std::size_t i = 0; i + 1 < node->children.size(); ++i)
            {
                min = std::min(min, node->children[i].blendMin);
                max = std::max(max, node->children[i].blendMax);
            }
            SpreadBlendRanges(*node, min, max);
        }
        NodePath added = parent;
        added.push_back(static_cast<int>(node->children.size()) - 1);
        return added;
    }

    bool RemoveNode(fg::AudioNodeDef &root, const NodePath &path)
    {
        if(path.empty() || !FindNode(root, path))
        {
            return false;
        }
        auto *parent = FindNode(root, NodePath(path.begin(), path.end() - 1));
        parent->children.erase(parent->children.begin() + path.back());
        return true;
    }

    bool MoveNode(fg::AudioNodeDef &root, const NodePath &from, const NodePath &parent, int index)
    {
        const auto *target = FindNode(root, parent);
        if(from.empty() || !FindNode(root, from) || !target || !IsContainer(target->kind))
        {
            return false;
        }
        if(parent.size() >= from.size() && std::equal(from.begin(), from.end(), parent.begin()))
        {
            return false;
        }

        NodePath to      = parent;
        const auto depth = from.size() - 1;
        const bool sameChain =
            to.size() >= depth && std::equal(from.begin(), from.end() - 1, to.begin());
        auto moved = *FindNode(root, from);
        RemoveNode(root, from);
        // Removing shifts the later siblings of the node, and whatever is under them.
        if(sameChain && to.size() > depth && to[depth] > from.back())
        {
            --to[depth];
        }
        else if(sameChain && to.size() == depth && index > from.back())
        {
            --index;
        }

        auto *node = FindNode(root, to);
        index      = std::clamp(index, 0, static_cast<int>(node->children.size()));
        node->children.insert(node->children.begin() + index, std::move(moved));
        return true;
    }

    void WrapNode(fg::AudioNodeDef &root, const NodePath &path, fg::AudioNodeKind kind)
    {
        if(auto *node = FindNode(root, path); node && IsContainer(kind))
        {
            wrap(*node, kind);
            if(kind == fg::AudioNodeKind::Blend)
            {
                SpreadBlendRanges(*node, 0.0f, 1.0f);
            }
        }
    }

    bool UnwrapNode(fg::AudioNodeDef &root, const NodePath &path)
    {
        auto *node = FindNode(root, path);
        if(!node || !IsContainer(node->kind) || node->children.size() != 1)
        {
            return false;
        }
        auto child         = std::move(node->children.front());
        child.weight       = node->weight;
        child.blendMin     = node->blendMin;
        child.blendFadeIn  = node->blendFadeIn;
        child.blendFadeOut = node->blendFadeOut;
        child.blendMax     = node->blendMax;
        child.switchValue  = node->switchValue;
        // What the container added to everything below it stays audible.
        const auto add = [](fg::AudioRange &range, const fg::AudioRange &outer) {
            range.min += outer.min;
            range.max += outer.max;
        };
        add(child.volumeDb, node->volumeDb);
        add(child.pitchSemitones, node->pitchSemitones);
        add(child.delaySec, node->delaySec);
        *node = std::move(child);
        return true;
    }

    void SpreadBlendRanges(fg::AudioNodeDef &blend, float min, float max)
    {
        const auto count = blend.children.size();
        if(count == 0)
        {
            return;
        }
        const float step = (max - min) / static_cast<float>(count);
        const float fade = count > 1 ? step * 0.25f : 0.0f;
        for(std::size_t i = 0; i < count; ++i)
        {
            auto &child        = blend.children[i];
            const float start  = min + step * static_cast<float>(i);
            const float end    = i + 1 == count ? max : start + step;
            child.blendMin     = i == 0 ? min : start - fade;
            child.blendFadeIn  = i == 0 ? min : start + fade;
            child.blendFadeOut = i + 1 == count ? max : end - fade;
            child.blendMax     = i + 1 == count ? max : end + fade;
        }
    }

    void MoveBlendEdge(fg::AudioNodeDef &node, BlendEdge edge, float value)
    {
        switch(edge)
        {
        case BlendEdge::Min:
            node.blendMin = std::min(value, node.blendFadeIn);
            break;
        case BlendEdge::FadeIn:
            node.blendFadeIn = std::clamp(value, node.blendMin, node.blendFadeOut);
            break;
        case BlendEdge::FadeOut:
            node.blendFadeOut = std::clamp(value, node.blendFadeIn, node.blendMax);
            break;
        case BlendEdge::Max:
            node.blendMax = std::max(value, node.blendFadeOut);
            break;
        }
    }

    int InsertCurvePoint(std::vector<fg::AudioCurvePoint> &curve, fg::AudioCurvePoint point)
    {
        const auto at    = std::ranges::upper_bound(curve, point.x, {}, &fg::AudioCurvePoint::x);
        const auto index = static_cast<int>(at - curve.begin());
        curve.insert(at, point);
        return index;
    }

    void MoveCurvePoint(std::vector<fg::AudioCurvePoint> &curve, int index,
                        fg::AudioCurvePoint point)
    {
        if(index < 0 || index >= static_cast<int>(curve.size()))
        {
            return;
        }
        const auto i = static_cast<std::size_t>(index);
        if(i > 0)
        {
            point.x = std::max(point.x, curve[i - 1].x);
        }
        if(i + 1 < curve.size())
        {
            point.x = std::min(point.x, curve[i + 1].x);
        }
        curve[i] = point;
    }

    float AttenuationGain(const fg::AudioAttenuationDef &def, float distance)
    {
        const float min = std::max(def.minDistance, 0.0001f);
        const float max = std::max(def.maxDistance, min);
        const float d   = std::clamp(distance, min, max);
        switch(def.rolloff)
        {
        case fg::AudioRolloff::Inverse:
            return min / (min + def.rolloffFactor * (d - min));
        case fg::AudioRolloff::Linear:
            return max > min ? std::max(0.0f, 1.0f - def.rolloffFactor * (d - min) / (max - min))
                             : 1.0f;
        case fg::AudioRolloff::Exponential:
            return std::pow(d / min, -def.rolloffFactor);
        case fg::AudioRolloff::Custom:
            break;
        }
        const auto &curve = def.customCurve;
        if(curve.empty())
        {
            return 1.0f;
        }
        const float x = std::max(distance, 0.0f) / max;
        if(x <= curve.front().x)
        {
            return curve.front().y;
        }
        for(std::size_t i = 1; i < curve.size(); ++i)
        {
            if(x <= curve[i].x)
            {
                const auto &a    = curve[i - 1];
                const auto &b    = curve[i];
                const float span = b.x - a.x;
                return span > 0.0f ? std::lerp(a.y, b.y, (x - a.x) / span) : b.y;
            }
        }
        return curve.back().y;
    }

    std::span<const AttenuationPreset> AttenuationPresets()
    {
        static const std::vector<AttenuationPreset> presets = [] {
            const auto make = [](const char *name, const char *description,
                                 fg::AudioRolloff rolloff, float min, float max, float air) {
                fg::AudioAttenuationDef value;
                value.overrideSource = true;
                value.rolloff        = rolloff;
                value.minDistance    = min;
                value.maxDistance    = max;
                value.airAbsorption  = air;
                return AttenuationPreset{name, description, value};
            };
            return std::vector<AttenuationPreset>{
                make("Small detail", "Footsteps and foley: gone within a few meters.",
                     fg::AudioRolloff::Linear, 1.0f, 15.0f, 0.0f),
                make("Voice", "Speech at conversation level.", fg::AudioRolloff::Inverse, 2.0f,
                     35.0f, 0.2f),
                make("Weapon", "Loud and carries far.", fg::AudioRolloff::Inverse, 6.0f, 250.0f,
                     0.6f),
                make("Ambience", "A wide area source that fades gently.", fg::AudioRolloff::Linear,
                     8.0f, 60.0f, 0.0f),
            };
        }();
        return presets;
    }

    namespace
    {
        void collect(const fg::AudioNodeDef &node, std::set<std::string> &parameters,
                     std::vector<std::string> &clips)
        {
            if((node.kind == fg::AudioNodeKind::Blend || node.kind == fg::AudioNodeKind::Switch) &&
               !node.parameter.empty())
            {
                parameters.insert(node.parameter);
            }
            if(node.kind == fg::AudioNodeKind::Clip && !node.clip.empty())
            {
                clips.push_back(node.clip);
            }
            for(const auto &child: node.children)
            {
                collect(child, parameters, clips);
            }
        }
    } // namespace

    std::vector<std::string> EventParameters(const fg::AudioBankEventDef &event)
    {
        std::set<std::string> parameters;
        std::vector<std::string> clips;
        collect(event.root, parameters, clips);
        for(const auto &modulation: event.modulations)
        {
            if(!modulation.parameter.empty())
            {
                parameters.insert(modulation.parameter);
            }
        }
        return {parameters.begin(), parameters.end()};
    }

    std::vector<std::string> EventClips(const fg::AudioNodeDef &root)
    {
        std::set<std::string> parameters;
        std::vector<std::string> clips;
        collect(root, parameters, clips);
        return clips;
    }

    fg::AudioBankEventDef MakeEventFromClips(std::string path, std::span<const std::string> clips,
                                             fg::AudioNodeKind kind)
    {
        fg::AudioBankEventDef event;
        event.path = std::move(path);
        if(clips.size() == 1)
        {
            event.root = ClipNode(clips.front());
        }
        else if(!clips.empty())
        {
            event.root.kind = IsContainer(kind) ? kind : fg::AudioNodeKind::Random;
            for(const auto &clip: clips)
            {
                (void)AddChild(event.root, {}, ClipNode(clip));
            }
        }
        return event;
    }

    std::string UniqueEventPath(std::span<const BankView> banks, std::string_view wanted)
    {
        const auto used = [&](std::string_view path) {
            return std::ranges::any_of(banks, [&](const BankView &view) {
                return std::ranges::any_of(view.bank->events,
                                           [&](const auto &event) { return event.path == path; });
            });
        };
        std::string path(wanted);
        for(int i = 2; used(path); ++i)
        {
            path = std::string(wanted) + " " + std::to_string(i);
        }
        return path;
    }

    std::vector<EventWarning> CheckEvents(std::span<const BankView> banks,
                                          const fg::AudioMixerDefinition &mixer,
                                          const ClipExists &clipExists)
    {
        std::set<std::string_view> buses;
        std::set<std::string_view> parameters;
        for(const auto &bus: mixer.buses)
        {
            buses.insert(bus.path);
        }
        for(const auto &parameter: mixer.parameters)
        {
            parameters.insert(parameter.name);
        }
        std::map<std::string_view, int> paths;
        for(const auto &view: banks)
        {
            for(const auto &event: view.bank->events)
            {
                ++paths[event.path];
            }
        }

        std::vector<EventWarning> warnings;
        for(const auto &view: banks)
        {
            for(int i = 0; i < static_cast<int>(view.bank->events.size()); ++i)
            {
                const auto &event = view.bank->events[static_cast<std::size_t>(i)];
                std::map<std::string, EventWarning> found;
                const auto report = [&](const std::string &message) -> EventWarning & {
                    return found
                        .try_emplace(message,
                                     EventWarning {std::string(view.path), i, message, {}, {}})
                        .first->second;
                };

                if(event.path.empty())
                {
                    report("The event has no path.");
                }
                else if(paths[event.path] > 1)
                {
                    report("Another event uses the same path; only one of them plays.");
                }

                const auto bus = [&](const std::string &path) {
                    if(!buses.contains(path))
                    {
                        report("Unknown bus: " + (path.empty() ? "(none)" : path)).unknownBus = path;
                    }
                };
                bus(event.bus);
                for(const auto &send: event.sends)
                {
                    bus(send.bus);
                }

                const auto parameter = [&](const std::string &name) {
                    if(name.empty())
                    {
                        report("A blend, switch or curve has no parameter.");
                    }
                    else if(!parameters.contains(name))
                    {
                        report("Parameter not declared in the mixer: " + name).unknownParameter =
                            name;
                    }
                };
                for(const auto &modulation: event.modulations)
                {
                    parameter(modulation.parameter);
                }

                const auto walk = [&](const auto &self, const fg::AudioNodeDef &node) -> void {
                    if(node.kind == fg::AudioNodeKind::Clip)
                    {
                        if(node.clip.empty())
                        {
                            report("A clip node has no audio file.");
                        }
                        else if(!clipExists(node.clip))
                        {
                            report("Missing clip: " + node.clip);
                        }
                        return;
                    }
                    if(node.children.empty())
                    {
                        report(std::string("Empty ") + KindName(node.kind) +
                                        " container.");
                    }
                    if(node.kind == fg::AudioNodeKind::Blend ||
                       node.kind == fg::AudioNodeKind::Switch)
                    {
                        parameter(node.parameter);
                    }
                    for(const auto &child: node.children)
                    {
                        self(self, child);
                    }
                };
                walk(walk, event.root);

                for(auto &[message, warning]: found)
                {
                    warnings.push_back(std::move(warning));
                }
            }
        }
        return warnings;
    }

    fg::AudioParameterDef SuggestParameter(std::span<const BankView> banks, std::string_view name)
    {
        float min  = 0.0f;
        float max  = 0.0f;
        bool found = false;
        const auto cover = [&](float low, float high) {
            min   = found ? std::min(min, low) : low;
            max   = found ? std::max(max, high) : high;
            found = true;
        };
        const auto walk = [&](const auto &self, const fg::AudioNodeDef &node) -> void {
            if(node.parameter == name)
            {
                for(const auto &child: node.children)
                {
                    if(node.kind == fg::AudioNodeKind::Blend)
                    {
                        cover(child.blendMin, child.blendMax);
                    }
                    else if(node.kind == fg::AudioNodeKind::Switch)
                    {
                        const auto value = static_cast<float>(child.switchValue);
                        cover(value, value);
                    }
                }
            }
            for(const auto &child: node.children)
            {
                self(self, child);
            }
        };
        for(const auto &view: banks)
        {
            for(const auto &event: view.bank->events)
            {
                walk(walk, event.root);
                for(const auto &modulation: event.modulations)
                {
                    if(modulation.parameter == name && !modulation.curve.empty())
                    {
                        cover(modulation.curve.front().x, modulation.curve.back().x);
                    }
                }
            }
        }
        if(max <= min)
        {
            max = min + 1.0f;
        }
        return {.name = std::string(name), .min = min, .max = max, .defaultValue = min};
    }

    void ReplaceBus(fg::AudioBankEventDef &event, std::string_view from, std::string_view to)
    {
        if(event.bus == from)
        {
            event.bus = to;
        }
        for(auto &send: event.sends)
        {
            if(send.bus == from)
            {
                send.bus = to;
            }
        }
    }
} // namespace editoraudio

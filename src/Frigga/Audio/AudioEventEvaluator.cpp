#include "AudioEventEvaluator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace FRIGGA_NAMESPACE
{
    AudioEventEvaluator::AudioEventEvaluator(std::uint32_t seed): mRandom(seed) {}

    std::vector<AudioVoicePlan> AudioEventEvaluator::Evaluate(const AudioBankEventDef &event,
                                                              const ParameterLookup &parameter)
    {
        std::vector<AudioVoicePlan> out;
        visit(event.root, event.path + '#', {}, parameter, out);
        return out;
    }

    float AudioEventEvaluator::Sample(const AudioRange &range)
    {
        if(range.min == range.max)
        {
            return range.min;
        }
        const auto [low, high] = std::minmax(range.min, range.max);
        return std::uniform_real_distribution<float>(low, high)(mRandom);
    }

    void AudioEventEvaluator::Reset(std::string_view eventPath)
    {
        std::erase_if(mStates, [eventPath](const auto &entry) {
            const std::string_view key = entry.first;
            return key.starts_with(eventPath) && key.rfind('#') == eventPath.size();
        });
    }

    void AudioEventEvaluator::Reset()
    {
        mStates.clear();
    }

    void AudioEventEvaluator::visit(const AudioNodeDef &node, const std::string &key,
                                    AudioVoicePlan plan, const ParameterLookup &parameter,
                                    std::vector<AudioVoicePlan> &out)
    {
        plan.volumeDb += Sample(node.volumeDb);
        plan.pitchSemitones += Sample(node.pitchSemitones);
        plan.delaySec += std::max(0.0f, Sample(node.delaySec));

        if(node.kind == AudioNodeKind::Clip)
        {
            if(!node.clip.empty())
            {
                plan.clip     = node.clip;
                plan.startSec = std::max(0.0f, node.startSec);
                // An end that does not come after the start would leave nothing to play.
                plan.endSec = node.endSec > plan.startSec ? node.endSec : 0.0f;
                out.push_back(std::move(plan));
            }
            return;
        }

        const auto count = static_cast<std::uint32_t>(node.children.size());
        if(count == 0)
        {
            return;
        }
        const auto play = [&](std::uint32_t index, AudioVoicePlan childPlan) {
            // The first level follows the '#' of the event path directly.
            std::string childKey = key;
            if(!childKey.ends_with('#'))
            {
                childKey += '.';
            }
            childKey += std::to_string(index);
            visit(node.children[index], childKey, std::move(childPlan), parameter, out);
        };
        const auto value = [&]() {
            const float read = parameter ? parameter(node.parameter) : 0.0f;
            return std::isfinite(read) ? read : 0.0f;
        };

        switch(node.kind)
        {
        case AudioNodeKind::Clip:
            break;
        case AudioNodeKind::Random: {
            const auto weight = [&](std::uint32_t index) {
                const float raw = node.children[index].weight;
                return std::isfinite(raw) ? std::max(0.0f, raw) : 0.0f;
            };
            std::uint32_t playable = 0;
            for(std::uint32_t i = 0; i < count; ++i)
            {
                playable += weight(i) > 0.0f ? 1 : 0;
            }
            if(playable == 0)
            {
                return;
            }
            NodeState &state = mStates[key];
            // At least one child must stay eligible.
            const std::size_t avoid = std::min(node.avoidRepeat, playable - 1);
            if(state.recent.size() > avoid)
            {
                state.recent.erase(state.recent.begin(), state.recent.end() - avoid);
            }
            std::vector<double> weights(count);
            for(std::uint32_t i = 0; i < count; ++i)
            {
                weights[i] = std::ranges::contains(state.recent, i) ? 0.0 : weight(i);
            }
            const auto pick = static_cast<std::uint32_t>(
                std::discrete_distribution<std::uint32_t>(weights.begin(), weights.end())(mRandom));
            state.recent.push_back(pick);
            play(pick, std::move(plan));
            break;
        }
        case AudioNodeKind::Shuffle: {
            NodeState &state = mStates[key];
            // The tree may have lost children since the bag was filled.
            std::erase_if(state.bag, [count](std::uint32_t index) { return index >= count; });
            if(state.bag.empty())
            {
                state.bag.resize(count);
                std::iota(state.bag.begin(), state.bag.end(), 0u);
                std::ranges::shuffle(state.bag, mRandom);
                // The bag is drawn from the back: keep the last pick of the old one out of it.
                if(count > 1 && !state.recent.empty() && state.bag.back() == state.recent.back())
                {
                    std::uniform_int_distribution<std::uint32_t> other(0, count - 2);
                    std::swap(state.bag.back(), state.bag[other(mRandom)]);
                }
            }
            const std::uint32_t pick = state.bag.back();
            state.bag.pop_back();
            state.recent.assign(1, pick);
            play(pick, std::move(plan));
            break;
        }
        case AudioNodeKind::Sequence: {
            NodeState &state         = mStates[key];
            const std::uint32_t pick = state.next % count;
            state.next               = pick + 1;
            play(pick, std::move(plan));
            break;
        }
        case AudioNodeKind::Layers:
            for(std::uint32_t i = 0; i < count; ++i)
            {
                play(i, plan);
            }
            break;
        case AudioNodeKind::Blend:
            for(std::uint32_t i = 0; i < count; ++i)
            {
                const AudioNodeDef &child = node.children[i];
                AudioVoicePlan childPlan  = plan;
                childPlan.blends.push_back({node.parameter, child.blendMin, child.blendFadeIn,
                                            child.blendFadeOut, child.blendMax});
                play(i, std::move(childPlan));
            }
            break;
        case AudioNodeKind::Switch: {
            const auto wanted = std::lround(value());
            for(std::uint32_t i = 0; i < count; ++i)
            {
                if(node.children[i].switchValue == wanted)
                {
                    play(i, std::move(plan));
                    break;
                }
            }
            break;
        }
        }
    }

    float EvaluateAudioCurve(std::span<const AudioCurvePoint> curve, float x)
    {
        if(curve.empty())
        {
            return 0.0f;
        }
        const auto next = std::ranges::upper_bound(curve, x, {}, &AudioCurvePoint::x);
        if(next == curve.begin())
        {
            return curve.front().y;
        }
        if(next == curve.end())
        {
            return curve.back().y;
        }
        const AudioCurvePoint &from = *(next - 1);
        return std::lerp(from.y, next->y, (x - from.x) / (next->x - from.x));
    }

    float EvaluateBlend(const AudioVoicePlan::Blend &blend, float value)
    {
        // An edge without a fade is open: the outermost child keeps playing past the range.
        constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
        float gain                   = 1.0f;
        if(blend.fadeIn > blend.min && value < blend.fadeIn)
        {
            const float t = std::max(0.0f, (value - blend.min) / (blend.fadeIn - blend.min));
            gain *= std::sin(t * kQuarterTurn);
        }
        if(blend.max > blend.fadeOut && value > blend.fadeOut)
        {
            const float t = std::max(0.0f, (blend.max - value) / (blend.max - blend.fadeOut));
            gain *= std::sin(t * kQuarterTurn);
        }
        return gain;
    }

} // namespace FRIGGA_NAMESPACE

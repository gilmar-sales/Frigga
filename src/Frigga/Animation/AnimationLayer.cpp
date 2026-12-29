#include <Frigga/Animation/AnimationLayer.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        [[nodiscard]] const fra::AnimationClip *FindClip(const ModelAsset &model,
                                                         const std::string &name)
        {
            const auto it = std::ranges::find(model.clips, name, &fra::AnimationClip::name);
            return it == model.clips.end() ? nullptr : &*it;
        }

        void AdvanceTime(float &timeSec, float duration, float delta, bool loop)
        {
            if(duration <= 0.0f)
            {
                timeSec = 0.0f;
                return;
            }
            timeSec += delta;
            if(loop)
            {
                timeSec = std::fmod(timeSec, duration);
                if(timeSec < 0.0f)
                {
                    timeSec += duration;
                }
            }
            else
            {
                timeSec = std::clamp(timeSec, 0.0f, duration);
            }
        }
    } // namespace

    bool AdvanceAnimationLayer(AnimationLayer &layer, const ModelAsset &model, float deltaTime,
                               std::vector<fra::FiredAnimationEvent> *events)
    {
        if(layer.weight < layer.targetWeight)
        {
            layer.weight = std::min(layer.weight + layer.fadeRate * deltaTime, layer.targetWeight);
        }
        else
        {
            layer.weight = std::max(layer.weight - layer.fadeRate * deltaTime, layer.targetWeight);
        }
        const bool faded = layer.targetWeight <= 0.0f && layer.weight <= 0.0f;
        // A one-shot fades out together with its last frames, whose events still have to fire.
        if(faded && !layer.oneShot)
        {
            return false;
        }

        if(!layer.fromClip.empty())
        {
            layer.blend = std::min(layer.blend + layer.blendRate * deltaTime, 1.0f);
            const auto *from = FindClip(model, layer.fromClip);
            if(from == nullptr || layer.blend >= 1.0f)
            {
                layer.fromClip.clear();
                layer.blend = 1.0f;
            }
            else
            {
                AdvanceTime(layer.fromTimeSec, from->duration, deltaTime * layer.speed,
                            layer.fromLoop);
            }
        }

        const auto *clip = FindClip(model, layer.clip);
        if(clip == nullptr)
        {
            layer.finished = true;
            return !layer.oneShot;
        }
        const float previous = layer.timeSec;
        AdvanceTime(layer.timeSec, clip->duration, deltaTime * layer.speed, layer.loop);
        if(events != nullptr)
        {
            fra::CollectFiredClipEvents(*clip, previous, layer.timeSec, layer.loop, *events);
        }
        layer.finished = !layer.loop && layer.timeSec >= clip->duration;

        if(layer.oneShot && layer.targetWeight > 0.0f && layer.speed > 0.0f)
        {
            constexpr float kEpsilon = 1e-4f;
            const float remaining    = (clip->duration - layer.timeSec) / layer.speed;
            // A clip shorter than the fade plays in full and fades while holding its end.
            const bool fadesWithClip = clip->duration / layer.speed > layer.fadeOut;
            if(fadesWithClip ? remaining <= layer.fadeOut + kEpsilon : layer.finished)
            {
                layer.targetWeight = 0.0f;
                const float window = fadesWithClip ? remaining : layer.fadeOut;
                if(window > kEpsilon)
                {
                    layer.fadeRate = layer.weight / window;
                }
                else
                {
                    layer.weight = 0.0f;
                }
            }
        }
        return !(layer.targetWeight <= 0.0f && layer.weight <= 0.0f);
    }

    fra::LocalPose ApplyAnimationLayer(const AnimationLayer &layer, const ModelAsset &model,
                                       fra::LocalPose base)
    {
        const auto *clip = FindClip(model, layer.clip);
        const auto mask  = model.boneMasks.find(layer.mask);
        if(layer.weight <= 0.0f || clip == nullptr ||
           (!layer.fullBody && mask == model.boneMasks.end()))
        {
            return base;
        }

        // One-shots sample without wrapping, or the held last frame would show the first one.
        auto overlay = fra::SampleClip(model.skeleton, *clip, layer.timeSec, layer.loop);
        if(!layer.fromClip.empty())
        {
            if(const auto *from = FindClip(model, layer.fromClip))
            {
                overlay = fra::BlendLocalPoses(
                    fra::SampleClip(model.skeleton, *from, layer.fromTimeSec, layer.fromLoop),
                    overlay, layer.blend);
            }
        }
        if(layer.fullBody)
        {
            return fra::BlendLocalPoses(base, overlay, layer.weight);
        }
        return fra::BlendMasked(base, overlay, mask->second, layer.weight);
    }

} // namespace FRIGGA_NAMESPACE

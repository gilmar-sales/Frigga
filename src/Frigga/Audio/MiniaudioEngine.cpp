#include <Frigga/Audio/MiniaudioEngine.hpp>

#include "Engine/EngineImpl.hpp"

#include "Frigga/Audio/AudioBankIO.hpp"
#include <Frigga/Audio/AudioMath.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

// Every method here is main thread only; see Engine/GraphQueue.hpp for how changes reach the
// audio thread.
namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr float kDeclickSec        = 0.003f;
        constexpr float kOcclusionGlideSec = 0.15f;
        constexpr std::uint64_t kMaxBeats  = 64;

        [[nodiscard]] std::filesystem::path NormalizeBankKey(const std::filesystem::path &path)
        {
            std::error_code ec;
            return std::filesystem::weakly_canonical(path, ec).generic_string();
        }

        [[nodiscard]] bool IsDirectClipPath(std::string_view path)
        {
            std::string lower {path};
            for(char &ch : lower)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return lower.ends_with(".wav") || lower.ends_with(".ogg") || lower.ends_with(".mp3") ||
                   lower.ends_with(".flac");
        }

        void CollectClips(const AudioNodeDef &node, std::vector<const AudioNodeDef *> &out)
        {
            if(node.kind == AudioNodeKind::Clip)
            {
                if(!node.clip.empty())
                {
                    out.push_back(&node);
                }
                return;
            }
            for(const AudioNodeDef &child : node.children)
            {
                CollectClips(child, out);
            }
        }

        void CollectParameters(const AudioNodeDef &node, std::vector<std::string> &out)
        {
            if(node.kind == AudioNodeKind::Blend || node.kind == AudioNodeKind::Switch)
            {
                out.push_back(node.parameter);
            }
            for(const AudioNodeDef &child : node.children)
            {
                CollectParameters(child, out);
            }
        }

        [[nodiscard]] std::vector<std::string> EventParameters(const AudioBankEventDef &event)
        {
            std::vector<std::string> names;
            CollectParameters(event.root, names);
            for(const AudioModulationDef &modulation : event.modulations)
            {
                names.push_back(modulation.parameter);
            }
            std::ranges::sort(names);
            const auto [first, last] = std::ranges::unique(names);
            names.erase(first, last);
            std::erase(names, std::string {});
            return names;
        }
    } // namespace

    // --- Impl: setup and events -------------------------------------------------------------

    bool MiniaudioEngine::Impl::initialize()
    {
        if(backend)
        {
            return true;
        }

        auto            started = std::make_unique<mix::Backend>();
        const ma_result result  = started->Start(options.sampleRate);
        if(result != MA_SUCCESS)
        {
            if(logger)
            {
                logger->LogError("miniaudio ma_engine_init failed ({})", static_cast<int>(result));
            }
            return false;
        }

        backend    = std::move(started);
        lastUpdate = 0;
        mixer.Attach(*backend);
        applyListener();
        if(!options.offline)
        {
            // Returns at once: the device opens on its own thread.
            backend->Connect({.make       = options.output ? options.output : &mix::MakeSystemOutput,
                              .sampleRate = options.sampleRate,
                              .graceSec   = options.deviceGraceSec,
                              .retrySec   = options.deviceRetrySec});
        }
        if(logger)
        {
            logger->LogInformation("miniaudio engine initialized");
        }
        return true;
    }

    void MiniaudioEngine::Impl::shutdown()
    {
        if(backend)
        {
            // From here on this thread owns the graph.
            backend->Disconnect();
            backend->Queue().Run();
            instances.clear();
            mixer.Detach();
            backend.reset();
        }
        banks.clear();
        events.clear();
        lastStart.clear();
        globals.clear();
        clips.Clear();
        evaluator.Reset();
        clock = {};
    }

    std::filesystem::path MiniaudioEngine::Impl::clipPath(const std::string &clip) const
    {
        const std::filesystem::path path {clip};
        return path.is_absolute() ? path : clipRoot / path;
    }

    MiniaudioEngine::Impl::Event MiniaudioEngine::Impl::resolve(std::string_view eventPath) const
    {
        if(const auto it = events.find(std::string(eventPath)); it != events.end())
        {
            return it->second;
        }
        if(!IsDirectClipPath(eventPath))
        {
            return nullptr;
        }
        const std::string clip {eventPath};
        std::error_code   ec;
        if(!std::filesystem::is_regular_file(clipPath(clip), ec))
        {
            return nullptr;
        }
        auto event       = std::make_shared<AudioBankEventDef>();
        event->path      = clip;
        event->root.clip = clip;
        return event;
    }

    bool MiniaudioEngine::Impl::preload(const AudioBankEventDef &event)
    {
        std::vector<const AudioNodeDef *> leaves;
        CollectClips(event.root, leaves);
        bool any = false;
        for(const AudioNodeDef *leaf : leaves)
        {
            const auto path = clipPath(leaf->clip);
            const auto info = clips.Probe(path);
            if(!info)
            {
                continue;
            }
            if(event.stream || info->seconds > kStreamAboveSec ||
               clips.Load(path, backend->SampleRate()) != nullptr)
            {
                any = true;
            }
        }
        return any;
    }

    void MiniaudioEngine::Impl::applyListener() const
    {
        if(!backend)
        {
            return;
        }
        ma_engine *engine = backend->Engine();
        ma_engine_listener_set_position(engine, 0, listenerPosition.x, listenerPosition.y,
                                        listenerPosition.z);
        ma_engine_listener_set_direction(engine, 0, listenerForward.x, listenerForward.y,
                                         listenerForward.z);
        ma_engine_listener_set_world_up(engine, 0, listenerUp.x, listenerUp.y, listenerUp.z);
        ma_engine_listener_set_velocity(engine, 0, listenerVelocity.x, listenerVelocity.y,
                                        listenerVelocity.z);
    }

    MiniaudioEngine::Impl::Instance *MiniaudioEngine::Impl::find(AudioEventInstance instance)
    {
        const auto it = instances.find(instance.id);
        return it == instances.end() || it->second.released ? nullptr : &it->second;
    }

    const MiniaudioEngine::Impl::Instance *MiniaudioEngine::Impl::find(
        AudioEventInstance instance) const
    {
        const auto it = instances.find(instance.id);
        return it == instances.end() || it->second.released ? nullptr : &it->second;
    }

    void MiniaudioEngine::Impl::update(float deltaTime)
    {
        if(!backend)
        {
            return;
        }
        const auto change = backend->Advance(deltaTime);
        if(logger && change == mix::DeviceLink::Change::Consuming)
        {
            logger->LogInformation("Audio output: {}", backend->Device()->Description());
        }
        else if(logger && change == mix::DeviceLink::Change::Silent)
        {
            const std::string device = backend->Device()->Description();
            logger->LogWarning("Audio output {} is not taking audio: running silently",
                               device.empty() ? "(none could be opened)" : device);
        }

        const std::uint64_t time = now();
        // Retriggers are placed this far ahead, to the sample, even at a low frame rate.
        const std::uint64_t horizon =
            std::max(backend->Frames(0.1f), 2 * (time - lastUpdate));
        lastUpdate = time;

        mixer.Apply(time);
        for(auto &[id, instance] : instances)
        {
            syncPause(instance);
            retrigger(instance, std::min<std::uint64_t>(horizon, backend->SampleRate()));
            refresh(instance);
        }
        sweep();
        manage();
    }

    // --- Public interface ---------------------------------------------------------------------

    MiniaudioEngine::MiniaudioEngine(const skr::Arc<skr::Logger<MiniaudioEngine>> &logger)
        : MiniaudioEngine(logger, AudioEngineOptions {})
    {
    }

    MiniaudioEngine::MiniaudioEngine(const skr::Arc<skr::Logger<MiniaudioEngine>> &logger,
                                     AudioEngineOptions                             options)
        : mImpl(std::make_unique<Impl>(logger, options))
    {
    }

    MiniaudioEngine::~MiniaudioEngine()
    {
        mImpl->shutdown();
    }

    bool MiniaudioEngine::IsInitialized() const
    {
        return mImpl->backend != nullptr;
    }

    bool MiniaudioEngine::Initialize()
    {
        return mImpl->initialize();
    }

    void MiniaudioEngine::Update(float deltaTime)
    {
        mImpl->update(deltaTime);
    }

    void MiniaudioEngine::Shutdown()
    {
        mImpl->shutdown();
    }

    void MiniaudioEngine::RenderOffline(float *stereo, std::uint32_t frames)
    {
        if(!mImpl->backend || !mImpl->options.offline)
        {
            std::fill_n(stereo, 2 * static_cast<std::size_t>(frames), 0.0f);
            return;
        }
        mImpl->backend->Mix(stereo, frames);
    }

    void MiniaudioEngine::SetClipRoot(std::filesystem::path root)
    {
        mImpl->clipRoot = std::move(root);
        mImpl->clips.Clear();
    }

    bool MiniaudioEngine::LoadBank(const std::filesystem::path &absolutePath,
                                   std::vector<std::string> &outEventPaths)
    {
        if(!Initialize())
        {
            return false;
        }

        const auto key = NormalizeBankKey(absolutePath);
        if(mImpl->banks.contains(key))
        {
            outEventPaths = mImpl->banks[key];
            return true;
        }

        AudioBankDefinition bank;
        std::string         parseError;
        if(!LoadAudioBankFile(absolutePath, bank, &parseError))
        {
            if(mImpl->logger)
            {
                mImpl->logger->LogError("Invalid audio bank '{}': {}", absolutePath.string(),
                                        parseError);
            }
            return false;
        }

        mImpl->clips.Clear();
        outEventPaths.clear();
        for(AudioBankEventDef &event : bank.events)
        {
            if(event.path.empty())
            {
                continue;
            }
            std::vector<const AudioNodeDef *> leaves;
            CollectClips(event.root, leaves);
            bool playable = false;
            for(const AudioNodeDef *leaf : leaves)
            {
                std::error_code ec;
                if(std::filesystem::is_regular_file(mImpl->clipPath(leaf->clip), ec))
                {
                    playable = true;
                }
                else if(mImpl->logger)
                {
                    mImpl->logger->LogWarning("Audio bank '{}' references missing clip '{}'",
                                              absolutePath.string(), leaf->clip);
                }
            }
            if(!playable)
            {
                continue;
            }
            outEventPaths.push_back(event.path);
            mImpl->evaluator.Reset(event.path);
            const std::string path = event.path;
            mImpl->events[path] = std::make_shared<const AudioBankEventDef>(std::move(event));
        }
        mImpl->banks.emplace(key, outEventPaths);

        if(mImpl->logger)
        {
            mImpl->logger->LogInformation("Loaded audio bank '{}' ({} events)",
                                          absolutePath.string(), outEventPaths.size());
        }
        return true;
    }

    bool MiniaudioEngine::UnloadBank(const std::filesystem::path &absolutePath)
    {
        const auto it = mImpl->banks.find(NormalizeBankKey(absolutePath));
        if(it == mImpl->banks.end())
        {
            return false;
        }
        for(const auto &eventPath : it->second)
        {
            mImpl->events.erase(eventPath);
        }
        mImpl->banks.erase(it);
        mImpl->clips.Clear();
        return true;
    }

    std::vector<std::filesystem::path> MiniaudioEngine::GetLoadedBanks() const
    {
        std::vector<std::filesystem::path> banks;
        banks.reserve(mImpl->banks.size());
        for(const auto &[path, events] : mImpl->banks)
        {
            banks.push_back(path);
        }
        return banks;
    }

    void MiniaudioEngine::OverrideEvent(const AudioBankEventDef &event)
    {
        mImpl->events[event.path] = std::make_shared<const AudioBankEventDef>(event);
        mImpl->evaluator.Reset(event.path);
    }

    std::optional<AudioEventInfo> MiniaudioEngine::GetEventInfo(std::string_view eventPath) const
    {
        const auto event = mImpl->resolve(eventPath);
        if(!event)
        {
            return std::nullopt;
        }

        AudioEventInfo info {.path        = std::string(eventPath),
                             .parameters  = EventParameters(*event),
                             .bpm         = event->bpm,
                             .beatsPerBar = event->beatsPerBar};
        std::vector<const AudioNodeDef *> leaves;
        CollectClips(event->root, leaves);
        bool first = true;
        for(const AudioNodeDef *leaf : leaves)
        {
            const auto clip = mImpl->clips.Probe(mImpl->clipPath(leaf->clip));
            if(!clip)
            {
                continue;
            }
            const auto  full  = static_cast<float>(clip->seconds);
            const float end   = leaf->endSec > leaf->startSec ? std::min(leaf->endSec, full) : full;
            const float length = std::max(0.0f, end - leaf->startSec);
            info.minDurationSec = first ? length : std::min(info.minDurationSec, length);
            info.maxDurationSec = std::max(info.maxDurationSec, length);
            first               = false;
        }
        return info;
    }

    std::optional<AudioAttenuationDef> MiniaudioEngine::GetEventAttenuation(
        std::string_view eventPath) const
    {
        const auto event = mImpl->resolve(eventPath);
        return event ? std::optional(event->attenuation) : std::nullopt;
    }

    AudioEventInstance MiniaudioEngine::CreateEventInstance(std::string_view eventPath)
    {
        if(!Initialize())
        {
            return {};
        }
        mImpl->sweep();

        const auto event = mImpl->resolve(eventPath);
        if(!event)
        {
            if(mImpl->logger)
            {
                mImpl->logger->LogWarning("Unknown audio event '{}'", eventPath);
            }
            return {};
        }
        if(!mImpl->preload(*event))
        {
            if(mImpl->logger)
            {
                mImpl->logger->LogError("No clip of event '{}' could be loaded", eventPath);
            }
            return {};
        }

        const std::uint64_t id       = mImpl->nextId++;
        Impl::Instance     &instance = mImpl->instances[id];
        instance.id                  = id;
        instance.eventPath           = std::string(eventPath);
        instance.event               = event;
        return AudioEventInstance {.id = id};
    }

    void MiniaudioEngine::ReleaseEventInstance(AudioEventInstance instance)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return;
        }
        // A fade already running is left to finish.
        if(entry->state == Impl::State::Playing && !entry->stopping)
        {
            mImpl->stop(*entry, mImpl->now(), mImpl->backend->Frames(kDeclickSec));
            entry->state = Impl::State::Stopped;
        }
        entry->released = true;
        mImpl->sweep();
    }

    bool MiniaudioEngine::StartEvent(AudioEventInstance instance)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return false;
        }
        mImpl->sweep();
        return mImpl->start(*entry, mImpl->now());
    }

    bool MiniaudioEngine::StartEventSynced(AudioEventInstance instance, AudioSync sync)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return false;
        }
        mImpl->sweep();
        return mImpl->start(*entry, mImpl->boundary(sync));
    }

    void MiniaudioEngine::StopEvent(AudioEventInstance instance, bool allowFadeOut)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return;
        }
        if(allowFadeOut)
        {
            StopEventFaded(instance, entry->event->fadeOutSec);
            return;
        }
        if(entry->state == Impl::State::Playing)
        {
            mImpl->stop(*entry, mImpl->now(), mImpl->backend->Frames(kDeclickSec));
            entry->state       = Impl::State::Stopped;
            entry->nextTrigger = mix::kNever;
        }
    }

    void MiniaudioEngine::StopEventFaded(AudioEventInstance instance, float fadeSec,
                                         AudioSync sync)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr || entry->state != Impl::State::Playing)
        {
            return;
        }
        const std::uint64_t at   = mImpl->boundary(sync);
        const std::uint64_t fade =
            mImpl->backend->Frames(std::max(fadeSec, kDeclickSec));
        mImpl->release(*entry, at, fade);
        mImpl->sweep();
    }

    void MiniaudioEngine::PauseEvent(AudioEventInstance instance, bool paused)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr || entry->state != Impl::State::Playing || entry->paused == paused)
        {
            return;
        }
        entry->paused = paused;
        mImpl->syncPause(*entry);
        if(!paused)
        {
            mImpl->manage();
        }
    }

    void MiniaudioEngine::SetEventVolume(AudioEventInstance instance, float volume)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->volume = std::max(0.0f, volume);
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventPitch(AudioEventInstance instance, float pitch)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->pitch = std::max(0.01f, pitch);
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventLoop(AudioEventInstance instance, bool loop)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->loop = loop;
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventSpatialization(AudioEventInstance instance, bool enabled)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->spatial = enabled;
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventMinMaxDistance(AudioEventInstance instance, float minDistance,
                                                 float maxDistance)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->distances = std::pair(minDistance, maxDistance);
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventAttenuation(AudioEventInstance instance,
                                              const AudioAttenuationDef &attenuation)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            auto event         = std::make_shared<AudioBankEventDef>(*entry->event);
            event->attenuation = attenuation;
            entry->event       = std::move(event);
            mImpl->refresh(*entry);
        }
    }

    bool MiniaudioEngine::SetEventParameter(AudioEventInstance instance, std::string_view name,
                                            float value)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return false;
        }
        if(name == "volume")
        {
            SetEventVolume(instance, value);
            return true;
        }
        if(name == "pitch")
        {
            SetEventPitch(instance, value);
            return true;
        }

        bool  known     = std::ranges::contains(EventParameters(*entry->event), name);
        float smoothing = 0.0f;
        for(const AudioParameterDef &def : mImpl->mixer.Definition().parameters)
        {
            if(def.name == name)
            {
                known     = true;
                value     = std::clamp(value, def.min, std::max(def.min, def.max));
                smoothing = def.smoothingSec;
            }
        }
        if(entry->state == Impl::State::Playing && smoothing > 0.0f)
        {
            const float from = mImpl->parameter(*entry, name);
            auto &glide      = entry->parameters.try_emplace(std::string(name),
                                                             mix::Glide::Of(from))
                              .first->second;
            glide.Aim(value, mImpl->now(), mImpl->backend->Frames(smoothing));
        }
        else
        {
            entry->parameters[std::string(name)] = mix::Glide::Of(value);
        }
        mImpl->refresh(*entry);
        return known;
    }

    void MiniaudioEngine::SetEvent3DAttributes(AudioEventInstance instance,
                                               const fra::Vec3 &position,
                                               const fra::Vec3 &velocity)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->position = position;
            entry->velocity = velocity;
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventDirection(AudioEventInstance instance, const fra::Vec3 &forward)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->direction = forward;
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventFadeIn(AudioEventInstance instance, float fadeSec)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            entry->fadeIn = std::max(0.0f, fadeSec);
        }
    }

    void MiniaudioEngine::SetEventOcclusion(AudioEventInstance instance, float occlusion)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            const float value = std::clamp(occlusion, 0.0f, 1.0f);
            if(entry->state == Impl::State::Playing)
            {
                if(entry->occlusion.to != value)
                {
                    entry->occlusion.Aim(value, mImpl->now(),
                                         mImpl->backend->Frames(kOcclusionGlideSec));
                }
            }
            else
            {
                entry->occlusion = mix::Glide::Of(value);
            }
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SetEventSend(AudioEventInstance instance, std::string_view busPath,
                                       float gainDb)
    {
        if(Impl::Instance *entry = mImpl->find(instance))
        {
            if(gainDb <= kSilenceDb)
            {
                entry->sends.erase(std::string(busPath));
            }
            else
            {
                entry->sends[std::string(busPath)] = gainDb;
            }
            mImpl->refresh(*entry);
        }
    }

    void MiniaudioEngine::SeekEvent(AudioEventInstance instance, float seconds)
    {
        Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return;
        }
        const auto frames = static_cast<double>(mImpl->backend->Frames(seconds));
        if(entry->state != Impl::State::Playing)
        {
            entry->seek = frames;
            return;
        }
        const std::uint64_t time = mImpl->now();
        for(const auto &voice : entry->voices)
        {
            // Sources are positioned when created: a real voice gets a new one.
            mImpl->retire(*voice);
            voice->cursor = std::min(frames, static_cast<double>(voice->length - 1));
            voice->anchor = voice->pausedAt != mix::kNever ? mix::kNever
                                                           : std::max(time, voice->startFrame);
            voice->played = true;
            voice->demoteAt = mix::kNever;
        }
        mImpl->manage();
    }

    float MiniaudioEngine::GetEventTime(AudioEventInstance instance) const
    {
        const Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr || entry->voices.empty())
        {
            return 0.0f;
        }
        const Impl::Voice &voice = *entry->voices.front();
        const double       frame = voice.real
                                       ? static_cast<double>(voice.real->source.Position())
                                       : mImpl->position(*entry, voice, mImpl->now());
        return static_cast<float>(frame / mImpl->backend->SampleRate());
    }

    bool MiniaudioEngine::IsEventPlaying(AudioEventInstance instance) const
    {
        const Impl::Instance *entry = mImpl->find(instance);
        return entry != nullptr && entry->state == Impl::State::Playing &&
               !mImpl->paused(*entry) && !mImpl->finished(*entry);
    }

    bool MiniaudioEngine::IsEventAtEnd(AudioEventInstance instance) const
    {
        const Impl::Instance *entry = mImpl->find(instance);
        if(entry == nullptr)
        {
            return true;
        }
        if(entry->state != Impl::State::Playing)
        {
            return entry->state == Impl::State::Stopped;
        }
        return !mImpl->paused(*entry) && mImpl->finished(*entry);
    }

    void MiniaudioEngine::SetListenerTransform(const fra::Vec3 &position,
                                               const fra::Quat &rotation)
    {
        mImpl->listenerPosition = position;
        mImpl->listenerForward  = fra::Normalize(rotation * fra::Vec3(0.0f, 0.0f, -1.0f));
        mImpl->listenerUp       = fra::Normalize(rotation * fra::Vec3(0.0f, 1.0f, 0.0f));
        mImpl->applyListener();
    }

    void MiniaudioEngine::SetListenerVelocity(const fra::Vec3 &velocity)
    {
        mImpl->listenerVelocity = velocity;
        mImpl->applyListener();
    }

    // --- Mixer --------------------------------------------------------------------------------

    bool MiniaudioEngine::SetMixer(const AudioMixerDefinition &mixer, std::string *error)
    {
        const auto problems = ValidateAudioMixer(mixer);
        if(!problems.empty())
        {
            if(error != nullptr)
            {
                *error = problems.front();
            }
            return false;
        }

        mix::GraphQueue::Ops               ops;
        std::vector<std::shared_ptr<void>> removed;
        mImpl->mixer.Set(mixer, ops, removed);
        if(mImpl->backend)
        {
            // Voices move in the same block the buses are rewired.
            for(auto &[id, instance] : mImpl->instances)
            {
                for(const auto &voice : instance.voices)
                {
                    mImpl->compute(instance, *voice, ops);
                }
            }
            mImpl->backend->Queue().Push(std::move(ops));
            for(auto &object : removed)
            {
                mImpl->backend->Queue().Retire(std::move(object));
            }
            mImpl->refreshAll();
            mImpl->manage();
        }
        return true;
    }

    const AudioMixerDefinition &MiniaudioEngine::GetMixer() const
    {
        return mImpl->mixer.Definition();
    }

    std::vector<AudioBusInfo> MiniaudioEngine::GetMixerBuses() const
    {
        std::vector<AudioBusInfo> buses;
        for(const auto &bus : mImpl->mixer.Buses())
        {
            buses.push_back({.path   = bus.def.path,
                             .volume = DbToGain(bus.faderDb.to),
                             .muted  = bus.muted});
        }
        return buses;
    }

    std::vector<AudioVcaInfo> MiniaudioEngine::GetMixerVcas() const
    {
        return {};
    }

    void MiniaudioEngine::SetVcaVolume(std::string_view /*vcaPath*/, float /*volume*/)
    {
    }

    void MiniaudioEngine::SetBusVolume(std::string_view busPath, float volume)
    {
        SetBusVolumeDb(busPath, GainToDb(volume));
    }

    void MiniaudioEngine::SetBusVolumeDb(std::string_view busPath, float volumeDb, float fadeSec)
    {
        if(auto *bus = mImpl->mixer.Find(busPath))
        {
            const std::uint64_t time   = mImpl->now();
            const std::uint64_t frames = mImpl->backend ? mImpl->backend->Frames(fadeSec) : 0;
            bus->faderDb.Aim(std::max(volumeDb, kSilenceDb), time, frames);
            mImpl->mixer.Apply(time);
        }
    }

    void MiniaudioEngine::SetBusMute(std::string_view busPath, bool muted)
    {
        if(auto *bus = mImpl->mixer.Find(busPath))
        {
            bus->muted = muted;
            mImpl->mixer.Apply(mImpl->now());
        }
    }

    void MiniaudioEngine::SetBusSolo(std::string_view busPath, bool solo)
    {
        if(auto *bus = mImpl->mixer.Find(busPath))
        {
            bus->solo = solo;
            mImpl->mixer.Apply(mImpl->now());
            mImpl->refreshAll();
        }
    }

    void MiniaudioEngine::SetBusPaused(std::string_view busPath, bool paused)
    {
        if(auto *bus = mImpl->mixer.Find(busPath))
        {
            bus->paused = paused;
            mImpl->refreshAll();
        }
    }

    bool MiniaudioEngine::SetBusEffectParam(std::string_view busPath, std::string_view effectId,
                                            std::string_view paramKey, float value)
    {
        if(!mImpl->mixer.SetEffectParam(busPath, effectId, paramKey, value))
        {
            return false;
        }
        mImpl->mixer.Apply(mImpl->now());
        return true;
    }

    bool MiniaudioEngine::SetBusEffectBypass(std::string_view busPath, std::string_view effectId,
                                             bool bypass)
    {
        return mImpl->mixer.SetEffectBypass(busPath, effectId, bypass);
    }

    std::vector<AudioBusMeter> MiniaudioEngine::GetBusMeters() const
    {
        return mImpl->mixer.Meters();
    }

    bool MiniaudioEngine::ApplySnapshot(std::string_view name, float fadeSec)
    {
        const std::uint64_t time = mImpl->now();
        const std::uint32_t rate = mImpl->backend ? mImpl->backend->SampleRate() : 0;
        if(!mImpl->mixer.ApplySnapshot(name, fadeSec, time, rate))
        {
            return false;
        }
        mImpl->mixer.Apply(time);
        return true;
    }

    std::string MiniaudioEngine::GetActiveSnapshot() const
    {
        return mImpl->mixer.ActiveSnapshot();
    }

    void MiniaudioEngine::SetGlobalParameter(std::string_view name, float value)
    {
        float smoothing = 0.0f;
        float from      = value;
        for(const AudioParameterDef &def : mImpl->mixer.Definition().parameters)
        {
            if(def.name == name)
            {
                value     = std::clamp(value, def.min, std::max(def.min, def.max));
                from      = def.defaultValue;
                smoothing = def.smoothingSec;
            }
        }
        auto &glide =
            mImpl->globals.try_emplace(std::string(name), mix::Glide::Of(from)).first->second;
        const std::uint64_t frames = mImpl->backend ? mImpl->backend->Frames(smoothing) : 0;
        glide.Aim(value, mImpl->now(), frames);
        mImpl->refreshAll();
    }

    float MiniaudioEngine::GetGlobalParameter(std::string_view name) const
    {
        if(const auto it = mImpl->globals.find(name); it != mImpl->globals.end())
        {
            return it->second.to;
        }
        for(const AudioParameterDef &def : mImpl->mixer.Definition().parameters)
        {
            if(def.name == name)
            {
                return def.defaultValue;
            }
        }
        return 0.0f;
    }

    // --- Music clock and diagnostics -----------------------------------------------------------

    void MiniaudioEngine::StartMusicClock(float bpm, int beatsPerBar)
    {
        if(!(bpm > 0.0f) || !Initialize())
        {
            return;
        }
        mImpl->clock = {
            .running       = true,
            .origin        = static_cast<double>(mImpl->now() + mImpl->backend->Margin()),
            .framesPerBeat = mImpl->backend->SampleRate() * 60.0 / bpm,
            .beatsPerBar   = std::max(1, beatsPerBar),
        };
    }

    void MiniaudioEngine::StopMusicClock()
    {
        mImpl->clock = {};
    }

    std::vector<AudioBeat> MiniaudioEngine::DrainBeats()
    {
        std::vector<AudioBeat> beats;
        Impl::Clock           &clock = mImpl->clock;
        const auto             time  = static_cast<double>(mImpl->now());
        if(!clock.running || time < clock.origin)
        {
            return beats;
        }
        const auto latest =
            static_cast<std::uint64_t>((time - clock.origin) / clock.framesPerBeat);
        if(latest >= kMaxBeats)
        {
            // Nobody drained for a while: only the recent ones are of use.
            clock.nextBeat = std::max(clock.nextBeat, latest - kMaxBeats + 1);
        }
        const auto perBar = static_cast<std::uint64_t>(clock.beatsPerBar);
        for(; clock.nextBeat <= latest; ++clock.nextBeat)
        {
            beats.push_back({.bar  = static_cast<int>(clock.nextBeat / perBar),
                             .beat = static_cast<int>(clock.nextBeat % perBar)});
        }
        return beats;
    }

    AudioEngineStats MiniaudioEngine::GetStats() const
    {
        AudioEngineStats stats {.stolen = mImpl->stolen, .rejected = mImpl->rejected};
        if(mImpl->backend)
        {
            stats.sampleRate = mImpl->backend->SampleRate();
            stats.dspLoad    = mImpl->backend->DspLoad();
        }
        for(const auto &[id, instance] : mImpl->instances)
        {
            stats.instances += instance.released ? 0 : 1;
            for(const auto &voice : instance.voices)
            {
                if(!mImpl->finished(instance, *voice))
                {
                    ++(voice->real ? stats.realVoices : stats.virtualVoices);
                }
            }
        }
        return stats;
    }

    std::vector<AudioVoiceInfo> MiniaudioEngine::GetVoices() const
    {
        std::vector<AudioVoiceInfo> voices;
        for(const auto &[id, instance] : mImpl->instances)
        {
            for(const auto &voice : instance.voices)
            {
                if(mImpl->finished(instance, *voice))
                {
                    continue;
                }
                const double frame = voice->real
                                         ? static_cast<double>(voice->real->source.Position())
                                         : mImpl->position(instance, *voice, mImpl->now());
                voices.push_back({
                    .instance  = id,
                    .eventPath = instance.eventPath,
                    .clip      = voice->plan.clip,
                    .bus       = mImpl->mixer.Buses()[voice->bus].def.path,
                    .timeSec   = static_cast<float>(frame / mImpl->backend->SampleRate()),
                    .gain      = voice->loudness * mImpl->mixer.ChainGain(voice->bus),
                    .distance  = voice->distance,
                    .is3D      = instance.spatial,
                    .isVirtual = !voice->real,
                    .paused    = voice->pausedAt != mix::kNever,
                });
            }
        }
        return voices;
    }

    std::optional<WaveformData> MiniaudioEngine::DecodeWaveform(
        const std::filesystem::path &absolutePath, int targetPeakCount) const
    {
        if(targetPeakCount <= 0)
        {
            return std::nullopt;
        }

        ma_decoder        decoder {};
        ma_decoder_config config   = ma_decoder_config_init(ma_format_f32, 0, 0);
        const auto        clipPath = mix::PathForMiniaudio(absolutePath);
        if(ma_decoder_init_file(clipPath.c_str(), &config, &decoder) != MA_SUCCESS)
        {
            return std::nullopt;
        }

        WaveformData data {
            .sampleRate = static_cast<int>(decoder.outputSampleRate),
            .channels   = static_cast<int>(decoder.outputChannels),
        };

        ma_uint64 totalFrames = 0;
        (void)ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
        if(decoder.outputSampleRate > 0)
        {
            data.durationSec =
                static_cast<float>(totalFrames) / static_cast<float>(decoder.outputSampleRate);
        }

        if(decoder.outputChannels == 0)
        {
            ma_decoder_uninit(&decoder);
            return std::nullopt;
        }

        // Block reads instead of one ma_decoder_read_pcm_frames(1) per sample.
        constexpr std::size_t kBlockFrames = 4096;
        const std::size_t     channels     = decoder.outputChannels;
        std::vector<float>    blockBuffer(kBlockFrames * channels);

        (void)ma_decoder_seek_to_pcm_frame(&decoder, 0);
        // Buckets split the whole clip evenly, so peak i of n starts at i / n of its duration.
        const ma_uint64 buckets =
            std::min(totalFrames, static_cast<ma_uint64>(targetPeakCount));
        data.peaks.reserve(static_cast<std::size_t>(buckets));

        ma_uint64 start = 0;
        for(ma_uint64 bucket = 0; bucket < buckets; ++bucket)
        {
            const ma_uint64 end       = (bucket + 1) * totalFrames / buckets;
            float           peak      = 0.0f;
            ma_uint64       remaining = end - start;
            start                     = end;
            while(remaining > 0)
            {
                const ma_uint64 want       = std::min<ma_uint64>(remaining, kBlockFrames);
                ma_uint64       framesRead = 0;
                if(ma_decoder_read_pcm_frames(&decoder, blockBuffer.data(), want, &framesRead) !=
                       MA_SUCCESS ||
                   framesRead == 0)
                {
                    break;
                }
                for(ma_uint64 i = 0; i < framesRead * channels; ++i)
                {
                    peak = std::max(peak, std::abs(blockBuffer[i]));
                }
                remaining -= framesRead;
            }
            data.peaks.push_back(peak);
        }

        ma_decoder_uninit(&decoder);
        return data;
    }

} // namespace FRIGGA_NAMESPACE

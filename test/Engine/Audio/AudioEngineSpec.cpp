// The engine mixes without a device here, so every expectation is about the samples that
// would have reached the speakers.

#include <Frigga/Audio/AudioMath.hpp>
#include <Frigga/Audio/MiniaudioEngine.hpp>

#include <Skirnir/Skirnir.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr std::uint32_t kRate  = 48000;
    constexpr std::uint32_t kBlock = 256;

    /// 32 bit float WAV, so what is written is what is decoded.
    void WriteWav(const std::filesystem::path &path, std::uint16_t channels,
                  const std::vector<float> &samples)
    {
        std::ofstream out(path, std::ios::binary);
        const auto    put = [&](auto value) {
            out.write(reinterpret_cast<const char *>(&value), sizeof(value));
        };
        const auto bytes = static_cast<std::uint32_t>(samples.size() * sizeof(float));
        out << "RIFF";
        put(std::uint32_t {36} + bytes);
        out << "WAVEfmt ";
        put(std::uint32_t {16});
        put(std::uint16_t {3});
        put(channels);
        put(kRate);
        put(std::uint32_t {kRate * channels * 4});
        put(static_cast<std::uint16_t>(channels * 4));
        put(std::uint16_t {32});
        out << "data";
        put(bytes);
        out.write(reinterpret_cast<const char *>(samples.data()), bytes);
    }

    std::vector<float> Constant(std::size_t frames, float value)
    {
        return std::vector<float>(frames, value);
    }

    /// Stereo with a level per side, so two sounds can be told apart in one output.
    std::vector<float> Sides(std::size_t frames, float left, float right)
    {
        std::vector<float> samples(frames * 2);
        for(std::size_t i = 0; i < frames; ++i)
        {
            samples[2 * i]     = left;
            samples[2 * i + 1] = right;
        }
        return samples;
    }

    /// The value of a frame says where in the clip it is.
    constexpr std::size_t kRampFrames = 96000;

    std::vector<float> Ramp()
    {
        std::vector<float> samples(kRampFrames);
        for(std::size_t i = 0; i < kRampFrames; ++i)
        {
            samples[i] = static_cast<float>(i) / kRampFrames;
        }
        return samples;
    }

    struct Output
    {
        std::vector<float> left;
        std::vector<float> right;

        [[nodiscard]] float LargestStep(std::size_t from = 0) const
        {
            float step = 0.0f;
            for(std::size_t i = from + 1; i < left.size(); ++i)
            {
                step = std::max(step, std::abs(left[i] - left[i - 1]));
            }
            return step;
        }
    };

    /// A device the test drives: it asks for audio only when told to.
    struct FakeDevice
    {
        std::atomic<bool>        neverOpens {false};
        std::atomic<bool>        fails {false};
        std::atomic<int>         opens {0};
        std::atomic<bool>        release {false};
        std::mutex               mutex;
        fg::IAudioOutput::Render render;

        /// Asks for one block, as a device callback would; false while none is open.
        bool Pump(float *peak = nullptr)
        {
            const std::lock_guard lock(mutex);
            if(!render)
            {
                return false;
            }
            std::vector<float> block(2 * kBlock);
            render(block.data(), kBlock);
            if(peak != nullptr)
            {
                *peak = std::ranges::max(block);
            }
            return true;
        }
    };

    class FakeOutput final: public fg::IAudioOutput
    {
      public:
        explicit FakeOutput(std::shared_ptr<FakeDevice> device) : mDevice(std::move(device))
        {
        }

        bool Open(std::uint32_t, Render render) override
        {
            ++mDevice->opens;
            // A sound server that never answers.
            while(mDevice->neverOpens && !mDevice->release)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if(mDevice->fails)
            {
                return false;
            }
            const std::lock_guard lock(mDevice->mutex);
            mDevice->render = std::move(render);
            return true;
        }

        void Close() override
        {
            const std::lock_guard lock(mDevice->mutex);
            mDevice->render = nullptr;
        }

        std::string Description() const override
        {
            return "fake";
        }

      private:
        std::shared_ptr<FakeDevice> mDevice;
    };

    class AudioEngine: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            root = std::filesystem::temp_directory_path() /
                   ("frigga-audio-engine-" + std::to_string(stamp));
            std::filesystem::create_directories(root);
            WriteWav(root / "dc.wav", 1, Constant(48000, 0.5f));
            WriteWav(root / "short.wav", 1, Constant(1000, 0.5f));
            WriteWav(root / "ramp.wav", 1, Ramp());
            WriteWav(root / "left.wav", 2, Sides(48000, 0.5f, 0.0f));
            WriteWav(root / "right.wav", 2, Sides(48000, 0.0f, 0.25f));

            auto options = skr::MakeArc<skr::LoggerOptions>();
            options->AddSink(skr::MakeArc<skr::NullSink>());
            engine = skr::MakeArc<fg::MiniaudioEngine>(
                skr::MakeArc<skr::Logger<fg::MiniaudioEngine>>(options),
                fg::AudioEngineOptions {.offline = true, .sampleRate = kRate});
            engine->SetClipRoot(root);
            ASSERT_TRUE(engine->Initialize());
        }

        void TearDown() override
        {
            engine->Shutdown();
            std::filesystem::remove_all(root);
        }

        /// An engine that plays into @p device instead of being driven offline.
        skr::Arc<fg::MiniaudioEngine> WithDevice(const std::shared_ptr<FakeDevice> &device,
                                                 float retrySec = 60.0f)
        {
            auto options = skr::MakeArc<skr::LoggerOptions>();
            options->AddSink(skr::MakeArc<skr::NullSink>());
            auto made = skr::MakeArc<fg::MiniaudioEngine>(
                skr::MakeArc<skr::Logger<fg::MiniaudioEngine>>(options),
                fg::AudioEngineOptions {
                    .output = [device] { return std::make_shared<FakeOutput>(device); },
                    .deviceGraceSec = 0.05f,
                    .deviceRetrySec = retrySec});
            made->SetClipRoot(root);
            return made;
        }

        /// Calls Update as a game loop would until @p done, for at most two seconds.
        template <typename Done>
        static bool Frames(fg::MiniaudioEngine &target, Done done)
        {
            for(int frame = 0; frame < 2000; ++frame)
            {
                if(done())
                {
                    return true;
                }
                target.Update(0.01f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return false;
        }

        /// Whole blocks, so engine time and the captured samples stay in step.
        Output Render(std::size_t frames)
        {
            Output             out;
            std::vector<float> block(2 * kBlock);
            for(std::size_t done = 0; done < frames; done += kBlock)
            {
                engine->Update(static_cast<float>(kBlock) / kRate);
                engine->RenderOffline(block.data(), kBlock);
                for(std::size_t i = 0; i < kBlock; ++i)
                {
                    out.left.push_back(block[2 * i]);
                    out.right.push_back(block[2 * i + 1]);
                }
            }
            return out;
        }

        static fg::AudioBankEventDef Event(const std::string &name, const std::string &clip)
        {
            fg::AudioBankEventDef event;
            event.path      = "event:/" + name;
            event.root.clip = clip;
            return event;
        }

        fg::AudioEventInstance Create(const fg::AudioBankEventDef &event)
        {
            engine->OverrideEvent(event);
            return engine->CreateEventInstance(event.path);
        }

        fg::AudioEventInstance Play(const fg::AudioBankEventDef &event)
        {
            const auto instance = Create(event);
            EXPECT_TRUE(engine->StartEvent(instance));
            return instance;
        }

        static fg::AudioMixerDefinition Mixer(std::initializer_list<fg::AudioBusDef> buses)
        {
            fg::AudioMixerDefinition mixer;
            mixer.buses.push_back({.path = "bus:/Master", .parent = {}});
            mixer.buses.insert(mixer.buses.end(), buses);
            return mixer;
        }

        std::filesystem::path        root;
        skr::Arc<fg::MiniaudioEngine> engine;
    };
} // namespace

TEST_F(AudioEngine, ClipPlaysUnchangedFromItsFirstSampleToItsLast)
{
    const auto instance = engine->CreateEventInstance("short.wav");
    ASSERT_TRUE(instance.IsValid());
    EXPECT_FALSE(engine->IsEventAtEnd(instance));
    ASSERT_TRUE(engine->StartEvent(instance));
    EXPECT_TRUE(engine->IsEventPlaying(instance));

    const auto out = Render(2048);
    for(std::size_t i = 2; i < 999; ++i)
    {
        ASSERT_NEAR(out.left[i], 0.5f, 1.0e-4f) << i;
        ASSERT_NEAR(out.right[i], 0.5f, 1.0e-4f) << i;
    }
    for(std::size_t i = 1002; i < out.left.size(); ++i)
    {
        ASSERT_EQ(out.left[i], 0.0f) << i;
    }
    EXPECT_FALSE(engine->IsEventPlaying(instance));
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
    EXPECT_EQ(engine->GetStats().realVoices, 0u);
}

TEST_F(AudioEngine, SyncedStartLandsOnTheBeatSample)
{
    engine->StartMusicClock(120.0f, 4); // A beat every 24000 frames.
    Render(1024);
    const auto instance = Create(Event("synced", "dc.wav"));
    ASSERT_TRUE(engine->StartEventSynced(instance, fg::AudioSync::Beat));
    EXPECT_TRUE(engine->IsEventPlaying(instance));

    const auto out   = Render(24576);
    const auto first = std::ranges::find_if(out.left, [](float s) { return s != 0.0f; });
    ASSERT_NE(first, out.left.end());
    // The resampler miniaudio puts on every sound may spend one sample on history.
    EXPECT_NEAR(static_cast<double>(1024 + (first - out.left.begin())), 24000.0, 1.0);
}

TEST_F(AudioEngine, BeatsAreReportedOnceAndBounded)
{
    engine->StartMusicClock(600.0f, 4); // A beat every 4800 frames.
    Render(kRate);
    auto beats = engine->DrainBeats();
    ASSERT_EQ(beats.size(), 11u);
    EXPECT_EQ(beats[5].bar, 1);
    EXPECT_EQ(beats[5].beat, 1);
    EXPECT_TRUE(engine->DrainBeats().empty());

    Render(kRate * 10);
    EXPECT_LE(engine->DrainBeats().size(), 64u);
    engine->StopMusicClock();
    Render(kRate);
    EXPECT_TRUE(engine->DrainBeats().empty());
}

TEST_F(AudioEngine, FadeOutIsHeardAndDoesNotClick)
{
    auto event       = Event("fade", "dc.wav");
    event.fadeOutSec = 0.1f;
    const auto instance = Play(event);
    Render(1024);

    engine->StopEvent(instance);
    EXPECT_TRUE(engine->IsEventPlaying(instance));
    const auto out = Render(8192);
    EXPECT_NEAR(out.left[2400], 0.25f, 0.01f);
    EXPECT_GT(out.left[4500], 0.0f);
    EXPECT_EQ(out.left[5000], 0.0f);
    EXPECT_LT(out.LargestStep(), 0.001f);
    EXPECT_FALSE(engine->IsEventPlaying(instance));
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
}

TEST_F(AudioEngine, ReleasingDuringAFadeLetsItFinish)
{
    auto event       = Event("release", "dc.wav");
    event.fadeOutSec = 0.1f;
    const auto instance = Play(event);
    Render(1024);
    engine->StopEvent(instance);
    engine->ReleaseEventInstance(instance);
    EXPECT_EQ(engine->GetStats().instances, 0u);

    const auto out = Render(8192);
    EXPECT_NEAR(out.left[2400], 0.25f, 0.01f);
    EXPECT_LT(out.LargestStep(), 0.001f);
    EXPECT_EQ(engine->GetStats().realVoices, 0u);
}

TEST_F(AudioEngine, PauseKeepsThePositionAndStartResumes)
{
    const auto instance = Play(Event("ramp", "ramp.wav"));
    Render(9984);
    engine->PauseEvent(instance, true);
    EXPECT_FALSE(engine->IsEventPlaying(instance));
    EXPECT_FALSE(engine->IsEventAtEnd(instance));
    const auto held = Render(9984);
    EXPECT_EQ(held.left.back(), 0.0f);

    // What AudioSystem does with a paused source that should play again.
    ASSERT_TRUE(engine->StartEvent(instance));
    const auto out = Render(2048);
    // 9984 frames played, then the 240 of the pause fade.
    EXPECT_NEAR(out.left[1000] * kRampFrames, 9984 + 240 + 1000, 3.0f);
    EXPECT_LT(out.LargestStep(), 0.002f);
}

TEST_F(AudioEngine, TrimPlaysOnlyItsRangeAndLoopsIt)
{
    std::vector<float> steps(3000, 0.1f);
    std::fill_n(steps.begin() + 1000, 1000, 0.5f);
    std::fill_n(steps.begin() + 2000, 1000, 0.9f);
    WriteWav(root / "steps.wav", 1, steps);

    auto event          = Event("trim", "steps.wav");
    event.root.startSec = 1000.0f / kRate;
    event.root.endSec   = 2000.0f / kRate;
    const auto once     = Play(event);
    auto       out      = Render(2048);
    EXPECT_NEAR(out.left[500], 0.5f, 1.0e-4f);
    EXPECT_EQ(out.left[1500], 0.0f);
    EXPECT_TRUE(engine->IsEventAtEnd(once));

    event.loop = true;
    Play(event);
    out = Render(8192);
    for(std::size_t i = 2; i < out.left.size(); ++i)
    {
        ASSERT_NEAR(out.left[i], 0.5f, 1.0e-4f) << i;
    }
}

TEST_F(AudioEngine, DelaysAndPulsesAreSampleAccurate)
{
    std::vector<float> click(100, 0.0f);
    std::fill_n(click.begin(), 10, 0.5f);
    WriteWav(root / "click.wav", 1, click);

    auto event                  = Event("pulse", "click.wav");
    event.root.delaySec         = {0.01f, 0.01f}; // 480 frames.
    event.retrigger.mode        = fg::AudioRetriggerMode::Pulse;
    event.retrigger.intervalSec = {1000.0f / kRate, 1000.0f / kRate};
    event.retrigger.count       = 4;
    const auto instance         = Play(event);

    const auto               out = Render(8192);
    std::vector<std::size_t> onsets;
    for(std::size_t i = 1; i < out.left.size(); ++i)
    {
        if(out.left[i] > 0.25f && out.left[i - 1] <= 0.25f)
        {
            onsets.push_back(i);
        }
    }
    ASSERT_EQ(onsets.size(), 4u);
    for(std::size_t i = 0; i < onsets.size(); ++i)
    {
        EXPECT_NEAR(static_cast<double>(onsets[i]), 480.0 + 1000.0 * i, 1.0);
    }
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
}

TEST_F(AudioEngine, ADelayedEventIsPlayingBeforeItIsHeard)
{
    auto event          = Event("later", "short.wav");
    event.root.delaySec = {0.5f, 0.5f};
    const auto instance = Play(event);
    Render(4096);
    EXPECT_TRUE(engine->IsEventPlaying(instance));
    EXPECT_FALSE(engine->IsEventAtEnd(instance));
    Render(kRate);
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
}

TEST_F(AudioEngine, BusGainsMultiplyDownTheHierarchyAndMuteAndSolo)
{
    ASSERT_TRUE(engine->SetMixer(Mixer({
        {.path = "bus:/SFX", .volumeDb = -6.0f},
        {.path = "bus:/SFX/Guns", .parent = "bus:/SFX", .volumeDb = -6.0f},
        {.path = "bus:/Music"},
    })));
    auto gun = Event("gun", "dc.wav");
    gun.bus  = "bus:/SFX/Guns";
    gun.loop = true;
    Play(gun);
    const float both = 0.5f * fg::DbToGain(-12.0f);
    EXPECT_NEAR(Render(1024).left.back(), both, 1.0e-4f);

    engine->SetBusMute("bus:/SFX", true);
    EXPECT_EQ(Render(1024).left.back(), 0.0f);
    engine->SetBusMute("bus:/SFX", false);

    engine->SetBusSolo("bus:/Music", true);
    EXPECT_EQ(Render(1024).left.back(), 0.0f);
    engine->SetBusSolo("bus:/Music", false);
    engine->SetBusSolo("bus:/SFX/Guns", true);
    EXPECT_NEAR(Render(1024).left.back(), both, 1.0e-4f);

    const auto meters = engine->GetBusMeters();
    ASSERT_EQ(meters.size(), 4u);
    EXPECT_NEAR(meters[0].peakLeft, both, 1.0e-3f);
    EXPECT_NEAR(meters[0].rms, both, 1.0e-3f);
}

TEST_F(AudioEngine, PausingABusHoldsItsVoices)
{
    auto event      = Event("held", "ramp.wav");
    const auto instance = Play(event);
    Render(4096);
    engine->SetBusPaused("bus:/SFX", true);
    EXPECT_FALSE(engine->IsEventPlaying(instance));
    EXPECT_EQ(Render(4096).left.back(), 0.0f);
    engine->SetBusPaused("bus:/SFX", false);
    EXPECT_TRUE(engine->IsEventPlaying(instance));
    const auto out = Render(1024);
    EXPECT_NEAR(out.left[1000] * kRampFrames, 4096 + 240 + 1000, 3.0f);
}

TEST_F(AudioEngine, SendsAddToTheReturnAndItsSoloHearsOnlyThem)
{
    ASSERT_TRUE(engine->SetMixer(Mixer({
        {.path = "bus:/SFX"},
        {.path = "bus:/Return"},
    })));
    auto event  = Event("wet", "dc.wav");
    event.loop  = true;
    event.sends = {{.bus = "bus:/Return", .gainDb = -6.0f}};
    const auto instance = Play(event);
    const float send    = 0.5f * fg::DbToGain(-6.0f);
    EXPECT_NEAR(Render(1024).left.back(), 0.5f + send, 1.0e-3f);

    engine->SetBusSolo("bus:/Return", true);
    EXPECT_NEAR(Render(1024).left.back(), send, 1.0e-3f);
    engine->SetBusSolo("bus:/Return", false);

    // A reverb zone replaces the event's send to that bus, it does not add a second one.
    engine->SetEventSend(instance, "bus:/Return", -12.0f);
    EXPECT_NEAR(Render(1024).left.back(), 0.5f + 0.5f * fg::DbToGain(-12.0f), 1.0e-3f);
}

TEST_F(AudioEngine, BusSendsArePostFader)
{
    ASSERT_TRUE(engine->SetMixer(Mixer({
        {.path = "bus:/SFX", .volumeDb = -6.0f, .sends = {{.bus = "bus:/Return"}}},
        {.path = "bus:/Return"},
    })));
    auto event = Event("post", "dc.wav");
    event.loop = true;
    Play(event);
    EXPECT_NEAR(Render(1024).left.back(), 2.0f * 0.5f * fg::DbToGain(-6.0f), 1.0e-3f);
    engine->SetBusSolo("bus:/Return", true);
    EXPECT_NEAR(Render(1024).left.back(), 0.5f * fg::DbToGain(-6.0f), 1.0e-3f);
}

TEST_F(AudioEngine, ALoudTriggerBusDucksAndReleases)
{
    ASSERT_TRUE(engine->SetMixer(Mixer({
        {.path  = "bus:/Music",
         .ducks = {{.trigger = "bus:/Voice", .amountDb = -12.0f, .attackMs = 5.0f,
                    .releaseMs = 20.0f}}},
        {.path = "bus:/Voice"},
    })));
    auto music = Event("music", "left.wav");
    music.bus  = "bus:/Music";
    music.loop = true;
    Play(music);
    EXPECT_NEAR(Render(4096).left.back(), 0.5f, 1.0e-3f);

    auto line = Event("line", "right.wav");
    line.bus  = "bus:/Voice";
    const auto spoken = Play(line);
    EXPECT_NEAR(Render(8192).left.back(), 0.5f * fg::DbToGain(-12.0f), 3.0e-3f);
    EXPECT_NEAR(engine->GetBusMeters()[1].duckDb, -12.0f, 0.1f);

    engine->StopEvent(spoken, false);
    EXPECT_NEAR(Render(16384).left.back(), 0.5f, 3.0e-3f);
}

TEST_F(AudioEngine, SnapshotsBlendInDecibelsOnTopOfLiveVolumes)
{
    auto mixer = Mixer({{.path = "bus:/SFX"}});
    mixer.snapshots.push_back(
        {.name = "Paused", .fadeSec = 1.0f, .busVolumeDb = {{"bus:/SFX", -20.0f}}});
    ASSERT_TRUE(engine->SetMixer(mixer));
    auto event = Event("snap", "dc.wav");
    event.loop = true;
    Play(event);
    Render(1024);

    EXPECT_FALSE(engine->ApplySnapshot("Nope"));
    ASSERT_TRUE(engine->ApplySnapshot("Paused"));
    EXPECT_EQ(engine->GetActiveSnapshot(), "Paused");
    EXPECT_NEAR(Render(24064).left.back(), 0.5f * fg::DbToGain(-10.0f), 4.0e-3f);
    EXPECT_NEAR(Render(25600).left.back(), 0.05f, 1.0e-3f);

    engine->SetBusVolumeDb("bus:/SFX", -6.0f);
    EXPECT_NEAR(Render(1024).left.back(), 0.5f * fg::DbToGain(-26.0f), 1.0e-3f);
    ASSERT_TRUE(engine->ApplySnapshot("", 0.0f));
    EXPECT_NEAR(Render(1024).left.back(), 0.5f * fg::DbToGain(-6.0f), 1.0e-3f);
}

TEST_F(AudioEngine, ConcurrencyRulesStealRejectAndCoolDown)
{
    auto oldest                     = Event("oldest", "left.wav");
    oldest.concurrency.maxInstances = 1;
    const auto first                = Play(oldest);
    Render(1024);
    const auto second = Play(oldest);
    Render(2048);
    EXPECT_FALSE(engine->IsEventPlaying(first));
    EXPECT_TRUE(engine->IsEventPlaying(second));
    EXPECT_EQ(engine->GetStats().stolen, 1u);

    auto reject                     = Event("reject", "left.wav");
    reject.concurrency.maxInstances = 1;
    reject.concurrency.rule         = fg::AudioStealRule::RejectNew;
    Play(reject);
    EXPECT_FALSE(engine->StartEvent(Create(reject)));

    auto cooling                    = Event("cooling", "left.wav");
    cooling.concurrency.cooldownSec = 0.1f;
    Play(cooling);
    Render(1024);
    const auto again = Create(cooling);
    EXPECT_FALSE(engine->StartEvent(again));
    Render(8192);
    EXPECT_TRUE(engine->StartEvent(again));
    EXPECT_EQ(engine->GetStats().rejected, 2u);
}

TEST_F(AudioEngine, VoiceLimitKeepsPriorityAndAVirtualVoiceReturnsInPlace)
{
    auto mixer      = Mixer({{.path = "bus:/SFX"}});
    mixer.maxVoices = 1;
    ASSERT_TRUE(engine->SetMixer(mixer));

    const auto background = Play(Event("background", "ramp.wav"));
    Render(4096);
    auto important                 = Event("important", "right.wav");
    important.concurrency.priority = 90;
    const auto foreground          = Play(important);
    auto       out                 = Render(9984);
    EXPECT_EQ(out.left.back(), 0.0f);
    EXPECT_TRUE(engine->IsEventPlaying(background));
    auto stats = engine->GetStats();
    EXPECT_EQ(stats.realVoices, 1u);
    EXPECT_EQ(stats.virtualVoices, 1u);
    EXPECT_EQ(stats.stolen, 1u);

    engine->StopEvent(foreground, false);
    out = Render(4096);
    EXPECT_EQ(engine->GetStats().virtualVoices, 0u);
    // It comes back where it would have been had it never stopped.
    EXPECT_NEAR(out.left[3000] * kRampFrames, 4096 + 9984 + 3000, 3.0f);
    EXPECT_LT(out.LargestStep(), 0.002f);
}

TEST_F(AudioEngine, AOneShotEndsWhileVirtual)
{
    auto mixer      = Mixer({{.path = "bus:/SFX"}});
    mixer.maxVoices = 1;
    ASSERT_TRUE(engine->SetMixer(mixer));
    auto important                 = Event("important", "left.wav");
    important.concurrency.priority = 90;
    Play(important);
    const auto shot = Play(Event("shot", "short.wav"));
    EXPECT_TRUE(engine->IsEventPlaying(shot));
    Render(2048);
    EXPECT_TRUE(engine->IsEventAtEnd(shot));
    EXPECT_EQ(engine->GetStats().virtualVoices, 0u);
}

TEST_F(AudioEngine, BlendAndModulationFollowParameters)
{
    fg::AudioBankEventDef event;
    event.path           = "event:/blend";
    event.loop           = true;
    event.root.kind      = fg::AudioNodeKind::Blend;
    event.root.parameter = "mix";
    fg::AudioNodeDef low;
    low.clip         = "left.wav";
    low.blendFadeOut = 0.0f;
    low.blendMax     = 1.0f;
    fg::AudioNodeDef high;
    high.clip          = "right.wav";
    high.blendFadeIn   = 1.0f;
    event.root.children = {low, high};
    event.modulations   = {{.parameter = "duck",
                            .target    = fg::AudioModTarget::VolumeDb,
                            .curve     = {{0.0f, 0.0f}, {1.0f, -20.0f}}}};
    const auto instance = Play(event);

    auto out = Render(1024);
    EXPECT_NEAR(out.left.back(), 0.5f, 1.0e-3f);
    EXPECT_NEAR(out.right.back(), 0.0f, 1.0e-3f);

    EXPECT_TRUE(engine->SetEventParameter(instance, "mix", 1.0f));
    out = Render(1024);
    EXPECT_NEAR(out.left.back(), 0.0f, 1.0e-3f);
    EXPECT_NEAR(out.right.back(), 0.25f, 1.0e-3f);

    // The global value applies until the instance has its own.
    engine->SetGlobalParameter("duck", 1.0f);
    EXPECT_NEAR(Render(1024).right.back(), 0.025f, 1.0e-3f);
    engine->SetEventParameter(instance, "duck", 0.0f);
    EXPECT_NEAR(Render(1024).right.back(), 0.25f, 1.0e-3f);
}

TEST_F(AudioEngine, RebuildingTheMixerKeepsPlayingWithoutAGap)
{
    auto event = Event("steady", "dc.wav");
    event.loop = true;
    event.bus  = "bus:/SFX/Guns";
    ASSERT_TRUE(engine->SetMixer(Mixer({
        {.path = "bus:/SFX"},
        {.path = "bus:/SFX/Guns", .parent = "bus:/SFX"},
    })));
    Play(event);
    Render(1024);

    const fg::AudioMixerDefinition layouts[] = {
        // The voice's bus goes: it moves to the master.
        Mixer({{.path = "bus:/SFX"}}),
        // And comes back somewhere else, with an effect and a new parent.
        Mixer({{.path = "bus:/Group"},
               {.path    = "bus:/SFX/Guns",
                .parent  = "bus:/Group",
                .effects = {{.kind = fg::AudioEffectKind::Delay, .id = "echo", .wet = 0.0f}}}}),
        fg::DefaultAudioMixer(),
    };
    for(int round = 0; round < 3; ++round)
    {
        for(const auto &layout : layouts)
        {
            ASSERT_TRUE(engine->SetMixer(layout));
            const auto out = Render(512);
            for(std::size_t i = 0; i < out.left.size(); ++i)
            {
                ASSERT_NEAR(out.left[i], 0.5f, 0.01f) << round << ' ' << i;
            }
        }
    }

    std::string error;
    auto        cyclic = Mixer({{.path = "bus:/A", .parent = "bus:/A"}});
    EXPECT_FALSE(engine->SetMixer(cyclic, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(engine->GetMixer(), fg::DefaultAudioMixer());
}

TEST_F(AudioEngine, RebuildingTheMixerKeepsLiveVolumeMuteAndPause)
{
    auto layout = Mixer({{.path = "bus:/SFX"}, {.path = "bus:/Music"}});
    ASSERT_TRUE(engine->SetMixer(layout));
    auto event = Event("steady", "dc.wav");
    event.loop = true;
    const auto instance = Play(event);
    Render(1024);

    engine->SetBusVolumeDb("bus:/SFX", -6.0f);
    layout.buses.push_back({.path = "bus:/Added"});
    ASSERT_TRUE(engine->SetMixer(layout));
    EXPECT_NEAR(Render(1024).left.back(), 0.5f * fg::DbToGain(-6.0f), 1.0e-4f);

    engine->SetBusMute("bus:/SFX", true);
    ASSERT_TRUE(engine->SetMixer(layout));
    EXPECT_EQ(Render(1024).left.back(), 0.0f);
    engine->SetBusMute("bus:/SFX", false);

    engine->SetBusPaused("bus:/SFX", true);
    ASSERT_TRUE(engine->SetMixer(layout));
    EXPECT_FALSE(engine->IsEventPlaying(instance));
    engine->SetBusPaused("bus:/SFX", false);

    // A fader left at its authored value follows the new definition.
    engine->SetBusVolumeDb("bus:/SFX", 0.0f);
    layout.buses[1].volumeDb = -12.0f;
    ASSERT_TRUE(engine->SetMixer(layout));
    EXPECT_NEAR(Render(1024).left.back(), 0.5f * fg::DbToGain(-12.0f), 1.0e-4f);
}

TEST_F(AudioEngine, AttenuationFollowsTheAuthoredCurveAndOcclusionMuffles)
{
    auto event                       = Event("far", "dc.wav");
    event.loop                       = true;
    event.attenuation.overrideSource = true;
    event.attenuation.rolloff        = fg::AudioRolloff::Linear;
    event.attenuation.minDistance    = 1.0f;
    event.attenuation.maxDistance    = 11.0f;
    event.attenuation.occlusion      = 1.0f;
    const auto instance              = Create(event);
    engine->SetEventSpatialization(instance, true);
    // The component's distances lose to an event that overrides them.
    engine->SetEventMinMaxDistance(instance, 100.0f, 200.0f);
    engine->SetEvent3DAttributes(instance, fra::Vec3(0.0f, 0.0f, -1.0f), fra::Vec3(0.0f));
    engine->StartEvent(instance);
    const float near = Render(4096).left.back();
    EXPECT_GT(near, 0.1f);

    engine->SetEvent3DAttributes(instance, fra::Vec3(0.0f, 0.0f, -6.0f), fra::Vec3(0.0f));
    EXPECT_NEAR(Render(4096).left.back(), near * 0.5f, near * 0.02f);

    engine->SetEventOcclusion(instance, 1.0f);
    EXPECT_NEAR(Render(kRate / 2).left.back(), near * 0.15f, near * 0.02f);
    engine->SetEventOcclusion(instance, 0.0f);

    engine->SetEvent3DAttributes(instance, fra::Vec3(0.0f, 0.0f, -30.0f), fra::Vec3(0.0f));
    EXPECT_EQ(Render(kRate / 2).left.back(), 0.0f);
    EXPECT_EQ(engine->GetStats().virtualVoices, 1u);
    EXPECT_TRUE(engine->IsEventPlaying(instance));
}

TEST_F(AudioEngine, DefaultDistanceModelIsInverse)
{
    auto event          = Event("inverse", "dc.wav");
    event.loop          = true;
    const auto instance = Create(event);
    engine->SetEventSpatialization(instance, true);
    engine->SetEventMinMaxDistance(instance, 1.0f, 100.0f);
    engine->SetEvent3DAttributes(instance, fra::Vec3(0.0f, 0.0f, -1.0f), fra::Vec3(0.0f));
    engine->StartEvent(instance);
    const float near = Render(4096).left.back();
    engine->SetEvent3DAttributes(instance, fra::Vec3(0.0f, 0.0f, -4.0f), fra::Vec3(0.0f));
    EXPECT_NEAR(Render(4096).left.back(), near / 4.0f, near * 0.02f);
}

TEST_F(AudioEngine, FadedStopWaitsForTheBeatAndStartFadesIn)
{
    engine->StartMusicClock(120.0f, 4);
    const auto instance = Create(Event("music", "dc.wav"));
    engine->SetEventFadeIn(instance, 0.1f);
    engine->StartEvent(instance);
    auto out = Render(8192);
    EXPECT_NEAR(out.left[2400], 0.25f, 0.01f);
    EXPECT_NEAR(out.left[6000], 0.5f, 1.0e-4f);

    engine->StopEventFaded(instance, 0.01f, fg::AudioSync::Beat);
    out = Render(24576 - 8192);
    EXPECT_NEAR(out.left[24000 - 8192 - 10], 0.5f, 1.0e-4f);
    EXPECT_NEAR(out.left[24240 - 8192], 0.25f, 0.01f);
    EXPECT_EQ(out.left.back(), 0.0f);
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
}

TEST_F(AudioEngine, RetriggersAreHeardUntilAScheduledStop)
{
    std::vector<float> click(100, 0.0f);
    std::fill_n(click.begin(), 10, 0.5f);
    WriteWav(root / "click.wav", 1, click);
    engine->StartMusicClock(120.0f, 4); // Stop lands on frame 24000.

    auto event                  = Event("tick", "click.wav");
    event.retrigger.mode        = fg::AudioRetriggerMode::Offset;
    event.retrigger.intervalSec = {0.1f, 0.1f}; // Every 100 + 4800 frames.
    const auto instance         = Play(event);
    Render(kBlock);
    engine->StopEventFaded(instance, 0.0f, fg::AudioSync::Beat);

    const auto out    = Render(kRate);
    int        onsets = 0;
    for(std::size_t i = 1; i < out.left.size(); ++i)
    {
        onsets += out.left[i] > 0.25f && out.left[i - 1] <= 0.25f ? 1 : 0;
    }
    EXPECT_EQ(onsets, 4); // 4900, 9800, 14700 and 19600; the first one was in the block before.
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
}

TEST_F(AudioEngine, RunsAgainAfterShutdown)
{
    auto event = Event("again", "dc.wav");
    Play(event);
    Render(1024);
    engine->Shutdown();
    EXPECT_FALSE(engine->IsInitialized());
    ASSERT_TRUE(engine->Initialize());
    Play(event);
    EXPECT_NEAR(Render(1024).left.back(), 0.5f, 1.0e-4f);
}

TEST_F(AudioEngine, SeekingAndReportingTheTime)
{
    const auto instance = Play(Event("seek", "ramp.wav"));
    Render(4096);
    EXPECT_NEAR(engine->GetEventTime(instance), 4096.0f / kRate, 0.001f);
    engine->SeekEvent(instance, 1.0f);
    const auto out = Render(2048);
    EXPECT_NEAR(out.left[1000] * kRampFrames, kRate + 1000, 3.0f);

    const auto voices = engine->GetVoices();
    ASSERT_EQ(voices.size(), 1u);
    EXPECT_EQ(voices[0].eventPath, "event:/seek");
    EXPECT_EQ(voices[0].clip, "ramp.wav");
    EXPECT_EQ(voices[0].bus, "bus:/SFX");
    EXPECT_FALSE(voices[0].isVirtual);
}

TEST_F(AudioEngine, AStreamedEventPlaysItsTrimmedRange)
{
    auto event          = Event("stream", "ramp.wav");
    event.stream        = true;
    event.root.startSec = 0.25f;
    event.root.endSec   = 0.5f;
    const auto instance = Play(event);
    const auto out      = Render(16384);
    EXPECT_NEAR(out.left[1000] * kRampFrames, 12000 + 1000, 3.0f);
    EXPECT_EQ(out.left[13000], 0.0f);
    EXPECT_TRUE(engine->IsEventAtEnd(instance));
}

TEST_F(AudioEngine, WaveformPeaksSpanTheWholeClip)
{
    // 1999 frames in 1000 peaks: rounding the bucket down would stop halfway.
    std::vector<float> samples(1999, 0.1f);
    samples.back() = 0.9f;
    WriteWav(root / "tail.wav", 1, samples);

    const auto waveform = engine->DecodeWaveform(root / "tail.wav", 1000);
    ASSERT_TRUE(waveform);
    ASSERT_EQ(waveform->peaks.size(), 1000u);
    EXPECT_FLOAT_EQ(waveform->peaks.front(), 0.1f);
    EXPECT_FLOAT_EQ(waveform->peaks.back(), 0.9f);
    EXPECT_FLOAT_EQ(waveform->durationSec, 1999.0f / kRate);

    // A clip shorter than the request has one peak per frame.
    EXPECT_EQ(engine->DecodeWaveform(root / "tail.wav", 5000)->peaks.size(), 1999u);
}

TEST_F(AudioEngine, BankEventsPlayAndUnloading)
{
    std::ofstream(root / "game.audiobank.json")
        << R"({"events":[{"path":"event:/Hit","clip":"short.wav","volume":0.5},)"
        << R"({"path":"event:/Gone","clip":"missing.wav"}]})";
    std::vector<std::string> paths;
    ASSERT_TRUE(engine->LoadBank(root / "game.audiobank.json", paths));
    ASSERT_EQ(paths, std::vector<std::string> {"event:/Hit"});

    const auto instance = engine->CreateEventInstance("event:/Hit");
    engine->StartEvent(instance);
    EXPECT_NEAR(Render(512).left[100], 0.25f, 1.0e-4f);
    const auto info = engine->GetEventInfo("event:/Hit");
    ASSERT_TRUE(info);
    EXPECT_NEAR(info->maxDurationSec, 1000.0f / kRate, 1.0e-6f);

    EXPECT_TRUE(engine->UnloadBank(root / "game.audiobank.json"));
    EXPECT_FALSE(engine->CreateEventInstance("event:/Hit").IsValid());
}

TEST_F(AudioEngine, ManyStartsStopsAndRebuildsLeaveNothingBehind)
{
    auto mixer      = fg::DefaultAudioMixer();
    mixer.maxVoices = 8;
    for(int round = 0; round < 40; ++round)
    {
        std::vector<fg::AudioEventInstance> started;
        for(int i = 0; i < 6; ++i)
        {
            auto event                 = Event("burst" + std::to_string(i), "dc.wav");
            event.concurrency.priority = 10 * i;
            event.sends                = {{.bus = "bus:/Reverb", .gainDb = -12.0f}};
            started.push_back(Play(event));
        }
        engine->PauseEvent(started[0], true);
        if(round % 7 == 0)
        {
            ASSERT_TRUE(engine->SetMixer(mixer));
        }
        Render(kBlock);
        for(std::size_t i = 0; i < started.size(); ++i)
        {
            engine->StopEvent(started[i], i % 2 == 0);
            engine->ReleaseEventInstance(started[i]);
        }
    }
    Render(8192);
    const auto stats = engine->GetStats();
    EXPECT_EQ(stats.instances, 0u);
    EXPECT_EQ(stats.realVoices, 0u);
    EXPECT_EQ(stats.virtualVoices, 0u);
    EXPECT_GT(stats.dspLoad, 0.0f);
}

TEST_F(AudioEngine, TimePassesWhenTheDeviceNeverOpens)
{
    const auto device  = std::make_shared<FakeDevice>();
    device->neverOpens = true;
    auto silent        = WithDevice(device);
    ASSERT_TRUE(silent->Initialize()); // Returns although Open does not.
    const auto instance = silent->CreateEventInstance("short.wav");
    ASSERT_TRUE(silent->StartEvent(instance));
    EXPECT_TRUE(Frames(*silent, [&] { return silent->IsEventAtEnd(instance); }));

    silent->Shutdown(); // And so does this.
    device->release = true;
}

TEST_F(AudioEngine, TimePassesWhenThereIsNoDevice)
{
    const auto device = std::make_shared<FakeDevice>();
    device->fails     = true;
    auto silent       = WithDevice(device);
    silent->StartMusicClock(600.0f, 4);
    std::size_t beats = 0;
    EXPECT_TRUE(Frames(*silent, [&] { return (beats += silent->DrainBeats().size()) > 3; }));
}

TEST_F(AudioEngine, ADeviceThatStopsIsReplacedBySilenceAndTakenBack)
{
    const auto device = std::make_shared<FakeDevice>();
    auto       target = WithDevice(device);
    target->SetClipRoot(root);
    ASSERT_TRUE(target->Initialize());
    const auto instance = target->CreateEventInstance("ramp.wav");
    ASSERT_TRUE(target->StartEvent(instance));

    // Working: only the device moves time, however long Update is told passed.
    float peak = 0.0f;
    ASSERT_TRUE(Frames(*target, [&] { return device->Pump(); }));
    for(int i = 0; i < 20; ++i)
    {
        device->Pump(&peak);
        target->Update(0.1f);
    }
    const float played = target->GetEventTime(instance);
    EXPECT_NEAR(played, 21.0f * kBlock / kRate, 2.0f * kBlock / kRate);
    EXPECT_GT(peak, 0.0f);

    // It stops asking: the same instance carries on in silence.
    EXPECT_TRUE(Frames(*target, [&] { return target->GetEventTime(instance) > played + 0.2f; }));
    EXPECT_TRUE(target->IsEventPlaying(instance));

    // And comes back: audible again from where the silence got to.
    const float resumed = target->GetEventTime(instance);
    for(int i = 0; i < 20; ++i)
    {
        ASSERT_TRUE(device->Pump(&peak));
        target->Update(0.1f);
    }
    EXPECT_NEAR(target->GetEventTime(instance), resumed + 20.0f * kBlock / kRate,
                4.0f * kBlock / kRate);
    EXPECT_NEAR(peak * kRampFrames, target->GetEventTime(instance) * kRate, 2.0f * kBlock);
    target->Shutdown();
}

TEST_F(AudioEngine, ADeviceThatAppearsLaterIsPickedUp)
{
    const auto device = std::make_shared<FakeDevice>();
    device->fails     = true;
    auto target       = WithDevice(device, 0.05f);
    ASSERT_TRUE(target->Initialize());
    ASSERT_TRUE(Frames(*target, [&] { return device->opens > 4; }));
    device->fails = false;
    EXPECT_TRUE(Frames(*target, [&] { return device->Pump(); }));
    target->Shutdown();
}

TEST_F(AudioEngine, DevicesThatNeverAnswerAreNotPiledUp)
{
    const auto device  = std::make_shared<FakeDevice>();
    device->neverOpens = true;
    auto target        = WithDevice(device, 0.02f);
    ASSERT_TRUE(target->Initialize());
    // The first attempt and three abandoned ones, then no more threads.
    EXPECT_TRUE(Frames(*target, [&] { return device->opens == 4; }));
    Frames(*target, [n = 0]() mutable { return ++n > 500; });
    EXPECT_EQ(device->opens, 4);
    target->Shutdown();
    device->release = true;
}

// A project as the published game opens it, heard through the real engine mixing offline.

#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Audio/AudioController.hpp>
#include <Frigga/Audio/MiniaudioEngine.hpp>
#include <Frigga/ECS/Components/AudioSourceComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/Systems/AudioSystem.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>
#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <fstream>

namespace
{
    constexpr std::uint32_t kRate = 48000;

    template <typename T>
    skr::Arc<skr::Logger<T>> QuietLogger()
    {
        auto options = skr::MakeArc<skr::LoggerOptions>();
        options->AddSink(skr::MakeArc<skr::NullSink>());
        return skr::MakeArc<skr::Logger<T>>(options);
    }

    /// Two seconds of mono 32 bit float at a constant level.
    void WriteTone(const std::filesystem::path &path)
    {
        const std::vector<float> samples(kRate * 2, 0.5f);
        std::ofstream out(path, std::ios::binary);
        const auto put = [&](auto value) {
            out.write(reinterpret_cast<const char *>(&value), sizeof(value));
        };
        const auto bytes = static_cast<std::uint32_t>(samples.size() * sizeof(float));
        out << "RIFF";
        put(std::uint32_t {36} + bytes);
        out << "WAVEfmt ";
        put(std::uint32_t {16});
        put(std::uint16_t {3});
        put(std::uint16_t {1});
        put(kRate);
        put(std::uint32_t {kRate * 4});
        put(std::uint16_t {4});
        put(std::uint16_t {32});
        out << "data";
        put(bytes);
        out.write(reinterpret_cast<const char *>(samples.data()), bytes);
    }
} // namespace

TEST(AudioRuntimeSpec, AProjectsBanksAndMixerAreHeardInPlay)
{
    const auto root = frigga_test::UniqueTempPath("frigga-audio-runtime");
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "Audio/Banks");
    WriteTone(root / "tone.wav");
    std::ofstream(root / "Audio/Banks/sfx.audiobank.json")
        << R"({"events":[{"path":"event:/Tone","clip":"tone.wav"},{"path":"event:/Music","clip":"tone.wav","bus":"bus:/Music","bpm":120,"beatsPerBar":4}]})";
    auto mixer                  = fg::DefaultAudioMixer();
    mixer.buses.front().volumeDb = -6.0f;
    ASSERT_TRUE(fg::SaveAudioMixerFile(root / fg::kAudioMixerRelativePath, mixer));

    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::AudioSourceComponent>()
                           .WithComponent<fg::AudioListenerComponent>()
                           .WithComponent<fg::AudioZoneComponent>()
                           .WithComponent<fg::RigidBodyComponent>();
                   })
                   .Build<EmptyApp>();
    auto registry = app->GetRootServiceProvider()->GetService<fr::Registry>();
    auto engine   = skr::MakeArc<fg::MiniaudioEngine>(
        QuietLogger<fg::MiniaudioEngine>(),
        fg::AudioEngineOptions {.offline = true, .sampleRate = kRate});

    // What the runtime and the Editor do when they open a project.
    auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    assets->SetResourcesRoot(root);
    assets->SetAudioEngine(engine);
    assets->LoadAllBanks();
    EXPECT_EQ(engine->GetMixer().buses.front().volumeDb, -6.0f);

    auto primitives = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
    auto users      = skr::MakeArc<fg::UserComponentRegistry>();
    auto scene      = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer> {}, skr::Arc<fra::Window> {},
                                              QuietLogger<fg::Scene>(), registry, primitives,
                                              assets, users);
    auto physics    = skr::MakeArc<fg::JoltPhysicsWorld>();
    auto controller = skr::MakeArc<fg::AudioController>(registry, engine);
    auto simulation = skr::MakeArc<fg::SceneSimulationState>(
        registry, physics, scene, primitives, users, QuietLogger<fg::SceneSimulationState>(),
        controller);
    fg::AudioSystem system(registry, engine, simulation, nullptr, controller, physics);
    simulation->Play();

    const auto tick = [&] {
        constexpr std::uint32_t kBlock = 480;
        std::vector<float> block(kBlock * 2);
        float peak = 0.0f;
        for(int i = 0; i < 10; ++i)
        {
            system.PostUpdate(static_cast<float>(kBlock) / kRate);
            engine->RenderOffline(block.data(), kBlock);
            peak = 0.0f; // of the last block: fades are over by then
            for(const float sample: block)
            {
                peak = std::max(peak, std::abs(sample));
            }
        }
        return peak;
    };

    const auto voice = controller->Play("event:/Tone");
    const float flat = tick();
    EXPECT_NEAR(flat, 0.25f, 0.03f); // 0.5 through -6 dB

    voice.SetVolume(0.5f);
    EXPECT_NEAR(tick(), flat * 0.5f, 0.02f);
    voice.Stop(0.0f);
    EXPECT_EQ(tick(), 0.0f);
    EXPECT_FALSE(voice.IsValid());

    EXPECT_EQ(engine->GetEventInfo("event:/Music")->bpm, 120.0f);
    int  beats  = 0;
    auto onBeat = controller->OnBeat([&](const fg::AudioBeat &) { ++beats; });
    controller->PlayMusic("event:/Music", {.fadeSec = 0.0f});
    for(int i = 0; i < 6; ++i) // 0.6 s: more than one beat at 120 bpm
    {
        EXPECT_NEAR(tick(), flat, 0.02f);
    }
    EXPECT_EQ(beats, 2);

    simulation->Stop();
    std::filesystem::remove_all(root);
}

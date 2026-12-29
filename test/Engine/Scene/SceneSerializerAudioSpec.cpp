#include "EmptyApp.hpp"
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <Frigga/ECS/Components/AudioSourceComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>

#include <simdjson.h>

namespace
{
    void ExpectCurrentSceneVersion(const std::string &json)
    {
        simdjson::dom::parser parser;
        std::int64_t version = 0;
        ASSERT_EQ(parser.parse(json)["version"].get(version), simdjson::SUCCESS);
        EXPECT_EQ(version, fg::FormatVersion::Scene);
    }
} // namespace

class SceneSerializerAudioSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::AudioSourceComponent>()
                           .WithComponent<fg::AudioListenerComponent>()
                           .WithComponent<fg::AudioZoneComponent>();
                   })
                   .Build<EmptyApp>();

        mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mLogger   = skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
        mPrimitives = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                         mLogger, mRegistry, mPrimitives, mAssets, mUserComponents);
    }

    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<skr::Logger<fg::Scene>> mLogger;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<fg::Scene> mScene;
};

TEST_F(SceneSerializerAudioSpec, RoundTripsAudioComponents)
{
    (void)mRegistry->CreateEntity(
        fg::NameComponent {.name = "SFX Source"},
        fg::TransformComponent {.position = {1.0f, 2.0f, 3.0f}},
        fg::AudioSourceComponent {
            .eventPath   = "event:/SFX/Explosion",
            .volume      = 0.8f,
            .pitch       = 1.1f,
            .playOnAwake = true,
            .loop        = false,
            .is3D        = true,
            .minDistance = 2.0f,
            .maxDistance = 40.0f,
        });

    (void)mRegistry->CreateEntity(fg::NameComponent {.name = "Listener"}, fg::TransformComponent {},
                                  fg::AudioListenerComponent {.active = true});

    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    bool foundSource   = false;
    bool foundListener = false;

    mRegistry->CreateMutation()->Each(
        [&](fr::Entity entity, fg::NameComponent &name) {
            if(name.name == "SFX Source")
            {
                mRegistry->TryGetComponents<fg::AudioSourceComponent>(
                    entity, [&](fg::AudioSourceComponent &source) {
                        EXPECT_EQ(source.eventPath, "event:/SFX/Explosion");
                        EXPECT_FLOAT_EQ(source.volume, 0.8f);
                        EXPECT_FLOAT_EQ(source.pitch, 1.1f);
                        EXPECT_TRUE(source.playOnAwake);
                        EXPECT_FALSE(source.loop);
                        EXPECT_TRUE(source.is3D);
                        EXPECT_FLOAT_EQ(source.minDistance, 2.0f);
                        EXPECT_FLOAT_EQ(source.maxDistance, 40.0f);
                        foundSource = true;
                    });
            }
            if(name.name == "Listener")
            {
                mRegistry->TryGetComponents<fg::AudioListenerComponent>(
                    entity, [&](fg::AudioListenerComponent &listener) {
                        EXPECT_TRUE(listener.active);
                        foundListener = true;
                    });
            }
        });

    EXPECT_TRUE(foundSource);
    EXPECT_TRUE(foundListener);
}

TEST_F(SceneSerializerAudioSpec, RoundTripsAnAudioZone)
{
    (void)mRegistry->CreateEntity(
        fg::NameComponent {.name = "Cave"}, fg::TransformComponent {},
        fg::AudioZoneComponent {.shape         = fg::AudioZoneShape::Sphere,
                                .halfExtents   = fra::Vec3(1.0f, 2.0f, 3.0f),
                                .radius        = 7.0f,
                                .blendDistance = 1.5f,
                                .priority      = 3,
                                .snapshot      = "Cave",
                                .reverbBus     = "bus:/Reverb",
                                .sendDb        = -9.0f,
                                .ambienceEvent = "event:/Ambience/Drips"});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ExpectCurrentSceneVersion(json);
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    int zones = 0;
    mRegistry->CreateMutation()->Each([&](fg::AudioZoneComponent &zone) {
        ++zones;
        EXPECT_EQ(zone.shape, fg::AudioZoneShape::Sphere);
        EXPECT_EQ(zone.halfExtents.z, 3.0f);
        EXPECT_EQ(zone.radius, 7.0f);
        EXPECT_EQ(zone.blendDistance, 1.5f);
        EXPECT_EQ(zone.priority, 3);
        EXPECT_EQ(zone.snapshot, "Cave");
        EXPECT_EQ(zone.reverbBus, "bus:/Reverb");
        EXPECT_EQ(zone.sendDb, -9.0f);
        EXPECT_EQ(zone.ambienceEvent, "event:/Ambience/Drips");
    });
    EXPECT_EQ(zones, 1);
}

TEST_F(SceneSerializerAudioSpec, AVersion18SceneLoadsAndIsSavedAsTheCurrentOne)
{
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(
        *mScene, R"({"version":18,"entities":[{"name":"Radio","audioSource":)"
                 R"({"eventPath":"event:/SFX/Radio","volume":0.5,"pitch":1,"playOnAwake":true,)"
                 R"("loop":true,"is3D":true,"minDistance":1,"maxDistance":50}}]})"));
    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ExpectCurrentSceneVersion(json);
    EXPECT_NE(json.find("event:/SFX/Radio"), std::string::npos);
}

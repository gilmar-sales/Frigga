#include <Frigga/Animation/AnimationController.hpp>
#include <Frigga/Animation/AnimationLayer.hpp>
#include <Frigga/Animation/AnimationMask.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>

namespace
{
    class AnimationMaskSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            mDir = std::filesystem::temp_directory_path() /
                   ("frigga-anim-masks-" +
                    std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            std::filesystem::create_directories(mDir);
        }

        void TearDown() override
        {
            std::error_code ec;
            std::filesystem::remove_all(mDir, ec);
        }

        void write(const std::string &text) const
        {
            std::ofstream(file()) << text;
        }

        [[nodiscard]] std::filesystem::path file() const
        {
            return mDir / "Red.anim-masks.json";
        }

        std::filesystem::path mDir;
    };

    /// Joint order is deliberately not hierarchical: Head comes before its ancestors.
    fra::Skeleton MakeSkeleton()
    {
        fra::Skeleton skeleton;
        skeleton.names   = {"Head", "Hips", "Spine", "Leg"};
        skeleton.parents = {2, -1, 1, 1};
        skeleton.inverseBind.assign(4, fra::Mat4(1.0f));
        skeleton.restLocal.assign(4, fra::Mat4(1.0f));
        skeleton.nonBoneParent.assign(4, fra::Mat4(1.0f));
        return skeleton;
    }

    /// Clip that holds every joint at x = @p x.
    fra::AnimationClip MakeClip(const std::string &name, float x, float duration = 1.0f)
    {
        fra::AnimationClip clip;
        clip.name     = name;
        clip.duration = duration;
        for(std::uint32_t joint = 0; joint < 4; ++joint)
        {
            fra::AnimationChannel track;
            track.jointIndex   = joint;
            track.translations = {{0.0f, fra::Vec3(x, 0.0f, 0.0f)}};
            clip.channels.push_back(track);
        }
        return clip;
    }

    fg::ModelAsset MakeModel()
    {
        fg::ModelAsset model;
        model.skinned  = true;
        model.skeleton = MakeSkeleton();
        model.clips    = {MakeClip("Walk", 0.0f), MakeClip("Aim", 10.0f), MakeClip("Throw", 20.0f)};
        model.boneMasks["Upper"] =
            fg::BuildBoneMask({{"Spine", 0.5f}, {"Head", 1.0f}}, model.skeleton);
        return model;
    }

    float JointX(const fra::LocalPose &pose, std::size_t joint)
    {
        return pose.joints[joint].translation.x;
    }
} // namespace

TEST_F(AnimationMaskSpec, SidecarSitsNextToTheModel)
{
    EXPECT_EQ(fg::AnimationMaskSidecarRelativePath("Models/Red.glb").generic_string(),
              "Models/Red.anim-masks.json");
}

TEST_F(AnimationMaskSpec, RoundTripsAndDropsZeroWeights)
{
    const fg::AnimationMaskMap masks {
        {"Empty", {}},
        {"Upper \"body\"\n", {{"Hips", 0.0f}, {"mixamorig:Spine", 0.3f}, {"Head", 1.0f}}},
    };
    std::string error;
    ASSERT_TRUE(fg::SaveAnimationMaskSidecar(file(), masks, &error)) << error;
    ASSERT_TRUE(fg::SaveAnimationMaskSidecar(file(), masks, &error)) << error;

    fg::AnimationMaskMap loaded;
    ASSERT_TRUE(fg::LoadAnimationMaskSidecar(file(), loaded, &error)) << error;
    ASSERT_EQ(loaded.size(), 2u);
    EXPECT_TRUE(loaded.at("Empty").empty());
    const fg::AnimationMaskWeights expected {{"mixamorig:Spine", 0.3f}, {"Head", 1.0f}};
    EXPECT_EQ(loaded.at("Upper \"body\"\n"), expected);
    EXPECT_FALSE(std::filesystem::exists(file().string() + ".tmp"));
}

TEST_F(AnimationMaskSpec, LoadClampsWeights)
{
    write(R"({"version":1,"masks":{"M":{"A":7,"B":-1,"C":0.5}}})");
    fg::AnimationMaskMap loaded;
    ASSERT_TRUE(fg::LoadAnimationMaskSidecar(file(), loaded));
    EXPECT_FLOAT_EQ(loaded.at("M").at("A"), 1.0f);
    EXPECT_FLOAT_EQ(loaded.at("M").at("B"), 0.0f);
    EXPECT_FLOAT_EQ(loaded.at("M").at("C"), 0.5f);
}

TEST_F(AnimationMaskSpec, LoadRejectsWhatItCannotPreserve)
{
    for(const char *text : {"{", "[]", R"({"masks":{}})", R"({"version":99,"masks":{}})",
                            R"({"version":1,"masks":[]})", R"({"version":1,"masks":{"M":{"A":"x"}}})"})
    {
        write(text);
        fg::AnimationMaskMap loaded;
        std::string error;
        EXPECT_FALSE(fg::LoadAnimationMaskSidecar(file(), loaded, &error)) << text;
        EXPECT_FALSE(error.empty()) << text;
        EXPECT_TRUE(loaded.empty()) << text;
    }
}

TEST_F(AnimationMaskSpec, WeightEditsFollowTheHierarchy)
{
    const auto skeleton = MakeSkeleton();
    fg::AnimationMaskWeights weights;

    fg::SetAnimationMaskWeight(weights, skeleton, 2, 1.0f, true);
    EXPECT_EQ(weights, (fg::AnimationMaskWeights {{"Head", 1.0f}, {"Spine", 1.0f}}));

    fg::SetAnimationMaskWeight(weights, skeleton, 2, 0.5f, false);
    EXPECT_EQ(weights, (fg::AnimationMaskWeights {{"Head", 1.0f}, {"Spine", 0.5f}}));

    fg::SetAnimationMaskWeight(weights, skeleton, 1, 0.0f, true);
    EXPECT_TRUE(weights.empty());
}

TEST_F(AnimationMaskSpec, BoneMaskIgnoresUnknownJoints)
{
    const auto mask = fg::BuildBoneMask({{"Spine", 0.5f}, {"Tail", 1.0f}}, MakeSkeleton());
    EXPECT_EQ(mask.weights, (std::vector<float> {0.0f, 0.0f, 0.5f, 0.0f}));
}

TEST_F(AnimationMaskSpec, LayerMovesOnlyMaskedJoints)
{
    const auto model = MakeModel();
    fg::AnimationLayer layer {.clip = "Aim", .mask = "Upper", .weight = 1.0f};
    const auto base = fra::SampleClip(model.skeleton, model.clips[0], 0.0f);

    const auto pose = fg::ApplyAnimationLayer(layer, model, base);
    EXPECT_FLOAT_EQ(JointX(pose, 0), 10.0f); // Head
    EXPECT_FLOAT_EQ(JointX(pose, 1), 0.0f);  // Hips
    EXPECT_FLOAT_EQ(JointX(pose, 2), 5.0f);  // Spine
    EXPECT_FLOAT_EQ(JointX(pose, 3), 0.0f);  // Leg

    layer.mask = "Missing";
    EXPECT_FLOAT_EQ(JointX(fg::ApplyAnimationLayer(layer, model, base), 0), 0.0f);
}

TEST_F(AnimationMaskSpec, LayerCrossFadesBetweenClips)
{
    const auto model = MakeModel();
    fg::AnimationLayer layer {.clip      = "Throw",
                              .mask      = "Upper",
                              .weight    = 1.0f,
                              .fromClip  = "Aim",
                              .blend     = 0.0f,
                              .blendRate = 2.0f};
    const auto base = fra::SampleClip(model.skeleton, model.clips[0], 0.0f);

    ASSERT_TRUE(fg::AdvanceAnimationLayer(layer, model, 0.25f, nullptr));
    EXPECT_FLOAT_EQ(JointX(fg::ApplyAnimationLayer(layer, model, base), 0), 15.0f);
    ASSERT_TRUE(fg::AdvanceAnimationLayer(layer, model, 0.25f, nullptr));
    EXPECT_TRUE(layer.fromClip.empty());
    EXPECT_FLOAT_EQ(JointX(fg::ApplyAnimationLayer(layer, model, base), 0), 20.0f);
}

TEST_F(AnimationMaskSpec, OneShotHoldsItsLastFrameAndFadesOut)
{
    const auto model = MakeModel();
    fg::AnimationLayer layer {.clip = "Aim", .mask = "Upper", .fadeRate = 4.0f};

    ASSERT_TRUE(fg::AdvanceAnimationLayer(layer, model, 0.125f, nullptr));
    EXPECT_FLOAT_EQ(layer.weight, 0.5f);
    EXPECT_FALSE(layer.finished);
    ASSERT_TRUE(fg::AdvanceAnimationLayer(layer, model, 5.0f, nullptr));
    EXPECT_FLOAT_EQ(layer.weight, 1.0f);
    EXPECT_FLOAT_EQ(layer.timeSec, 1.0f);
    EXPECT_TRUE(layer.finished);

    layer.targetWeight = 0.0f;
    EXPECT_TRUE(fg::AdvanceAnimationLayer(layer, model, 0.125f, nullptr));
    EXPECT_FALSE(fg::AdvanceAnimationLayer(layer, model, 0.125f, nullptr));
}

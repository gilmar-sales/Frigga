#include "EmptyApp.hpp"

#include <Editor/Theme/CarbonIconsFont.hpp>

#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Editor/EditorIconBillboard.hpp>
#include <Frigga/Editor/LightDebugDraw.hpp>

#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>
#include <imgui.h>

#include <cmath>

namespace
{
    class LightDebugDrawSpec: public testing::Test
    {
      protected:
        static constexpr float kSize = 800.0f;

        void SetUp() override
        {
            mApp      = skr::ApplicationBuilder()
                            .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr.WithComponent<fg::LightComponent>()
                               .WithComponent<fg::LayerComponent>()
                               .WithHierarchyPropagation<fg::TransformPolicy>();
                            })
                            .Build<EmptyApp>();
            mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();

            ImGui::CreateContext();
            ImGuiIO &io    = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = {kSize, kSize};
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            ImGui::NewFrame();
        }

        void TearDown() override
        {
            ImGui::EndFrame();
            ImGui::DestroyContext();
        }

        skr::Arc<EmptyApp> mApp;
        skr::Arc<fr::Registry> mRegistry;
    };

    TEST_F(LightDebugDrawSpec, MarksTheCenterWithAnIconInsteadOfAxisLines)
    {
        // Looking down -Z at a directional light that points the same way: its
        // direction line collapses to the center, so only the marker has a size.
        fg::TransformComponent transform{};
        fg::LightComponent light{};
        light.type = fra::LightType::Directional;
        mRegistry->CreateEntity(transform, light);
        fg::TransformUtil::Flush(*mRegistry);

        const fra::Mat4 view = fra::Translate(fra::Mat4(1.0f), fra::Vec3{0.0f, 0.0f, -1.0f});
        fra::Mat4 projection = fra::Perspective(fra::Radians(60.0f), 1.0f, 0.1f, 100.0f);
        projection[1][1] *= -1.0f;

        ImDrawList *drawList = ImGui::GetForegroundDrawList();
        fg::LightDebugDraw::Draw(drawList, mRegistry, view, projection, {0.0f, 0.0f},
                                 {kSize, kSize});

        ASSERT_GT(drawList->VtxBuffer.Size, 0);
        for(const ImDrawVert &vertex: drawList->VtxBuffer)
        {
            EXPECT_LT(std::abs(vertex.pos.x - kSize * 0.5f), 30.0f);
            EXPECT_LT(std::abs(vertex.pos.y - kSize * 0.5f), 30.0f);
        }
    }

    TEST(LightDebugDrawIcons, MatchTheEditorIconFont)
    {
        EXPECT_STREQ(fg::EditorIconBillboard::kPointLight, ICON_FG_POINT_LIGHT);
        EXPECT_STREQ(fg::EditorIconBillboard::kDirectionalLight, ICON_FG_DIRECTIONAL_LIGHT);
        EXPECT_STREQ(fg::EditorIconBillboard::kSpotLight, ICON_FG_LIGHT);
        EXPECT_STREQ(fg::EditorIconBillboard::kAreaLight, ICON_FG_BOUNDING_BOX);
    }
} // namespace

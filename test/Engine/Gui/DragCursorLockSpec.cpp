#include <Frigga/Gui/DragCursorLock.hpp>
#include <gtest/gtest.h>

#include <SDL3/SDL.h>
#include <imgui.h>

namespace
{
    class SdlPointer final: public fg::DragCursorLock::Pointer
    {
      public:
        explicit SdlPointer(SDL_Window *window) : mWindow(window)
        {
        }

        bool HasKeyboardFocus() const override
        {
            return SDL_GetKeyboardFocus() == mWindow;
        }

        bool IsRelativeMouseMode() const override
        {
            return SDL_GetWindowRelativeMouseMode(mWindow);
        }

        void SetRelativeMouseMode(bool enabled) override
        {
            SDL_SetWindowRelativeMouseMode(mWindow, enabled);
        }

        void WarpMouse(float x, float y) override
        {
            SDL_WarpMouseInWindow(mWindow, x, y);
        }

      private:
        SDL_Window *mWindow;
    };

    /// Real SDL (dummy driver) and real ImGui, driven frame by frame like GuiLayer does.
    class DragCursorLockSpec: public testing::Test
    {
      protected:
        static constexpr float kWidth = 400.0f;

        void SetUp() override
        {
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
            ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_VIDEO)) << SDL_GetError();
            mWindow = SDL_CreateWindow("drag", static_cast<int>(kWidth), 300, 0);
            ASSERT_NE(mWindow, nullptr) << SDL_GetError();
            SDL_PumpEvents();
            ASSERT_EQ(SDL_GetKeyboardFocus(), mWindow);

            ImGui::CreateContext();
            ImGuiIO &io    = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = {kWidth, 300.0f};
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            io.ConfigInputTrickleEventQueue = false;
            Frame();
            Frame();
        }

        void TearDown() override
        {
            mVisible = false;
            if(ImGui::GetCurrentContext() != nullptr)
            {
                Frame(); // drops any lock still held
                ImGui::DestroyContext();
            }
            SDL_DestroyWindow(mWindow);
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        }

        void Frame()
        {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({kWidth, 300});
            ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoDecoration);
            if(mVisible)
            {
                ImGui::DragFloat3("v", mValue, 1.0f);
                mField = ImGui::GetItemRectMin();
                fg::DragCursorLock::HoldForLastItem();
            }
            ImGui::End();
            ImGui::Render();
            SdlPointer pointer(mWindow);
            fg::DragCursorLock::EndFrame(&pointer);
        }

        /// Like SDL: x is clamped to the window, xrel is the raw movement.
        void Move(float dx)
        {
            mMouse.x = std::clamp(mMouse.x + dx, 0.0f, kWidth - 1.0f);
            SDL_Event event {};
            event.type        = SDL_EVENT_MOUSE_MOTION;
            event.motion.x    = mMouse.x;
            event.motion.y    = mMouse.y;
            event.motion.xrel = dx;
            if(!fg::DragCursorLock::ProcessEvent(event))
            {
                ImGui::GetIO().AddMousePosEvent(mMouse.x, mMouse.y);
            }
            Frame();
        }

        void Press()
        {
            mMouse = {mField.x + 10.0f, mField.y + 5.0f};
            ImGui::GetIO().AddMousePosEvent(mMouse.x, mMouse.y);
            Frame();
            Button(true);
        }

        void Button(bool down)
        {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down);
            Frame();
        }

        bool Locked() const
        {
            return SDL_GetWindowRelativeMouseMode(mWindow);
        }

        SDL_Window *mWindow = nullptr;
        float mValue[3]     = {};
        ImVec2 mField;
        ImVec2 mMouse;
        bool mVisible = true;
    };
} // namespace

TEST_F(DragCursorLockSpec, DragContinuesPastBothWindowEdges)
{
    Press();
    EXPECT_FALSE(Locked()) << "a plain click must not hide the cursor";
    Move(10);
    ASSERT_TRUE(Locked());

    const float start = mValue[0];
    for(int i = 0; i < 50; ++i)
    {
        Move(40);
    }
    EXPECT_NEAR(mValue[0], start + 2000.0f, 0.01f);
    for(int i = 0; i < 100; ++i)
    {
        Move(-40);
    }
    EXPECT_NEAR(mValue[0], start - 2000.0f, 0.01f);
}

TEST_F(DragCursorLockSpec, ReleaseRestoresCursorAndKeepsValue)
{
    Press();
    const ImVec2 origin = mMouse;
    Move(10);
    Move(1000);
    const float value = mValue[0];

    Button(false);
    EXPECT_FALSE(Locked());
    float x = 0, y = 0;
    SDL_GetMouseState(&x, &y);
    EXPECT_NEAR(x, origin.x, 0.5f);
    EXPECT_NEAR(y, origin.y, 0.5f);

    Frame();
    EXPECT_NEAR(ImGui::GetIO().MousePos.x, origin.x, 0.5f);
    EXPECT_EQ(mValue[0], value);
}

TEST_F(DragCursorLockSpec, FieldDisappearingMidDragUnlocks)
{
    Press();
    Move(10);
    ASSERT_TRUE(Locked());
    mVisible = false;
    Frame();
    EXPECT_FALSE(Locked());
}

TEST_F(DragCursorLockSpec, SelectingTextWhileTypingDoesNotLock)
{
    Press();
    Button(false);
    Button(true); // double click turns the field into a text input
    Button(false);
    ASSERT_TRUE(ImGui::GetIO().WantTextInput);
    Button(true);
    Move(20);
    EXPECT_FALSE(Locked());
    Button(false);
}

TEST_F(DragCursorLockSpec, LeavesCursorAloneWhenGameplayOwnsIt)
{
    Press();
    ASSERT_TRUE(SDL_SetWindowRelativeMouseMode(mWindow, true));
    Move(10);
    Button(false);
    EXPECT_TRUE(Locked());
    SDL_SetWindowRelativeMouseMode(mWindow, false);
}

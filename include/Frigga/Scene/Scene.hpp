#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/EditorCamera.hpp"
#include "Frigga/Scene/SceneLayers.hpp"

#include <Freya/Core/Renderer.hpp>
#include <Freya/Core/Window.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    class PrimitiveMeshFactory;
    class UserComponentRegistry;

    class SceneSerializer;

    enum class SceneTemplate : std::uint8_t
    {
        D3 = 0,
        D2 = 1,
    };

    class FRI_API Scene
    {
      public:
        Scene(const skr::Arc<fra::Renderer> &renderer, const skr::Arc<fra::Window> &window,
              const skr::Arc<skr::Logger<Scene>> &logger, const skr::Arc<fr::Registry> &ecsRegistry,
              const skr::Arc<PrimitiveMeshFactory> &primitives,
              const skr::Arc<AssetRegistry> &assets,
              const skr::Arc<UserComponentRegistry> &userComponents);
        ~Scene() = default;

        void Update(float ts);
        void OnEditorRender(float ts);

        void NewScene();
        void NewSceneFromTemplate(SceneTemplate sceneTemplate);
        bool SaveScene(const std::filesystem::path &path);
        bool SaveScene();
        bool LoadScene(const std::filesystem::path &path);
        /// Follows a rename of the scene file on disk; reads and writes nothing.
        void SetPath(std::filesystem::path path);

        /// Serialize the current edit scene without changing path / disk files.
        bool CaptureSnapshot(std::string &outJson);
        /// Like CaptureSnapshot, but for an in-session Play/Stop round trip: materials keep their
        /// live ids so RestoreSnapshot does not rebuild textures/materials from paths.
        bool CaptureSimulationSnapshot(std::string &outJson);
        /// Replace entities from a previous CaptureSnapshot; preserves the scene path.
        bool RestoreSnapshot(std::string_view json);
        /// Same, for a snapshot of the scene saved at @p path.
        bool RestoreSnapshot(std::string_view json, const std::filesystem::path &path);

        [[nodiscard]] bool HasPath() const
        {
            return !mPath.empty();
        }

        [[nodiscard]] const std::filesystem::path &GetPath() const
        {
            return mPath;
        }

        [[nodiscard]] std::string GetDisplayName() const
        {
            if(mPath.empty())
            {
                return "untitled";
            }
            return mPath.filename().string();
        }

        [[nodiscard]] fr::Entity GetMainCameraEntity() const
        {
            return mMainCameraEntity;
        }

        [[nodiscard]] bool IsMainCamera(fr::Entity entity) const
        {
            return entity == mMainCameraEntity;
        }

        [[nodiscard]] EditorCamera &GetEditorCamera()
        {
            return mEditorCamera;
        }

        [[nodiscard]] const EditorCamera &GetEditorCamera() const
        {
            return mEditorCamera;
        }

        [[nodiscard]] EditorCamera &GetPreviewCamera()
        {
            return mPreviewCamera;
        }

        [[nodiscard]] const EditorCamera &GetPreviewCamera() const
        {
            return mPreviewCamera;
        }

        void PreferEditorCamera()
        {
            mCameraMode = CameraMode::Editor;
        }

        void PreferGameplayCamera()
        {
            mCameraMode = CameraMode::Gameplay;
        }

        void PreferPreviewCamera()
        {
            mCameraMode = CameraMode::Preview;
        }

        [[nodiscard]] bool IsUsingEditorCamera() const
        {
            return mCameraMode == CameraMode::Editor;
        }

        [[nodiscard]] bool IsUsingPreviewCamera() const
        {
            return mCameraMode == CameraMode::Preview;
        }

        /// Editor layers in display order; see SceneLayers.
        [[nodiscard]] std::vector<SceneLayer> &GetLayers()
        {
            return mLayers;
        }

        [[nodiscard]] const std::vector<SceneLayer> &GetLayers() const
        {
            return mLayers;
        }

        void SetRenderIsolation(fr::Entity entity)
        {
            mRenderIsolation = entity;
        }

        void ClearRenderIsolation()
        {
            mRenderIsolation.reset();
        }

        [[nodiscard]] bool HasRenderIsolation() const
        {
            return mRenderIsolation.has_value();
        }

        [[nodiscard]] fr::Entity GetRenderIsolation() const
        {
            return mRenderIsolation.value_or(static_cast<fr::Entity>(-1));
        }

        /// Main-window Freya renderer (seeded when Scene is warmed from the window scope).
        /// Safe for gameplay modules: Freyr constructs systems from a fresh scope each
        /// Update, so injecting Scoped `fra::Renderer` / `WindowOptions` / `Window` crashes.
        [[nodiscard]] const skr::Arc<fra::Renderer> &GetRenderer() const
        {
            return mRenderer;
        }

        /// Main-window drawable size source for screen UI when no Editor viewport is active.
        [[nodiscard]] const skr::Arc<fra::Window> &GetWindow() const
        {
            return mWindow;
        }

        /// Service scope of the main window (set when the application warms Scene). Use it for
        /// Freya objects that record GPU work on the window's frame command pool, e.g.
        /// fra::UiModelPreview. A Freyr system's own provider resolves Scoped Freya services
        /// (CommandPool, WindowOptions) from a fresh scope whose command buffers are never begun.
        [[nodiscard]] const skr::Arc<skr::ServiceProvider> &GetWindowServices() const
        {
            return mWindowServices;
        }

        void SetWindowServices(const skr::Arc<skr::ServiceProvider> &services)
        {
            mWindowServices = services;
        }

      private:
        enum class CameraMode : std::uint8_t
        {
            Editor = 0,
            Gameplay,
            Preview,
        };

        friend class SceneSerializer;
        friend class SceneLoader;

        void ClearEntities();
        void notifyLoaded();
        void CreateDefaultEntities();
        void CreateDefaultEntities3D();
        void CreateDefaultEntities2D();
        void FlushEcs();

        skr::Arc<fr::Registry> mEcsRegistry;
        skr::Arc<fra::Renderer> mRenderer;
        skr::Arc<fra::Window> mWindow;
        skr::Arc<skr::ServiceProvider> mWindowServices;
        skr::Arc<skr::Logger<Scene>> mLogger;
        skr::Arc<PrimitiveMeshFactory> mPrimitives;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<UserComponentRegistry> mUserComponents;
        fr::Entity mMainCameraEntity {};
        EditorCamera mEditorCamera {};
        EditorCamera mPreviewCamera {};
        CameraMode mCameraMode = CameraMode::Editor;
        std::optional<fr::Entity> mRenderIsolation {};
        std::filesystem::path mPath {};
        /// Last, so the offsets read by inline accessors in built gameplay modules stay valid.
        std::vector<SceneLayer> mLayers {};
    };

} // namespace FRIGGA_NAMESPACE

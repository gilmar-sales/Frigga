#include "Frigga/Module/GameplayModuleHost.hpp"
#include "Frigga/Serialization/FormatVersions.hpp"

#include "Frigga/Core/FrameDispatcher.hpp"
#include "Frigga/Module/FriFreyaUiKeep.hpp"
#include "Frigga/Scene/Prefab.hpp"

#include <Freyr/Core/SystemManager.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace FRIGGA_NAMESPACE
{
    namespace
    {
#ifdef _WIN32
        void *OpenLibrary(const char *path)
        {
            return static_cast<void *>(LoadLibraryA(path));
        }

        void CloseLibrary(void *handle)
        {
            if(handle)
            {
                FreeLibrary(static_cast<HMODULE>(handle));
            }
        }

        void *LookupSymbol(void *handle, const char *name)
        {
            return reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(handle), name));
        }

        std::string LastDlError()
        {
            // Read the code first: nothing below may call Win32 APIs that overwrite it.
            const DWORD code = GetLastError();
            if(code == 0)
            {
                return "LoadLibrary/GetProcAddress failed (no error code)";
            }
            char *text = nullptr;
            const DWORD len =
                FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                   FORMAT_MESSAGE_IGNORE_INSERTS,
                               nullptr, code, 0, reinterpret_cast<LPSTR>(&text), 0, nullptr);
            std::string message = "Win32 error " + std::to_string(code);
            if(len != 0 && text != nullptr)
            {
                std::string system(text, len);
                while(!system.empty() && (system.back() == '\n' || system.back() == '\r' ||
                                          system.back() == ' ' || system.back() == '.'))
                {
                    system.pop_back();
                }
                message += ": " + system;
            }
            if(text != nullptr)
            {
                LocalFree(text);
            }
            return message;
        }
#else
        void *OpenLibrary(const char *path)
        {
            return dlopen(path, RTLD_NOW | RTLD_LOCAL);
        }

        void CloseLibrary(void *handle)
        {
            if(handle)
            {
                dlclose(handle);
            }
        }

        void *LookupSymbol(void *handle, const char *name)
        {
            return dlsym(handle, name);
        }

        std::string LastDlError()
        {
            const char *err = dlerror();
            return err ? err : "dlopen/dlsym failed";
        }
#endif

        [[nodiscard]] std::filesystem::path MakeStagedLibraryPath(
            const std::filesystem::path &source, std::uint64_t generation)
        {
            const auto stamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count();
            auto staged      = source;
            staged += ".reload-" + std::to_string(generation) + "-" + std::to_string(stamp);
            return staged;
        }

        void RemoveFileQuietly(const std::filesystem::path &path)
        {
            if(path.empty())
            {
                return;
            }
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }

        void CleanupStaleStagedCopies(const std::filesystem::path &source,
                                      const std::filesystem::path &keep)
        {
            const auto parent = source.parent_path();
            const auto prefix = source.filename().string() + ".reload-";
            std::error_code ec;
            if(!std::filesystem::exists(parent, ec))
            {
                return;
            }
            for(const auto &entry: std::filesystem::directory_iterator(parent, ec))
            {
                if(ec || !entry.is_regular_file(ec))
                {
                    continue;
                }
                const auto name = entry.path().filename().string();
                if(!name.starts_with(prefix))
                {
                    continue;
                }
                if(!keep.empty() && entry.path() == keep)
                {
                    continue;
                }
                RemoveFileQuietly(entry.path());
            }
        }
    } // namespace

    GameplayModuleHost::GameplayModuleHost(const skr::Arc<fr::Registry> &registry,
                                           const skr::Arc<UserComponentRegistry> &userComponents,
                                           const skr::Arc<fr::SystemManager> &systemManager,
                                           const skr::Arc<skr::ServiceProvider> &services,
                                           const skr::Arc<skr::Logger<GameplayModuleHost>> &logger,
                                           const skr::Arc<FrameDispatcher> &dispatcher)
        : mRegistry(registry), mUserComponents(userComponents), mSystemManager(systemManager),
          mServices(services), mLogger(logger), mDispatcher(dispatcher)
    {
        if(services)
        {
            mEvents = services->TryGetService<fr::EventManager>().value_or(nullptr);
        }
        FriKeepComponentInspectorSymbols();
        FriKeepPrefabSymbols();
        FriKeepFreyaUiSymbols();
    }

    GameplayModuleHost::~GameplayModuleHost()
    {
        Unload();
    }

    bool GameplayModuleHost::IsLoaded() const
    {
        std::lock_guard lock(mMutex);
        for(const auto &slot: mModules)
        {
            if(slot.module && slot.api && slot.attached)
            {
                return true;
            }
        }
        return false;
    }

    bool GameplayModuleHost::IsModuleLoaded(std::string_view id) const
    {
        std::lock_guard lock(mMutex);
        for(const auto &slot: mModules)
        {
            if(slot.id == id && slot.module && slot.attached)
            {
                return true;
            }
        }
        return false;
    }

    std::size_t GameplayModuleHost::LoadedCount() const
    {
        std::lock_guard lock(mMutex);
        std::size_t count = 0;
        for(const auto &slot: mModules)
        {
            if(slot.module && slot.attached)
            {
                ++count;
            }
        }
        return count;
    }

    std::vector<std::string> GameplayModuleHost::GetLoadedModuleIds() const
    {
        std::lock_guard lock(mMutex);
        std::vector<std::string> ids;
        for(const auto &slot: mModules)
        {
            if(slot.module && slot.attached)
            {
                ids.push_back(slot.id);
            }
        }
        return ids;
    }

    std::vector<std::string> GameplayModuleHost::GetRegisteredTypeIds() const
    {
        std::vector<std::string> ids;
        if(!mUserComponents)
        {
            return ids;
        }
        for(const auto &ops: mUserComponents->GetTypes())
        {
            ids.push_back(ops.typeId);
        }
        return ids;
    }

    std::size_t GameplayModuleHost::RegisteredTypeCount() const
    {
        return mUserComponents ? mUserComponents->GetTypesRef().size() : 0;
    }

    bool GameplayModuleHost::LoadAll(const std::vector<ModuleLoadRequest> &modules,
                                     bool stageForReload)
    {
        std::lock_guard lock(mMutex);
        unloadAllUnlocked(/*preserveUserComponents=*/true);
        mLastError.clear();
        bool any = false;
        for(std::size_t i = 0; i < modules.size(); ++i)
        {
            const bool last = i + 1 == modules.size();
            if(loadUnlocked(modules[i], last, stageForReload))
            {
                any = true;
            }
        }
        if(!modules.empty() && !any)
        {
            if(mLastError.empty())
            {
                mLastError = "No module libraries could be loaded";
            }
            return false;
        }
        return true;
    }

    bool GameplayModuleHost::Load(const std::filesystem::path &libraryPath)
    {
        return LoadAll(
            {
                ModuleLoadRequest{.id = "gameplay", .libraryPath = libraryPath}
        },
            /*stageForReload=*/true);
    }

    bool GameplayModuleHost::Reload()
    {
        std::vector<ModuleLoadRequest> requests;
        {
            std::lock_guard lock(mMutex);
            if(mModules.empty())
            {
                mLastError = "No module library path set";
                return false;
            }
            for(const auto &slot: mModules)
            {
                requests.push_back(ModuleLoadRequest{
                    .id = slot.id, .name = slot.name, .libraryPath = slot.libraryPath});
            }
        }
        return LoadAll(requests, /*stageForReload=*/true);
    }

    void GameplayModuleHost::Unload()
    {
        std::lock_guard lock(mMutex);
        unloadAllUnlocked(/*preserveUserComponents=*/false);
    }

    void GameplayModuleHost::UpdateModule(float deltaTime)
    {
        std::lock_guard lock(mMutex);
        for(auto &slot: mModules)
        {
            if(slot.module && slot.api && slot.api->on_update && slot.attached)
            {
                slot.api->on_update(slot.module, deltaTime);
            }
        }
    }

    bool GameplayModuleHost::loadUnlocked(const ModuleLoadRequest &request, bool restoreAfterAttach,
                                          bool stageForReload)
    {
        const auto &libraryPath = request.libraryPath;
        if(libraryPath.empty() || !std::filesystem::exists(libraryPath))
        {
            mLastError = "Module library not found: " + libraryPath.string();
            mLogger->LogWarning("{}", mLastError);
            return false;
        }

        const auto absolute = std::filesystem::weakly_canonical(libraryPath);
        const auto staged =
            stageForReload ? MakeStagedLibraryPath(absolute, ++mLoadGeneration) : absolute;
        const auto removeStaged = [&]() {
            if(stageForReload)
            {
                RemoveFileQuietly(staged);
            }
        };
        if(stageForReload)
        {
            std::error_code ec;
            std::filesystem::copy_file(absolute, staged,
                                       std::filesystem::copy_options::overwrite_existing, ec);
            if(ec)
            {
                mLastError = "Failed to stage module for reload: " + ec.message();
                mLogger->LogError("{} ({})", mLastError, staged.string());
                return false;
            }
        }

        LoadedModule slot;
        slot.id          = request.id.empty() ? absolute.stem().string() : request.id;
        slot.name        = request.name.empty() ? slot.id : request.name;
        slot.libraryPath = absolute;
        slot.handle      = OpenLibrary(staged.string().c_str());
        if(!slot.handle)
        {
            mLastError = LastDlError();
            mLogger->LogError("Failed to load module {}: {}", staged.string(), mLastError);
            removeStaged();
            return false;
        }

        // Checked before any Freyr/Frigga type is touched: a module built against another SDK
        // has different offsets, so running it would corrupt memory instead of failing cleanly.
        using AbiFn   = std::uint32_t (*)();
        auto *abiFn   = LookupSymbol(slot.handle, "fri_module_abi_version");
        if(!abiFn)
        {
            mLastError = "Module has no ABI revision (built before ABI " +
                         std::to_string(FRIGGA_MODULE_ABI_VERSION) + "); rebuild it against the current SDK";
            mLogger->LogError("{} ({})", mLastError, absolute.string());
            CloseLibrary(slot.handle);
            removeStaged();
            return false;
        }
        const auto moduleAbi = reinterpret_cast<AbiFn>(abiFn)();
        if(moduleAbi != FRIGGA_MODULE_ABI_VERSION)
        {
            mLastError = "Module ABI " + std::to_string(moduleAbi) + " does not match the Editor ABI " +
                         std::to_string(FRIGGA_MODULE_ABI_VERSION) + "; rebuild it against the current SDK";
            mLogger->LogError("{} ({})", mLastError, absolute.string());
            CloseLibrary(slot.handle);
            removeStaged();
            return false;
        }

        // The module ABI only tracks the C interface; dependency and engine layout changes are
        // tracked by the SDK ABI.
        auto *sdkAbiFn    = LookupSymbol(slot.handle, "fri_module_sdk_abi_version");
        const auto sdkAbi = sdkAbiFn ? reinterpret_cast<AbiFn>(sdkAbiFn)() : 0u;
        if(sdkAbi != FormatVersion::SdkAbi)
        {
            mLastError = (sdkAbiFn ? "Module SDK ABI " + std::to_string(sdkAbi) + " does not match"
                                   : std::string("Module has no SDK ABI revision to match")) +
                         " the Editor SDK ABI " + std::to_string(FormatVersion::SdkAbi) +
                         "; rebuild it against the current SDK";
            mLogger->LogError("{} ({})", mLastError, absolute.string());
            CloseLibrary(slot.handle);
            removeStaged();
            return false;
        }

        using ApiFn  = const FriModuleApi *(*)();
        auto *symbol = LookupSymbol(slot.handle, "fri_module_api");
        if(!symbol)
        {
            mLastError = "Missing export fri_module_api: " + LastDlError();
            mLogger->LogError("{}", mLastError);
            CloseLibrary(slot.handle);
            removeStaged();
            return false;
        }

        auto *getApi = reinterpret_cast<ApiFn>(symbol);
        slot.api     = getApi();
        if(!slot.api || !slot.api->create || !slot.api->destroy)
        {
            mLastError = "Invalid FriModuleApi table";
            mLogger->LogError("{}", mLastError);
            CloseLibrary(slot.handle);
            removeStaged();
            return false;
        }

        slot.module = slot.api->create();
        if(!slot.module)
        {
            mLastError = "fri_module_api create() returned null";
            mLogger->LogError("{}", mLastError);
            CloseLibrary(slot.handle);
            removeStaged();
            return false;
        }

        slot.stagedLibraryPath = staged;
        CleanupStaleStagedCopies(absolute, staged);
        attachUnlocked(slot, restoreAfterAttach);
        if(stageForReload)
        {
            mLogger->LogInformation("Loaded module {} from {} (staged {})", slot.id,
                                    absolute.string(), staged.filename().string());
        }
        else
        {
            mLogger->LogInformation("Loaded module {} from {}", slot.id, absolute.string());
        }
        mModules.push_back(std::move(slot));
        return true;
    }

    void GameplayModuleHost::unloadAllUnlocked(bool preserveUserComponents)
    {
        // Commit deferred adds/removes before both capture and the strip pass. Otherwise
        // DetachAll can discover a live component only after it has finished stripping.
        if(!mModules.empty())
        {
            mRegistry->ExecuteTasks();
        }

        if(preserveUserComponents && mPendingRestore.entries.empty() && mUserComponents)
        {
            mPendingRestore = mUserComponents->CaptureAll(*mRegistry);
            mLogger->LogInformation(
                "Captured {} gameplay component instance(s) before module unload",
                mPendingRestore.entries.size());
        }
        else if(!preserveUserComponents)
        {
            mPendingRestore = {};
        }

        if(mUserComponents)
        {
            mUserComponents->DetachAll(*mRegistry);
        }

        for(auto it = mModules.rbegin(); it != mModules.rend(); ++it)
        {
            if(it->module && it->api && it->attached && it->api->on_detach)
            {
                it->api->on_detach(it->module);
            }
            it->attached = false;
            unloadOneUnlocked(*it, preserveUserComponents);
        }
        mModules.clear();
    }

    void GameplayModuleHost::unloadOneUnlocked(LoadedModule &slot, bool)
    {
        if(slot.module && slot.api && slot.api->destroy)
        {
            slot.api->destroy(slot.module);
        }
        slot.module = nullptr;
        slot.api    = nullptr;
        // Queued tasks and expired event listeners hold code of the library closed below.
        if(mDispatcher)
        {
            mDispatcher->Discard();
        }
        if(mEvents)
        {
            mEvents->Flush();
        }
        if(slot.handle)
        {
            CloseLibrary(slot.handle);
            slot.handle = nullptr;
        }
        RemoveFileQuietly(slot.stagedLibraryPath);
        slot.stagedLibraryPath.clear();
    }

    void GameplayModuleHost::attachUnlocked(LoadedModule &slot, bool restoreAfterAttach)
    {
        if(!slot.module || !slot.api || !slot.api->on_attach || slot.attached)
        {
            return;
        }

        FriHost host{.registry        = mRegistry.get(),
                     .user_components = mUserComponents.get(),
                     .system_manager  = mSystemManager.get(),
                     .services        = mServices.get(),
                     .module_id       = slot.id.c_str(),
                     .module_name     = slot.name.c_str()};
        slot.api->on_attach(slot.module, &host);
        slot.attached = true;

        mLogger->LogInformation("Module {} attached; {} user component type(s) total", slot.id,
                                mUserComponents->GetTypes().size());

        if(const auto deferred = mUserComponents->ApplyDeferred(*mRegistry); deferred > 0)
        {
            mLogger->LogInformation(
                "Applied {} deferred gameplay component instance(s) after module load", deferred);
        }

        if(restoreAfterAttach && !mPendingRestore.entries.empty())
        {
            const auto restored = mUserComponents->RestoreAll(*mRegistry, mPendingRestore);
            mLogger->LogInformation("Restored {} gameplay component instance(s) after module load",
                                    restored);
            mPendingRestore = {};
        }
    }

} // namespace FRIGGA_NAMESPACE

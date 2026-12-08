#pragma once

#include <SDL3/SDL_dialog.h>
#include <Skirnir/Common/Arc.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

// Each layer polls on the editor thread. SDL's callback owns only its result,
// which can outlive the dialog object when a layer or project is closed.
class EditorFileDialog
{
  public:
    using Callback = void (*)(void *, const std::filesystem::path &);

    EditorFileDialog()                                    = default;
    EditorFileDialog(const EditorFileDialog &)            = delete;
    EditorFileDialog &operator=(const EditorFileDialog &) = delete;

    [[nodiscard]] bool Busy() const
    {
        return static_cast<bool>(mResult);
    }

    void Show(SDL_FileDialogType type, SDL_Window *window,
              std::span<const SDL_DialogFileFilter> filters, std::string location,
              std::uint64_t generation, Callback callback, void *receiver)
    {
        if(Busy()) return;
        auto result         = skr::MakeArc<Result>();
        result->location    = std::move(location);
        auto request        = std::make_unique<skr::Arc<Result>>(result);
        mResult             = std::move(result);
        mGeneration         = generation;
        mCallback           = callback;
        mReceiver           = receiver;
        const char *initial = mResult->location.empty() ? nullptr : mResult->location.c_str();
        auto *userdata      = request.release();
        const auto count    = static_cast<int>(filters.size());
        switch(type)
        {
        case SDL_FILEDIALOG_OPENFILE:
            SDL_ShowOpenFileDialog(Complete, userdata, window, filters.data(), count, initial,
                                   false);
            break;
        case SDL_FILEDIALOG_SAVEFILE:
            SDL_ShowSaveFileDialog(Complete, userdata, window, filters.data(), count, initial);
            break;
        case SDL_FILEDIALOG_OPENFOLDER:
            SDL_ShowOpenFolderDialog(Complete, userdata, window, initial, false);
            break;
        default:
            Complete(userdata, nullptr, -1);
            break;
        }
    }

    void Poll(std::uint64_t generation)
    {
        if(!mResult || !mResult->ready.load(std::memory_order_acquire)) return;
        auto result = std::move(mResult);
        if(generation != mGeneration) return;
        mCallback(mReceiver, std::filesystem::path(result->path));
    }

  private:
    struct Result
    {
        std::string location;
        std::u8string path;
        std::atomic<bool> ready{false};
    };

    static void SDLCALL Complete(void *userdata, const char *const *files, int) noexcept
    {
        std::unique_ptr<skr::Arc<Result>> request(static_cast<skr::Arc<Result> *>(userdata));
        auto &result = **request;
        if(files && files[0])
        {
            try
            {
                const std::string_view source(files[0]);
                result.path.assign(source.begin(), source.end());
            }
            catch(const std::bad_alloc &)
            {
                // Deliver cancellation if the SDL path could not be copied.
            }
        }
        result.ready.store(true, std::memory_order_release);
    }

    skr::Arc<Result> mResult;
    std::uint64_t mGeneration = 0;
    Callback mCallback        = nullptr;
    void *mReceiver           = nullptr;
};

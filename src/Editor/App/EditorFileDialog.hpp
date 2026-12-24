#pragma once

#include <Freya/Platform/FileDialog.hpp>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

// fra::FileDialog plus the Editor's staleness rule: an answer that arrives after the project or
// catalog changed is dropped. Each layer polls on the editor thread.
class EditorFileDialog
{
  public:
    using Callback = void (*)(void *, const std::filesystem::path &);

    [[nodiscard]] bool Busy() const
    {
        return mDialog.Busy();
    }

    void Show(fra::FileDialogKind kind, const fra::Window *window,
              std::span<const fra::FileDialogFilter> filters, const std::string &location,
              std::uint64_t generation, Callback callback, void *receiver)
    {
        // mDialog is a member, so `this` outlives the lambda.
        mDialog.Show(kind, window, filters, location,
                     [this, generation, callback, receiver](const std::filesystem::path &path) {
                         if(generation == mGeneration)
                         {
                             callback(receiver, path);
                         }
                     });
    }

    void Poll(std::uint64_t generation)
    {
        mGeneration = generation;
        mDialog.Poll();
    }

  private:
    fra::FileDialog mDialog;
    std::uint64_t mGeneration = 0;
};

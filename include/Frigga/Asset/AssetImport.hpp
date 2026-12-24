#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <memory>

namespace FRIGGA_NAMESPACE
{
    /// One model or texture on its way into the AssetRegistry, split so the slow part can leave
    /// the main thread: AssetRegistry::BeginModelImport / BeginTextureImport and CommitImport run
    /// on the main thread, and Run on any thread in between. Run reads and converts the file
    /// without using the registry. An import dropped before the commit leaves nothing behind.
    class FRI_API AssetImport
    {
      public:
        AssetImport();
        ~AssetImport();
        AssetImport(AssetImport &&other) noexcept;
        AssetImport &operator=(AssetImport &&other) noexcept;
        AssetImport(const AssetImport &)            = delete;
        AssetImport &operator=(const AssetImport &) = delete;

        /// False when there is nothing to import: already loaded, missing file, or committed.
        [[nodiscard]] bool IsValid() const;

        void Run();

      private:
        friend class AssetRegistry;
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
} // namespace FRIGGA_NAMESPACE

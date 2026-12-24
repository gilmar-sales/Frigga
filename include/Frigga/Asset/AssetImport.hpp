#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <memory>

namespace FRIGGA_NAMESPACE
{
    /// One model or texture on its way into the AssetRegistry, split so the slow part can leave
    /// the main thread: AssetRegistry::BeginModelImport / BeginTextureImport and CommitImport run
    /// on the main thread, and Run on any thread in between. Run reads the file and uploads it to
    /// the GPU without using the registry; the commit only catalogs the result. Commit every
    /// import that has run: Freya cannot give back the geometry of a dropped model.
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

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ContentId.hpp"
#include "ImportedAssets.hpp"
#include "PlainIds.hpp"
#include "Result.hpp"
#include "RunicMeta.hpp"

// The import of a project's sources into its cache (IMP-1; the import rule is in ARCHITECTURE.md). A source with no
// .runicmeta gets one; an import whose stamp matches the cache's changes nothing. Plain functions on the caller's
// thread; every problem is a sentence naming the file.
namespace Runic::Importer {

// Where a new asset's ID comes from: random by default, fixed in tests.
using AssetIdSource = std::function<Core::AssetId()>;

struct ImportSpec {
    std::filesystem::path contentRoot; // the project's folder its sources' paths start from (the project's root)
    std::filesystem::path cacheFolder; // Build/Cache
    Content::ContentNamespace contentNamespace = Content::ContentNamespace::Game;
    AssetIdSource newAssetId; // empty: random
};

enum class ImportOutcome : std::uint8_t { Imported, Unchanged, Failed };

struct ImportedEntry {
    std::filesystem::path source;
    ImportOutcome outcome = ImportOutcome::Failed;
    Core::AssetId id;
    Content::ContentId name;
    AssetSourceKind kind = AssetSourceKind::Mesh;
    bool metaCreated = false; // the source had no .runicmeta
};

struct ImportReport {
    std::vector<ImportedEntry> entries; // in the order of their paths
    std::vector<std::string> problems;
    std::uint32_t imported = 0;
    std::uint32_t unchanged = 0;
    std::uint32_t failed = 0;
};

// .glb, .gltf, .png, .jpg and .jpeg, any case.
bool IsImportable(const std::filesystem::path &file) noexcept;
// The content name a source gets from its path under the root: Content/TestRegion/Test Region.glb ->
// <ns>:test_region/test_region (the first folder named Content dropped; words to snake case; other characters to _).
Core::Result<Content::ContentId> ContentNameFromPath(const std::filesystem::path &relative,
                                                     Content::ContentNamespace ns);

// One source (a path under the root).
ImportedEntry ImportFile(const std::filesystem::path &source, const ImportSpec &spec, ImportReport &report);
// Every importable file under folder (the root when empty), in path order.
ImportReport ImportFolder(const ImportSpec &spec, const std::filesystem::path &folder = {});

// The cache as the Cooker reads it: its files by AssetId and by content name.
class ImportCache {
  public:
    struct Entry {
        Core::AssetId id;
        Content::ContentId name;
        AssetSourceKind kind = AssetSourceKind::Mesh;
        std::filesystem::path file;
    };

    // Indexes the folder's cache files (reading each header and name); a broken file is a problem, not a failure.
    static Core::Result<ImportCache> Open(const std::filesystem::path &folder);
    const std::vector<Entry> &Entries() const noexcept { return m_Entries; }
    const std::vector<std::string> &Problems() const noexcept { return m_Problems; }
    const Entry *Find(Core::AssetId id) const noexcept;
    const Entry *Find(const Content::ContentId &name) const noexcept;
    Core::Result<ImportedAsset> LoadAsset(Core::AssetId id) const;
    Core::Result<ImportedTexture> LoadTexture(Core::AssetId id) const;

  private:
    std::vector<Entry> m_Entries;
    std::vector<std::string> m_Problems;
};

} // namespace Runic::Importer

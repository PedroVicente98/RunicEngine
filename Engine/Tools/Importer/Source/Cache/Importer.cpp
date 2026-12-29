// IMP-1: the import rule — a .runicmeta made once, a stamp per import, one cache file per asset written only when its
// stamp changed — the folder walk, and the cache's index. Images go through Godot's texture import steps
// (editor/import/resource_importer_texture.cpp: fix the alpha edges, make the mipmaps, compress for the platform).

#include "Importer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <system_error>
#include <utility>

#include "CacheFile.hpp"
#include "Gltf/GltfImport.hpp"
#include "ImageCompressors.hpp"
#include "ImageLoaders.hpp"

namespace Runic::Importer {

using Core::CompressMode;
using Core::CompressSource;
using Core::Image;
using Core::ImageFormat;

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kContentFolder = "Content";
constexpr std::array<std::string_view, 2> kMeshExtensions = {".glb", ".gltf"};
constexpr std::array<std::string_view, 3> kTextureExtensions = {".png", ".jpg", ".jpeg"};
constexpr std::string_view kTemporarySuffix = ".tmp";
constexpr char kWordSeparator = '_';
constexpr std::size_t kIdDigits = 16;

std::string Lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

template <std::size_t N> bool OneOf(const std::string &extension, const std::array<std::string_view, N> &names) {
    return std::find(names.begin(), names.end(), extension) != names.end();
}

std::optional<AssetSourceKind> KindOf(const fs::path &file) {
    const std::string extension = Lowercase(file.extension().string());
    if (OneOf(extension, kMeshExtensions)) {
        return AssetSourceKind::Mesh;
    }
    if (OneOf(extension, kTextureExtensions)) {
        return AssetSourceKind::Texture;
    }
    return std::nullopt;
}

// Words to snake case: "TestRegion", "Test Region" and "test-region" are all test_region.
std::string SnakeCase(std::string_view word) {
    std::string out;
    const auto separate = [&] {
        if (!out.empty() && out.back() != kWordSeparator) {
            out += kWordSeparator;
        }
    };
    for (std::size_t i = 0; i < word.size(); ++i) {
        const auto c = static_cast<unsigned char>(word[i]);
        if (std::isalnum(c) == 0 || c > 0x7f) {
            separate();
            continue;
        }
        if (std::isupper(c) != 0 && i > 0) {
            const auto previous = static_cast<unsigned char>(word[i - 1]);
            const bool nextLower = i + 1 < word.size() && std::islower(static_cast<unsigned char>(word[i + 1])) != 0;
            if (std::islower(previous) != 0 || std::isdigit(previous) != 0 ||
                (std::isupper(previous) != 0 && nextLower)) {
                separate();
            }
        }
        out += char(std::tolower(c));
    }
    while (!out.empty() && out.back() == kWordSeparator) {
        out.pop_back();
    }
    return out;
}

std::string HexId(Core::AssetId id) {
    char text[kIdDigits + 1];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(id.Value()));
    return text;
}

Core::AssetId RandomAssetId() {
    static std::mt19937_64 generator{std::random_device{}() ^ (std::uint64_t(std::random_device{}()) << 32)};
    std::uint64_t value = 0;
    while (value == 0) {
        value = generator();
    }
    return Core::AssetId(value);
}

Core::Result<std::vector<std::uint8_t>> ReadFile(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Core::Fail(file.generic_string() + ": cannot be read");
    }
    return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Written to a temporary name, then renamed over the file, so a reader never sees half of it.
Core::Result<void> WriteFileAtomically(const fs::path &file, std::span<const std::uint8_t> bytes) {
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    const fs::path temporary = file.string() + std::string(kTemporarySuffix);
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        if (!out) {
            return Core::Fail(file.generic_string() + ": cannot be written");
        }
    }
    fs::rename(temporary, file, error);
    if (error) {
        return Core::Fail(file.generic_string() + ": " + error.message());
    }
    return {};
}

std::span<const std::uint8_t> TextBytes(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()};
}

// The import's stamp: the format version, the source's bytes and the .runicmeta's text.
std::uint64_t StampOf(std::span<const std::uint8_t> source, std::string_view metaText) {
    const std::uint32_t version = Detail::kCacheFormatVersion;
    std::uint64_t hash = Detail::Fnv1a({reinterpret_cast<const std::uint8_t *>(&version), sizeof(version)});
    hash = Detail::Fnv1a(source, hash);
    return Detail::Fnv1a(TextBytes(metaText), hash);
}

std::string_view CacheExtension(AssetSourceKind kind) {
    return kind == AssetSourceKind::Mesh ? kImportedAssetExtension : kImportedTextureExtension;
}

// Godot's texture import, the steps IMP-1 keeps.
Core::Result<ImportedTexture> ImportTexture(const fs::path &file, const RunicMeta &meta, const std::string &source) {
    auto loaded = LoadImageFile(file);
    if (!loaded) {
        return Core::Fail(loaded.GetError().message);
    }
    Image image = std::move(loaded.Value());
    const TextureImportSettings &settings = meta.texture;
    if (settings.fixAlphaBorder && image.DetectAlpha() != Image::Alpha::None) {
        if (auto converted = image.Convert(ImageFormat::Rgba8); !converted) {
            return Core::Fail(converted.GetError().message);
        }
        image.FixAlphaEdges();
    }
    if (settings.mipmaps) {
        if (auto made = image.GenerateMipmaps(settings.normalMap); !made) {
            return Core::Fail(made.GetError().message);
        }
    }
    if (settings.compression == TextureCompression::GpuCompressed) {
        const bool desktop = settings.platform == TexturePlatform::Desktop;
        const CompressMode mode = desktop ? (settings.highQuality ? CompressMode::Bptc : CompressMode::S3tc)
                                          : (settings.highQuality ? CompressMode::Astc : CompressMode::Etc2);
        const CompressSource source = settings.normalMap ? CompressSource::Normal : CompressSource::Srgb;
        if (auto compressed = image.Compress(ImageCompressors(), mode, source); !compressed) {
            return Core::Fail(compressed.GetError().message);
        }
    }
    ImportedTexture texture;
    texture.id = meta.id;
    texture.name = meta.name;
    texture.source = source;
    texture.srgb = !settings.normalMap;
    texture.image = std::move(image);
    return texture;
}

} // namespace

bool IsImportable(const std::filesystem::path &file) noexcept {
    try {
        return KindOf(file).has_value() && !file.stem().empty();
    } catch (...) {
        return false;
    }
}

Core::Result<Content::ContentId> ContentNameFromPath(const std::filesystem::path &relative,
                                                     Content::ContentNamespace ns) {
    if (relative.extension().empty() || relative.stem().empty()) {
        return Core::Fail(relative.generic_string() + ": no file name to make a content name of");
    }
    std::vector<std::string> parts;
    bool droppedContent = false;
    for (const fs::path &part : relative.parent_path()) {
        if (!droppedContent && part == kContentFolder) {
            droppedContent = true;
            continue;
        }
        if (const std::string word = SnakeCase(part.string()); !word.empty()) {
            parts.push_back(word);
        }
    }
    parts.push_back(SnakeCase(relative.stem().string()));
    std::string text = std::string(Content::NamespaceText(ns)) + Content::kNamespaceSeparator;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        text += (i == 0 ? "" : std::string(1, Content::kNamePartSeparator)) + parts[i];
    }
    auto id = Content::ContentId::Parse(text);
    if (!id) {
        return Core::Fail(relative.generic_string() + ": " + id.GetError().message);
    }
    return id;
}

ImportedEntry ImportFile(const std::filesystem::path &source, const ImportSpec &spec, ImportReport &report) {
    ImportedEntry entry;
    entry.source = source;
    const std::string display = source.generic_string();
    const auto fail = [&](const std::string &message) {
        report.problems.push_back(display + ": " + message);
        entry.outcome = ImportOutcome::Failed;
        ++report.failed;
        return entry;
    };
    const std::optional<AssetSourceKind> kind = KindOf(source);
    if (!kind) {
        return fail("not a source the Importer reads");
    }
    const fs::path file = spec.contentRoot / source;
    const fs::path metaFile = file.string() + std::string(kRunicMetaExtension);

    // The .runicmeta: read, or made once with a new ID and the name from the path.
    std::string metaText;
    RunicMeta meta;
    if (fs::exists(metaFile)) {
        auto bytes = ReadFile(metaFile);
        if (!bytes) {
            return fail(bytes.GetError().message);
        }
        metaText.assign(bytes.Value().begin(), bytes.Value().end());
        auto read = ReadRunicMeta(metaText, metaFile.filename().string());
        if (!read) {
            return fail(read.GetError().message);
        }
        meta = read.Value();
        if (meta.kind != *kind) {
            return fail("its .runicmeta says " + std::string(AssetSourceKindName(meta.kind)) + ", the file is a " +
                        std::string(AssetSourceKindName(*kind)));
        }
    } else {
        auto name = ContentNameFromPath(source, spec.contentNamespace);
        if (!name) {
            return fail(name.GetError().message);
        }
        meta.id = spec.newAssetId ? spec.newAssetId() : RandomAssetId();
        meta.name = name.Value();
        meta.kind = *kind;
        metaText = WriteRunicMeta(meta);
        if (auto written = WriteFileAtomically(metaFile, TextBytes(metaText)); !written) {
            return fail(written.GetError().message);
        }
        entry.metaCreated = true;
    }
    entry.id = meta.id;
    entry.name = meta.name;
    entry.kind = meta.kind;

    // The stamp: equal to the cache file's, nothing is written.
    auto sourceBytes = ReadFile(file);
    if (!sourceBytes) {
        return fail(sourceBytes.GetError().message);
    }
    const std::uint64_t stamp = StampOf(sourceBytes.Value(), metaText);
    const fs::path cacheFile = spec.cacheFolder / (HexId(meta.id) + std::string(CacheExtension(meta.kind)));
    if (fs::exists(cacheFile)) {
        auto cached = ReadFile(cacheFile);
        if (cached) {
            if (auto cachedStamp = PeekImportStamp(cached.Value()); cachedStamp && cachedStamp.Value() == stamp) {
                entry.outcome = ImportOutcome::Unchanged;
                ++report.unchanged;
                return entry;
            }
        }
    }

    std::vector<std::uint8_t> bytes;
    if (meta.kind == AssetSourceKind::Mesh) {
        auto contents = Detail::ImportGltf(file, display, meta.mesh.collision);
        if (!contents) {
            entry.outcome = ImportOutcome::Failed;
            report.problems.push_back(contents.GetError().message);
            ++report.failed;
            return entry;
        }
        report.problems.insert(report.problems.end(), contents.Value().problems.begin(),
                               contents.Value().problems.end());
        ImportedAsset asset;
        asset.id = meta.id;
        asset.name = meta.name;
        asset.source = display;
        asset.surfaces = std::move(contents.Value().surfaces);
        asset.surfaceNodes = std::move(contents.Value().surfaceNodes);
        asset.shadowSurfaces = std::move(contents.Value().shadowSurfaces);
        asset.collisionMeshes = std::move(contents.Value().collisionMeshes);
        bytes = WriteImportedAsset(asset, stamp);
    } else {
        auto texture = ImportTexture(file, meta, display);
        if (!texture) {
            return fail(texture.GetError().message);
        }
        bytes = WriteImportedTexture(texture.Value(), stamp);
    }
    if (auto written = WriteFileAtomically(cacheFile, bytes); !written) {
        return fail(written.GetError().message);
    }
    entry.outcome = ImportOutcome::Imported;
    ++report.imported;
    return entry;
}

ImportReport ImportFolder(const ImportSpec &spec, const std::filesystem::path &folder) {
    ImportReport report;
    const fs::path start = folder.empty() ? spec.contentRoot : spec.contentRoot / folder;
    std::vector<fs::path> sources;
    std::error_code error;
    for (fs::recursive_directory_iterator it(start, error), end; !error && it != end; it.increment(error)) {
        if (it->is_regular_file() && IsImportable(it->path())) {
            sources.push_back(fs::relative(it->path(), spec.contentRoot));
        }
    }
    if (error) {
        report.problems.push_back(start.generic_string() + ": " + error.message());
    }
    std::sort(sources.begin(), sources.end());
    for (const fs::path &source : sources) {
        report.entries.push_back(ImportFile(source, spec, report));
    }
    return report;
}

Core::Result<ImportCache> ImportCache::Open(const std::filesystem::path &folder) {
    std::error_code error;
    if (!fs::is_directory(folder, error)) {
        return Core::Fail(folder.generic_string() + ": no cache folder");
    }
    ImportCache cache;
    std::vector<fs::path> files;
    for (const auto &file : fs::directory_iterator(folder, error)) {
        const std::string extension = file.path().extension().string();
        if (extension == kImportedAssetExtension || extension == kImportedTextureExtension) {
            files.push_back(file.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path &file : files) {
        const auto problem = [&](const std::string &message) {
            cache.m_Problems.push_back(file.filename().generic_string() + ": " + message);
        };
        auto bytes = ReadFile(file);
        if (!bytes) {
            problem(bytes.GetError().message);
            continue;
        }
        const std::string_view magic = Detail::MagicOf(bytes.Value());
        auto payload = Detail::UnwrapPayload(bytes.Value(), magic);
        if (!payload) {
            problem(payload.GetError().message);
            continue;
        }
        Detail::ByteReader in(payload.Value());
        const Core::AssetId id(in.Get<std::uint64_t>());
        auto name = Content::ContentId::Parse(in.GetString());
        if (!in.Ok() || !name) {
            problem("its name cannot be read");
            continue;
        }
        cache.m_Entries.push_back(
            {id, name.Value(), magic == Detail::kAssetMagic ? AssetSourceKind::Mesh : AssetSourceKind::Texture, file});
    }
    return cache;
}

const ImportCache::Entry *ImportCache::Find(Core::AssetId id) const noexcept {
    const auto found = std::find_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &e) { return e.id == id; });
    return found == m_Entries.end() ? nullptr : &*found;
}

const ImportCache::Entry *ImportCache::Find(const Content::ContentId &name) const noexcept {
    const auto found = std::find_if(m_Entries.begin(), m_Entries.end(), [&](const Entry &e) { return e.name == name; });
    return found == m_Entries.end() ? nullptr : &*found;
}

Core::Result<ImportedAsset> ImportCache::LoadAsset(Core::AssetId id) const {
    const Entry *entry = Find(id);
    if (entry == nullptr || entry->kind != AssetSourceKind::Mesh) {
        return Core::Fail("import cache: no mesh asset " + HexId(id));
    }
    auto bytes = ReadFile(entry->file);
    if (!bytes) {
        return Core::Fail(bytes.GetError().message);
    }
    return ReadImportedAsset(bytes.Value());
}

Core::Result<ImportedTexture> ImportCache::LoadTexture(Core::AssetId id) const {
    const Entry *entry = Find(id);
    if (entry == nullptr || entry->kind != AssetSourceKind::Texture) {
        return Core::Fail("import cache: no texture " + HexId(id));
    }
    auto bytes = ReadFile(entry->file);
    if (!bytes) {
        return Core::Fail(bytes.GetError().message);
    }
    return ReadImportedTexture(bytes.Value());
}

} // namespace Runic::Importer

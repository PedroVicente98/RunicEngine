// IMP-1: the cache's files — .runicimport (a mesh asset) and .runictexture — behind the header CacheFile.hpp describes.

#include "ImportedAssets.hpp"

#include <algorithm>
#include <string>
#include <utility>

#include "CacheFile.hpp"

namespace Runic::Importer {

namespace Detail {

namespace {

constexpr std::uint32_t kReservedZero = 0;

} // namespace

std::vector<std::uint8_t> WrapPayload(std::string_view magic, std::uint64_t stamp, std::vector<std::uint8_t> payload) {
    ByteWriter out;
    out.PutBytes({reinterpret_cast<const std::uint8_t *>(magic.data()), kMagicBytes});
    out.Put(kCacheFormatVersion);
    out.Put(kReservedZero);
    out.Put(stamp);
    out.Put(std::uint64_t(payload.size()));
    out.Put(Fnv1a(payload));
    out.PutBytes(payload);
    return std::move(out.Bytes());
}

std::string_view MagicOf(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kMagicBytes) {
        return {};
    }
    const std::string_view magic(reinterpret_cast<const char *>(bytes.data()), kMagicBytes);
    if (magic == kAssetMagic) {
        return kAssetMagic;
    }
    if (magic == kTextureMagic) {
        return kTextureMagic;
    }
    return {};
}

Core::Result<std::span<const std::uint8_t>> UnwrapPayload(std::span<const std::uint8_t> bytes, std::string_view magic,
                                                          std::uint64_t *stamp) {
    if (bytes.size() < kCacheHeaderBytes) {
        return Core::Fail("cache file: " + std::to_string(bytes.size()) + " bytes, shorter than its header");
    }
    const std::string_view found = MagicOf(bytes);
    if (found.empty()) {
        return Core::Fail("cache file: not a Runic import cache file");
    }
    if (!magic.empty() && found != magic) {
        return Core::Fail("cache file: a " + std::string(found) + " file, not " + std::string(magic));
    }
    ByteReader header(bytes.subspan(kMagicBytes, kCacheHeaderBytes - kMagicBytes));
    const auto version = header.Get<std::uint32_t>();
    (void)header.Get<std::uint32_t>();
    const auto fileStamp = header.Get<std::uint64_t>();
    const auto size = header.Get<std::uint64_t>();
    const auto checksum = header.Get<std::uint64_t>();
    if (version != kCacheFormatVersion) {
        return Core::Fail("cache file: format " + std::to_string(version) + ", not " +
                          std::to_string(kCacheFormatVersion));
    }
    if (size != bytes.size() - kCacheHeaderBytes) {
        return Core::Fail("cache file: the header says " + std::to_string(size) + " payload bytes; the file holds " +
                          std::to_string(bytes.size() - kCacheHeaderBytes));
    }
    const std::span<const std::uint8_t> payload = bytes.subspan(kCacheHeaderBytes);
    if (Fnv1a(payload) != checksum) {
        return Core::Fail("cache file: the payload fails its checksum");
    }
    if (stamp != nullptr) {
        *stamp = fileStamp;
    }
    return payload;
}

} // namespace Detail

namespace {

using Core::Image;
using Core::ImageFormat;
using Core::kImageFormatCount;
using Detail::ByteReader;
using Detail::ByteWriter;

void PutMesh(ByteWriter &out, const ImportedMesh &mesh) {
    out.PutArray(mesh.positions);
    out.PutArray(mesh.normals);
    out.PutArray(mesh.uvs);
    out.PutArray(mesh.indices);
    out.Put(std::uint32_t(mesh.lods.size()));
    for (const MeshLod &lod : mesh.lods) {
        out.Put(lod.distance);
        out.PutArray(lod.indices);
    }
}

ImportedMesh GetMesh(ByteReader &in) {
    ImportedMesh mesh;
    mesh.positions = in.GetArray<Math::Vec3>();
    mesh.normals = in.GetArray<Math::Vec3>();
    mesh.uvs = in.GetArray<Math::Vec2>();
    mesh.indices = in.GetArray<std::uint32_t>();
    const auto lods = in.Get<std::uint32_t>();
    for (std::uint32_t i = 0; i < lods && in.Ok(); ++i) {
        MeshLod lod;
        lod.distance = in.Get<float>();
        lod.indices = in.GetArray<std::uint32_t>();
        mesh.lods.push_back(std::move(lod));
    }
    return mesh;
}

void PutIdentity(ByteWriter &out, Core::AssetId id, const Content::ContentId &name, std::string_view source) {
    out.Put(id.Value());
    out.PutString(name.Text());
    out.PutString(source);
}

// The ID, name and source; the name parsed again so a broken file cannot hold a wrong one.
Core::Result<void> GetIdentity(ByteReader &in, Core::AssetId &id, Content::ContentId &name, std::string &source) {
    id = Core::AssetId(in.Get<std::uint64_t>());
    const std::string text = in.GetString();
    source = in.GetString();
    if (!in.Ok()) {
        return Core::Fail("cache file: the payload ends early");
    }
    auto parsed = Content::ContentId::Parse(text);
    if (!parsed) {
        return Core::Fail("cache file: " + parsed.GetError().message);
    }
    name = parsed.Value();
    return {};
}

// A mesh's indices, its LODs' included, must name its vertices; normals and uvs are per vertex or none.
bool MeshFits(const ImportedMesh &mesh) {
    const std::size_t vertices = mesh.positions.size();
    if ((!mesh.normals.empty() && mesh.normals.size() != vertices) ||
        (!mesh.uvs.empty() && mesh.uvs.size() != vertices)) {
        return false;
    }
    const auto inside = [&](const std::vector<std::uint32_t> &indices) {
        return std::all_of(indices.begin(), indices.end(), [&](std::uint32_t index) { return index < vertices; });
    };
    return inside(mesh.indices) &&
           std::all_of(mesh.lods.begin(), mesh.lods.end(), [&](const MeshLod &lod) { return inside(lod.indices); });
}

constexpr std::uint8_t kCollisionKindCount = 3;

} // namespace

std::vector<std::uint8_t> WriteImportedAsset(const ImportedAsset &asset, std::uint64_t stamp) {
    ByteWriter out;
    PutIdentity(out, asset.id, asset.name, asset.source);
    out.Put(std::uint32_t(asset.surfaces.size()));
    for (std::size_t i = 0; i < asset.surfaces.size(); ++i) {
        out.PutString(i < asset.surfaceNodes.size() ? std::string_view(asset.surfaceNodes[i]) : std::string_view());
        PutMesh(out, asset.surfaces[i]);
    }
    out.Put(std::uint32_t(asset.shadowSurfaces.size()));
    for (const ImportedMesh &shadow : asset.shadowSurfaces) {
        PutMesh(out, shadow);
    }
    out.Put(std::uint32_t(asset.collisionMeshes.size()));
    for (const ImportedCollisionMesh &collision : asset.collisionMeshes) {
        out.PutString(collision.node);
        out.Put(std::uint8_t(collision.kind));
        PutMesh(out, collision.mesh);
    }
    return Detail::WrapPayload(Detail::kAssetMagic, stamp, std::move(out.Bytes()));
}

Core::Result<ImportedAsset> ReadImportedAsset(std::span<const std::uint8_t> bytes) {
    auto payload = Detail::UnwrapPayload(bytes, Detail::kAssetMagic);
    if (!payload) {
        return Core::Fail(payload.GetError().message);
    }
    ByteReader in(payload.Value());
    ImportedAsset asset;
    if (auto identity = GetIdentity(in, asset.id, asset.name, asset.source); !identity) {
        return Core::Fail(identity.GetError().message);
    }
    const auto surfaces = in.Get<std::uint32_t>();
    for (std::uint32_t i = 0; i < surfaces && in.Ok(); ++i) {
        asset.surfaceNodes.push_back(in.GetString());
        asset.surfaces.push_back(GetMesh(in));
    }
    const auto shadows = in.Get<std::uint32_t>();
    for (std::uint32_t i = 0; i < shadows && in.Ok(); ++i) {
        asset.shadowSurfaces.push_back(GetMesh(in));
    }
    const auto collisions = in.Get<std::uint32_t>();
    for (std::uint32_t i = 0; i < collisions && in.Ok(); ++i) {
        ImportedCollisionMesh collision;
        collision.node = in.GetString();
        const auto kind = in.Get<std::uint8_t>();
        if (kind >= kCollisionKindCount) {
            return Core::Fail("cache file: collision kind " + std::to_string(kind) + " is not one");
        }
        collision.kind = CollisionMeshKind(kind);
        collision.mesh = GetMesh(in);
        asset.collisionMeshes.push_back(std::move(collision));
    }
    if (!in.Ok() || !in.AtEnd()) {
        return Core::Fail("cache file: the payload does not match its layout");
    }
    for (const ImportedMesh &mesh : asset.surfaces) {
        if (!MeshFits(mesh)) {
            return Core::Fail("cache file: a surface's indices or attributes do not fit its vertices");
        }
    }
    if (!asset.shadowSurfaces.empty() && asset.shadowSurfaces.size() != asset.surfaces.size()) {
        return Core::Fail("cache file: the shadow surfaces do not match the surfaces");
    }
    for (const ImportedMesh &mesh : asset.shadowSurfaces) {
        if (!MeshFits(mesh)) {
            return Core::Fail("cache file: a shadow surface's indices do not fit its vertices");
        }
    }
    for (const ImportedCollisionMesh &collision : asset.collisionMeshes) {
        if (!MeshFits(collision.mesh)) {
            return Core::Fail("cache file: collision '" + collision.node + "' has indices past its vertices");
        }
    }
    return asset;
}

std::vector<std::uint8_t> WriteImportedTexture(const ImportedTexture &texture, std::uint64_t stamp) {
    ByteWriter out;
    PutIdentity(out, texture.id, texture.name, texture.source);
    out.Put(std::uint8_t(texture.srgb));
    out.Put(texture.image.Width());
    out.Put(texture.image.Height());
    out.Put(std::uint8_t(texture.image.HasMipmaps()));
    out.Put(std::uint8_t(texture.image.Format()));
    out.Put(std::uint64_t(texture.image.Pixels().size()));
    out.PutBytes(texture.image.Pixels());
    return Detail::WrapPayload(Detail::kTextureMagic, stamp, std::move(out.Bytes()));
}

Core::Result<ImportedTexture> ReadImportedTexture(std::span<const std::uint8_t> bytes) {
    auto payload = Detail::UnwrapPayload(bytes, Detail::kTextureMagic);
    if (!payload) {
        return Core::Fail(payload.GetError().message);
    }
    ByteReader in(payload.Value());
    ImportedTexture texture;
    if (auto identity = GetIdentity(in, texture.id, texture.name, texture.source); !identity) {
        return Core::Fail(identity.GetError().message);
    }
    texture.srgb = in.Get<std::uint8_t>() != 0;
    const auto width = in.Get<std::uint32_t>();
    const auto height = in.Get<std::uint32_t>();
    const bool mipmaps = in.Get<std::uint8_t>() != 0;
    const auto format = in.Get<std::uint8_t>();
    const auto size = in.Get<std::uint64_t>();
    std::vector<std::uint8_t> pixels = in.GetBytes(std::size_t(size));
    if (!in.Ok() || !in.AtEnd() || format >= kImageFormatCount) {
        return Core::Fail("cache file: the payload does not match its layout");
    }
    auto image = Image::FromData(width, height, mipmaps, ImageFormat(format), std::move(pixels));
    if (!image) {
        return Core::Fail("cache file: " + image.GetError().message);
    }
    texture.image = std::move(image.Value());
    return texture;
}

Core::Result<std::uint64_t> PeekImportStamp(std::span<const std::uint8_t> bytes) {
    std::uint64_t stamp = 0;
    if (auto payload = Detail::UnwrapPayload(bytes, {}, &stamp); !payload) {
        return Core::Fail(payload.GetError().message);
    }
    return stamp;
}

} // namespace Runic::Importer

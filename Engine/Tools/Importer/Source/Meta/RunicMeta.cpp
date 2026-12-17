// IMP-1: the .runicmeta, read through yyjson and written as canonical text.

#include "RunicMeta.hpp"

#include <array>
#include <charconv>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>

#include <yyjson.h>

namespace Runic::Importer {

namespace {

constexpr std::string_view kVersionKey = "runicmeta";
constexpr std::string_view kIdKey = "id";
constexpr std::string_view kNameKey = "name";
constexpr std::string_view kKindKey = "kind";
constexpr std::string_view kMeshKey = "mesh";
constexpr std::string_view kTextureKey = "texture";
constexpr std::string_view kCollisionKey = "collision";
constexpr std::string_view kCompressionKey = "compression";
constexpr std::string_view kPlatformKey = "platform";
constexpr std::string_view kHighQualityKey = "high_quality";
constexpr std::string_view kMipmapsKey = "mipmaps";
constexpr std::string_view kNormalMapKey = "normal_map";
constexpr std::string_view kFixAlphaBorderKey = "fix_alpha_border";

constexpr std::array<std::string_view, 2> kKindNames = {"mesh", "texture"};
constexpr std::array<std::string_view, 4> kCollisionNames = {"none", "visual_mesh", "convex_hull", "simplified_mesh"};
constexpr std::array<std::string_view, 2> kCompressionNames = {"lossless", "gpu"};
constexpr std::array<std::string_view, 2> kPlatformNames = {"desktop", "mobile"};

// The ID: 16 lowercase hex digits.
constexpr std::size_t kIdDigits = 16;
constexpr int kHexBase = 16;
constexpr std::string_view kIndent = "  ";

template <std::size_t N> std::string Choices(const std::array<std::string_view, N> &names) {
    std::string text;
    for (std::size_t i = 0; i < N; ++i) {
        text += i == 0 ? "" : (i + 1 == N ? " or " : ", ");
        text += names[i];
    }
    return text;
}

// A reader that stops at the first fault, naming the file and the field.
class MetaReader {
  public:
    explicit MetaReader(std::string_view file) : m_File(file) {}

    std::string Fault(std::string_view field, std::string_view what) const {
        return (m_File.empty() ? std::string() : std::string(m_File) + ": ") + std::string(field) + ": " +
               std::string(what);
    }

    template <class Enum, std::size_t N>
    std::optional<std::string> Choice(yyjson_val *value, std::string_view field,
                                      const std::array<std::string_view, N> &names, Enum &out) const {
        if (!yyjson_is_str(value)) {
            return Fault(field, "is not a string");
        }
        const std::string_view text(yyjson_get_str(value), yyjson_get_len(value));
        for (std::size_t i = 0; i < N; ++i) {
            if (names[i] == text) {
                out = static_cast<Enum>(i);
                return std::nullopt;
            }
        }
        return Fault(field, "'" + std::string(text) + "' is not " + Choices(names));
    }

    std::optional<std::string> Flag(yyjson_val *value, std::string_view field, bool &out) const {
        if (!yyjson_is_bool(value)) {
            return Fault(field, "is not true or false");
        }
        out = yyjson_get_bool(value);
        return std::nullopt;
    }

    // Every key of an object, each through the handler; an unknown key is a fault.
    template <class Handler>
    std::optional<std::string> Fields(yyjson_val *object, std::string_view prefix, Handler handler) const {
        if (!yyjson_is_obj(object)) {
            return Fault(prefix.empty() ? "the file" : prefix, "is not an object");
        }
        yyjson_obj_iter iter = yyjson_obj_iter_with(object);
        while (yyjson_val *key = yyjson_obj_iter_next(&iter)) {
            const std::string_view name(yyjson_get_str(key), yyjson_get_len(key));
            const std::string field =
                prefix.empty() ? std::string(name) : std::string(prefix) + "." + std::string(name);
            std::optional<std::optional<std::string>> handled = handler(name, field, yyjson_obj_iter_get_val(key));
            if (!handled) {
                return Fault(field, "is not a field of a .runicmeta");
            }
            if (*handled) {
                return *handled;
            }
        }
        return std::nullopt;
    }

  private:
    std::string_view m_File;
};

std::string Quoted(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out + "\"";
}

std::string_view Boolean(bool value) { return value ? "true" : "false"; }

} // namespace

std::string_view AssetSourceKindName(AssetSourceKind kind) noexcept { return kKindNames[std::size_t(kind)]; }
std::string_view CollisionPresetName(CollisionPreset preset) noexcept { return kCollisionNames[std::size_t(preset)]; }

Core::Result<RunicMeta> ReadRunicMeta(std::string_view text, std::string_view file) {
    const MetaReader reader(file);
    yyjson_read_err error{};
    yyjson_doc *doc =
        yyjson_read_opts(const_cast<char *>(text.data()), text.size(), YYJSON_READ_NOFLAG, nullptr, &error);
    if (doc == nullptr) {
        return Core::Fail(reader.Fault("the file", std::string("is not JSON: ") + error.msg + " at byte " +
                                                       std::to_string(error.pos)));
    }
    RunicMeta meta;
    std::optional<std::uint32_t> version;
    bool hasId = false, hasName = false, hasKind = false;
    using Handled = std::optional<std::optional<std::string>>;
    const auto none = Handled(std::optional<std::string>());
    const std::optional<std::string> fault = reader.Fields(
        yyjson_doc_get_root(doc), {},
        [&](std::string_view key, const std::string &field, yyjson_val *value) -> Handled {
            if (key == kVersionKey) {
                if (!yyjson_is_uint(value) || yyjson_get_uint(value) != kRunicMetaVersion) {
                    return Handled(reader.Fault(field, "is not " + std::to_string(kRunicMetaVersion)));
                }
                version = kRunicMetaVersion;
                return none;
            }
            if (key == kIdKey) {
                const std::string_view hex = yyjson_is_str(value)
                                                 ? std::string_view(yyjson_get_str(value), yyjson_get_len(value))
                                                 : std::string_view();
                std::uint64_t id = 0;
                const auto [end, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), id, kHexBase);
                if (hex.size() != kIdDigits || ec != std::errc() || end != hex.data() + hex.size() || id == 0) {
                    return Handled(reader.Fault(field, "is not 16 hex digits naming an AssetId"));
                }
                meta.id = Core::AssetId(id);
                hasId = true;
                return none;
            }
            if (key == kNameKey) {
                if (!yyjson_is_str(value)) {
                    return Handled(reader.Fault(field, "is not a string"));
                }
                auto name = Content::ContentId::Parse(std::string_view(yyjson_get_str(value), yyjson_get_len(value)));
                if (!name) {
                    return Handled(reader.Fault(field, name.GetError().message));
                }
                meta.name = name.Value();
                hasName = true;
                return none;
            }
            if (key == kKindKey) {
                hasKind = true;
                return Handled(reader.Choice(value, field, kKindNames, meta.kind));
            }
            if (key == kMeshKey) {
                return Handled(reader.Fields(
                    value, field, [&](std::string_view k, const std::string &f, yyjson_val *v) -> Handled {
                        if (k == kCollisionKey) {
                            return Handled(reader.Choice(v, f, kCollisionNames, meta.mesh.collision));
                        }
                        return std::nullopt;
                    }));
            }
            if (key == kTextureKey) {
                TextureImportSettings &t = meta.texture;
                return Handled(reader.Fields(
                    value, field, [&](std::string_view k, const std::string &f, yyjson_val *v) -> Handled {
                        if (k == kCompressionKey) {
                            return Handled(reader.Choice(v, f, kCompressionNames, t.compression));
                        }
                        if (k == kPlatformKey) {
                            return Handled(reader.Choice(v, f, kPlatformNames, t.platform));
                        }
                        if (k == kHighQualityKey) {
                            return Handled(reader.Flag(v, f, t.highQuality));
                        }
                        if (k == kMipmapsKey) {
                            return Handled(reader.Flag(v, f, t.mipmaps));
                        }
                        if (k == kNormalMapKey) {
                            return Handled(reader.Flag(v, f, t.normalMap));
                        }
                        if (k == kFixAlphaBorderKey) {
                            return Handled(reader.Flag(v, f, t.fixAlphaBorder));
                        }
                        return std::nullopt;
                    }));
            }
            return std::nullopt;
        });
    yyjson_doc_free(doc);
    if (fault) {
        return Core::Fail(*fault);
    }
    if (!version) {
        return Core::Fail(reader.Fault(kVersionKey, "is missing"));
    }
    if (!hasId) {
        return Core::Fail(reader.Fault(kIdKey, "is missing"));
    }
    if (!hasName) {
        return Core::Fail(reader.Fault(kNameKey, "is missing"));
    }
    if (!hasKind) {
        return Core::Fail(reader.Fault(kKindKey, "is missing"));
    }
    return meta;
}

std::string WriteRunicMeta(const RunicMeta &meta) {
    char id[kIdDigits + 1];
    std::snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(meta.id.Value()));
    const std::string in1(kIndent);
    const std::string in2 = in1 + in1;
    const auto line = [](const std::string &indent, std::string_view key, const std::string &value, bool last) {
        return indent + Quoted(key) + ": " + value + (last ? "\n" : ",\n");
    };
    constexpr bool kLast = true;
    constexpr bool kMore = false;
    const TextureImportSettings &t = meta.texture;
    std::string text = "{\n";
    text += line(in1, kVersionKey, std::to_string(kRunicMetaVersion), kMore);
    text += line(in1, kIdKey, Quoted(id), kMore);
    text += line(in1, kNameKey, Quoted(meta.name.Text()), kMore);
    text += line(in1, kKindKey, Quoted(AssetSourceKindName(meta.kind)), kMore);
    text += in1 + Quoted(kMeshKey) + ": {\n";
    text += line(in2, kCollisionKey, Quoted(CollisionPresetName(meta.mesh.collision)), kLast);
    text += in1 + "},\n";
    text += in1 + Quoted(kTextureKey) + ": {\n";
    text += line(in2, kCompressionKey, Quoted(kCompressionNames[std::size_t(t.compression)]), kMore);
    text += line(in2, kPlatformKey, Quoted(kPlatformNames[std::size_t(t.platform)]), kMore);
    text += line(in2, kHighQualityKey, std::string(Boolean(t.highQuality)), kMore);
    text += line(in2, kMipmapsKey, std::string(Boolean(t.mipmaps)), kMore);
    text += line(in2, kNormalMapKey, std::string(Boolean(t.normalMap)), kMore);
    text += line(in2, kFixAlphaBorderKey, std::string(Boolean(t.fixAlphaBorder)), kLast);
    text += in1 + "}\n";
    text += "}\n";
    return text;
}

} // namespace Runic::Importer

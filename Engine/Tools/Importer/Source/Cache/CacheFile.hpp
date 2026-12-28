#pragma once

// IMP-1: the header both cache formats share, and the little-endian bytes they are made of.
//
// A cache file: an 8-byte magic ("RUNICIMP" a mesh asset, "RUNICTEX" a texture), the format version (u32), 4 zero
// bytes, the import's stamp (u64), the payload's size (u64) and its 64-bit FNV-1a checksum (u64); then the payload.
// Numbers are little-endian; strings a u32 length and their bytes; floats IEEE 754.

#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Math.hpp"
#include "Result.hpp"

namespace Runic::Importer::Detail {

static_assert(std::endian::native == std::endian::little, "the cache formats are written as the machine holds them");

inline constexpr std::string_view kAssetMagic = "RUNICIMP";
inline constexpr std::string_view kTextureMagic = "RUNICTEX";
inline constexpr std::size_t kMagicBytes = 8;
// The format of both files; part of every stamp, so a new format imports everything again. 2 (IMP-3): Godot 4.8's image
// code — two more image formats (ASTC 6x6), and compressors whose output differs from 4.7.2's. 3 (IMP-4): each mesh's
// LODs and the asset's shadow surfaces, and visual surfaces in Godot's vertex order.
inline constexpr std::uint32_t kCacheFormatVersion = 3;
inline constexpr std::size_t kCacheHeaderBytes = 40;

inline constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ull;
inline constexpr std::uint64_t kFnvPrime = 0x100000001b3ull;

// 64-bit FNV-1a, continued from a running hash.
inline std::uint64_t Fnv1a(std::span<const std::uint8_t> bytes, std::uint64_t hash = kFnvOffsetBasis) {
    for (const std::uint8_t byte : bytes) {
        hash = (hash ^ byte) * kFnvPrime;
    }
    return hash;
}

class ByteWriter {
  public:
    template <class T> void Put(T value) {
        const auto *p = reinterpret_cast<const std::uint8_t *>(&value);
        m_Bytes.insert(m_Bytes.end(), p, p + sizeof(T));
    }
    void PutBytes(std::span<const std::uint8_t> bytes) { m_Bytes.insert(m_Bytes.end(), bytes.begin(), bytes.end()); }
    void PutString(std::string_view text) {
        Put(std::uint32_t(text.size()));
        PutBytes({reinterpret_cast<const std::uint8_t *>(text.data()), text.size()});
    }
    template <class T> void PutArray(const std::vector<T> &values) {
        Put(std::uint32_t(values.size()));
        PutBytes({reinterpret_cast<const std::uint8_t *>(values.data()), values.size() * sizeof(T)});
    }
    std::vector<std::uint8_t> &Bytes() { return m_Bytes; }

  private:
    std::vector<std::uint8_t> m_Bytes;
};

// Reads until the first fault, after which every read fails and Ok() is false.
class ByteReader {
  public:
    explicit ByteReader(std::span<const std::uint8_t> bytes) : m_Bytes(bytes) {}
    template <class T> T Get() {
        T value{};
        if (Take(sizeof(T))) {
            std::memcpy(&value, m_Bytes.data() + m_At - sizeof(T), sizeof(T));
        }
        return value;
    }
    std::string GetString() {
        const auto size = Get<std::uint32_t>();
        if (!Take(size)) {
            return {};
        }
        return {reinterpret_cast<const char *>(m_Bytes.data() + m_At - size), size};
    }
    template <class T> std::vector<T> GetArray() {
        const auto count = Get<std::uint32_t>();
        std::vector<T> values;
        if (!Take(std::size_t(count) * sizeof(T))) {
            return values;
        }
        values.resize(count);
        std::memcpy(values.data(), m_Bytes.data() + m_At - count * sizeof(T), count * sizeof(T));
        return values;
    }
    std::vector<std::uint8_t> GetBytes(std::size_t count) {
        if (!Take(count)) {
            return {};
        }
        return {m_Bytes.begin() + std::ptrdiff_t(m_At - count), m_Bytes.begin() + std::ptrdiff_t(m_At)};
    }
    bool Ok() const noexcept { return m_Ok; }
    bool AtEnd() const noexcept { return m_At == m_Bytes.size(); }

  private:
    bool Take(std::size_t count) {
        if (!m_Ok || count > m_Bytes.size() - m_At) {
            m_Ok = false;
            return false;
        }
        m_At += count;
        return true;
    }
    std::span<const std::uint8_t> m_Bytes;
    std::size_t m_At = 0;
    bool m_Ok = true;
};

// A header and payload into a file's bytes.
std::vector<std::uint8_t> WrapPayload(std::string_view magic, std::uint64_t stamp, std::vector<std::uint8_t> payload);
// The payload, after checking the header (magic, version, size, checksum); the stamp is returned through it.
Core::Result<std::span<const std::uint8_t>> UnwrapPayload(std::span<const std::uint8_t> bytes, std::string_view magic,
                                                          std::uint64_t *stamp = nullptr);
// Which magic a file starts with: kAssetMagic, kTextureMagic, or empty.
std::string_view MagicOf(std::span<const std::uint8_t> bytes);

} // namespace Runic::Importer::Detail

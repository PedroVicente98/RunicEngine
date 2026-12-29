#pragma once

/**************************************************************************/
/*  crypto_core.h                                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/crypto/crypto_core.h, core/os/os.h (get_entropy), core/string/ustring.h (hex_encode_buffer and the hash texts and buffers); rewritten in Runic types.

// Godot's CryptoCore (D79): MD5, SHA-1 and SHA-256 hashing, AES in CBC, CFB and ECB, random bytes and base64, on Mbed
// TLS's PSA API (Mbed TLS 4.1.2, Godot 4.8's own copy and its "light" configuration, private to Core). Godot's Error
// codes are Results (a failure's message is Godot's text for the code: "Failed", "Invalid parameter", "Bug",
// "Unavailable"). Initialize runs once per process before any of it is used, as Godot's register_core_types does
// (Runic::Application's entry point calls it, D80; a test or tool that skips the entry point calls it itself), and
// Finalize undoes it.
//
// Beside it, what Godot's CryptoCore uses or offers through other classes: GetEntropy (Godot's OS::get_entropy, the
// operating system's random bytes) and the String helpers that hash a text (String::md5_text, sha1_text, sha256_text,
// their _buffer forms and hex_encode_buffer), as functions of the text's bytes.

#include "Result.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Core {

inline constexpr std::size_t kMd5HashSize = 16;
inline constexpr std::size_t kSha1HashSize = 20;
inline constexpr std::size_t kSha256HashSize = 32;
inline constexpr std::size_t kAesIvSize = 16; // an AES block: the CFB helpers' IV

class CryptoCore {
  private:
    static bool s_Initialized;

  public:
    static void Initialize();
    static void Finalize();

    class Md5Context {
      private:
        void *m_Ctx = nullptr;

      public:
        Md5Context();
        ~Md5Context();
        Md5Context(const Md5Context &) = delete;
        Md5Context &operator=(const Md5Context &) = delete;

        Result<void> Start();
        Result<void> Update(const std::uint8_t *src, std::size_t length);
        Result<void> Finish(unsigned char hash[kMd5HashSize]);
    };

    class Sha1Context {
      private:
        void *m_Ctx = nullptr;

      public:
        Sha1Context();
        ~Sha1Context();
        Sha1Context(const Sha1Context &) = delete;
        Sha1Context &operator=(const Sha1Context &) = delete;

        Result<void> Start();
        Result<void> Update(const std::uint8_t *src, std::size_t length);
        Result<void> Finish(unsigned char hash[kSha1HashSize]);
    };

    class Sha256Context {
      private:
        void *m_Ctx = nullptr;

      public:
        Sha256Context();
        ~Sha256Context();
        Sha256Context(const Sha256Context &) = delete;
        Sha256Context &operator=(const Sha256Context &) = delete;

        Result<void> Start();
        Result<void> Update(const std::uint8_t *src, std::size_t length);
        Result<void> Finish(unsigned char hash[kSha256HashSize]);
    };

    class AesContext {
      public:
        enum class Mode {
            NONE,
            ENCRYPT,
            DECRYPT,
        };
        enum class Cipher {
            NONE,
            CBC,
            CFB,
            ECB,
        };

      private:
        std::uint32_t m_KeyId = 0;
        std::uint32_t m_Alg = 0;
        void *m_Ctx = nullptr;

        void Reset();

      public:
        AesContext();
        ~AesContext();
        AesContext(const AesContext &) = delete;
        AesContext &operator=(const AesContext &) = delete;

        Result<void> Setup(Mode mode, Cipher cipher, const std::uint8_t *key, std::size_t keyLength,
                           const std::uint8_t *iv, std::size_t ivSize);
        Result<void> Update(const std::uint8_t *src, std::size_t srcSize, std::uint8_t *dst, std::size_t dstSize);
        Result<void> Finish(std::uint8_t *dst, std::size_t dstSize);
    };

    static Result<void> GenerateRandom(std::uint8_t *buffer, std::size_t bufferLength);

    static std::string B64EncodeStr(const std::uint8_t *src, std::size_t srcLength);
    static Result<void> B64Encode(std::uint8_t *dst, std::size_t dstLength, std::size_t *outLength,
                                  const std::uint8_t *src, std::size_t srcLength);
    static Result<void> B64Decode(std::uint8_t *dst, std::size_t dstLength, std::size_t *outLength,
                                  const std::uint8_t *src, std::size_t srcLength);

    static Result<void> Md5(const std::uint8_t *src, std::size_t srcLength, unsigned char hash[kMd5HashSize]);
    static Result<void> Sha1(const std::uint8_t *src, std::size_t srcLength, unsigned char hash[kSha1HashSize]);
    static Result<void> Sha256(const std::uint8_t *src, std::size_t srcLength, unsigned char hash[kSha256HashSize]);

    static Result<void> EncryptCfb(const std::uint8_t *src, std::uint8_t *dst, std::size_t length,
                                   const std::uint8_t *key, std::size_t keyLength, const std::uint8_t iv[kAesIvSize]);
    static Result<void> DecryptCfb(const std::uint8_t *src, std::uint8_t *dst, std::size_t length,
                                   const std::uint8_t *key, std::size_t keyLength, const std::uint8_t iv[kAesIvSize]);
};

// Godot's OS::get_entropy: cryptographically safe random bytes from the operating system.
Result<void> GetEntropy(std::uint8_t *buffer, int bytes);

// Godot's String::hex_encode_buffer: two lowercase hexadecimal digits per byte.
std::string HexEncodeBuffer(const std::uint8_t *buffer, int length);

// Godot's String::md5_text, sha1_text and sha256_text (the hash of the text's UTF-8 bytes, in hexadecimal) and their
// _buffer forms (the hash's bytes). Godot ignores a failed hash: so do these (TF-PSA-Crypto hashes before
// CryptoCore::Initialize too).
std::string Md5Text(std::string_view text);
std::string Sha1Text(std::string_view text);
std::string Sha256Text(std::string_view text);
std::vector<std::uint8_t> Md5Buffer(std::string_view text);
std::vector<std::uint8_t> Sha1Buffer(std::string_view text);
std::vector<std::uint8_t> Sha256Buffer(std::string_view text);

} // namespace Runic::Core

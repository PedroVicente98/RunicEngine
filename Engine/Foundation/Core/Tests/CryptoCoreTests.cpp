/**************************************************************************/
/*  test_hashing_context.cpp                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), tests/core/crypto/test_hashing_context.cpp, tests/core/crypto/test_aes_context.cpp, tests/core/string/test_string.cpp (hashes and hex_encode_buffer); rewritten in Runic types.
// Godot's crypto tests on CryptoCore itself (Godot runs them through HashingContext and AESContext, the script classes
// over CryptoCore): the same inputs and expected bytes. Runic adds published vectors (FIPS 180, RFC 4648, NIST SP
// 800-38A), the random sources and the not-initialized fallback.

#include "CryptoCore.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Core {
namespace {

std::vector<std::uint8_t> Bytes(std::string_view text) { return std::vector<std::uint8_t>(text.begin(), text.end()); }

// CryptoCore is initialized once per process, as Godot's register_core_types does; the suite stands in for it.
class CryptoCoreTest : public ::testing::Test {
  protected:
    static void SetUpTestSuite() { CryptoCore::Initialize(); }
    static void TearDownTestSuite() { CryptoCore::Finalize(); }
};

TEST_F(CryptoCoreTest, DefaultHashesOfNothing) {
    static const std::uint8_t md5Expected[] = {0xd4, 0x1d, 0x8c, 0xd9, 0x8f, 0x00, 0xb2, 0x04,
                                               0xe9, 0x80, 0x09, 0x98, 0xec, 0xf8, 0x42, 0x7e};
    static const std::uint8_t sha1Expected[] = {0xda, 0x39, 0xa3, 0xee, 0x5e, 0x6b, 0x4b, 0x0d, 0x32, 0x55,
                                                0xbf, 0xef, 0x95, 0x60, 0x18, 0x90, 0xaf, 0xd8, 0x07, 0x09};
    static const std::uint8_t sha256Expected[] = {0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4,
                                                  0xc8, 0x99, 0x6f, 0xb9, 0x24, 0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b,
                                                  0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55};

    CryptoCore::Md5Context md5;
    unsigned char md5Hash[kMd5HashSize];
    ASSERT_TRUE(md5.Start());
    ASSERT_TRUE(md5.Finish(md5Hash));
    EXPECT_EQ(std::memcmp(md5Hash, md5Expected, kMd5HashSize), 0);

    CryptoCore::Sha1Context sha1;
    unsigned char sha1Hash[kSha1HashSize];
    ASSERT_TRUE(sha1.Start());
    ASSERT_TRUE(sha1.Finish(sha1Hash));
    EXPECT_EQ(std::memcmp(sha1Hash, sha1Expected, kSha1HashSize), 0);

    CryptoCore::Sha256Context sha256;
    unsigned char sha256Hash[kSha256HashSize];
    ASSERT_TRUE(sha256.Start());
    ASSERT_TRUE(sha256.Finish(sha256Hash));
    EXPECT_EQ(std::memcmp(sha256Hash, sha256Expected, kSha256HashSize), 0);
}

TEST_F(CryptoCoreTest, MultipleUpdates) {
    const std::vector<std::uint8_t> parts[] = {Bytes("x"), Bytes("y"), Bytes("z")};
    static const std::uint8_t md5Expected[] = {0xd1, 0x6f, 0xb3, 0x6f, 0x09, 0x11, 0xf8, 0x78,
                                               0x99, 0x8c, 0x13, 0x61, 0x91, 0xaf, 0x70, 0x5e};
    static const std::uint8_t sha1Expected[] = {0x66, 0xb2, 0x74, 0x17, 0xd3, 0x7e, 0x02, 0x4c, 0x46, 0x52,
                                                0x6c, 0x2f, 0x6d, 0x35, 0x8a, 0x75, 0x4f, 0xc5, 0x52, 0xf3};
    static const std::uint8_t sha256Expected[] = {0x36, 0x08, 0xbc, 0xa1, 0xe4, 0x4e, 0xa6, 0xc4, 0xd2, 0x68, 0xeb,
                                                  0x6d, 0xb0, 0x22, 0x60, 0x26, 0x98, 0x92, 0xc0, 0xb4, 0x2b, 0x86,
                                                  0xbb, 0xf1, 0xe7, 0x7a, 0x6f, 0xa1, 0x6c, 0x3c, 0x92, 0x82};

    CryptoCore::Md5Context md5;
    unsigned char md5Hash[kMd5HashSize];
    ASSERT_TRUE(md5.Start());
    for (const auto &part : parts) {
        ASSERT_TRUE(md5.Update(part.data(), part.size()));
    }
    ASSERT_TRUE(md5.Finish(md5Hash));
    EXPECT_EQ(std::memcmp(md5Hash, md5Expected, kMd5HashSize), 0);

    CryptoCore::Sha1Context sha1;
    unsigned char sha1Hash[kSha1HashSize];
    ASSERT_TRUE(sha1.Start());
    for (const auto &part : parts) {
        ASSERT_TRUE(sha1.Update(part.data(), part.size()));
    }
    ASSERT_TRUE(sha1.Finish(sha1Hash));
    EXPECT_EQ(std::memcmp(sha1Hash, sha1Expected, kSha1HashSize), 0);

    CryptoCore::Sha256Context sha256;
    unsigned char sha256Hash[kSha256HashSize];
    ASSERT_TRUE(sha256.Start());
    for (const auto &part : parts) {
        ASSERT_TRUE(sha256.Update(part.data(), part.size()));
    }
    ASSERT_TRUE(sha256.Finish(sha256Hash));
    EXPECT_EQ(std::memcmp(sha256Hash, sha256Expected, kSha256HashSize), 0);

    // The one-call forms hash the whole input the same way.
    const std::vector<std::uint8_t> whole = Bytes("xyz");
    unsigned char once[kSha256HashSize];
    ASSERT_TRUE(CryptoCore::Md5(whole.data(), whole.size(), once));
    EXPECT_EQ(std::memcmp(once, md5Expected, kMd5HashSize), 0);
    ASSERT_TRUE(CryptoCore::Sha1(whole.data(), whole.size(), once));
    EXPECT_EQ(std::memcmp(once, sha1Expected, kSha1HashSize), 0);
    ASSERT_TRUE(CryptoCore::Sha256(whole.data(), whole.size(), once));
    EXPECT_EQ(std::memcmp(once, sha256Expected, kSha256HashSize), 0);
}

TEST_F(CryptoCoreTest, HashTextsAndBuffers) {
    // Godot's [String] SHA1/SHA256/MD5 test.
    const std::string s = "Godot";
    static const std::uint8_t sha1Buf[20] = {0xA1, 0xE9, 0x1F, 0x39, 0xB9, 0xFC, 0xE6, 0xA9, 0x99, 0x8B,
                                             0x14, 0xBD, 0xBE, 0x2A, 0xA2, 0xB3, 0x9D, 0xC2, 0xD2, 0x01};
    static const std::uint8_t sha256Buf[32] = {0x2A, 0x02, 0xB2, 0x44, 0x3F, 0x79, 0x85, 0xD8, 0x9D, 0x09, 0x00,
                                               0x10, 0x86, 0xAE, 0x3D, 0xCF, 0xA6, 0xEB, 0x0F, 0x55, 0xC6, 0xEF,
                                               0x17, 0x07, 0x15, 0xD4, 0x23, 0x28, 0xE1, 0x6E, 0x6C, 0xB8};
    static const std::uint8_t md5Buf[16] = {0x4A, 0x33, 0x6D, 0x08, 0x7A, 0xEB, 0x03, 0x90,
                                            0xDA, 0x10, 0xEE, 0x2E, 0xA7, 0xCB, 0x87, 0xF8};

    std::vector<std::uint8_t> buf = Sha1Buffer(s);
    ASSERT_EQ(buf.size(), 20u);
    EXPECT_EQ(std::memcmp(sha1Buf, buf.data(), 20), 0);
    EXPECT_EQ(Sha1Text(s), "a1e91f39b9fce6a9998b14bdbe2aa2b39dc2d201");

    buf = Sha256Buffer(s);
    ASSERT_EQ(buf.size(), 32u);
    EXPECT_EQ(std::memcmp(sha256Buf, buf.data(), 32), 0);
    EXPECT_EQ(Sha256Text(s), "2a02b2443f7985d89d09001086ae3dcfa6eb0f55c6ef170715d42328e16e6cb8");

    buf = Md5Buffer(s);
    ASSERT_EQ(buf.size(), 16u);
    EXPECT_EQ(std::memcmp(md5Buf, buf.data(), 16), 0);
    EXPECT_EQ(Md5Text(s), "4a336d087aeb0390da10ee2ea7cb87f8");

    // FIPS 180-2's "abc" vectors.
    EXPECT_EQ(Sha1Text("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
    EXPECT_EQ(Sha256Text("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_F(CryptoCoreTest, HexEncodeBuffer) {
    static const std::uint8_t u8str[] = {0x45, 0xE3, 0x81, 0x8A, 0x8F, 0xE3};
    EXPECT_EQ(HexEncodeBuffer(u8str, 6), "45e3818a8fe3");
    EXPECT_EQ(HexEncodeBuffer(u8str, 0), "");
}

TEST_F(CryptoCoreTest, AesEcbKnownAnswers) {
    const std::vector<std::uint8_t> data = Bytes("My secret text!!My secret text!!");
    std::vector<std::uint8_t> enc(data.size());

    CryptoCore::AesContext ctx;
    std::vector<std::uint8_t> key = Bytes("My secret key!!!");
    ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::ECB, key.data(),
                          key.size(), nullptr, 0));
    ASSERT_TRUE(ctx.Update(data.data(), data.size(), enc.data(), enc.size()));
    EXPECT_EQ(enc, (std::vector<std::uint8_t>{103, 81, 126, 234, 18, 0, 206, 76, 28, 20, 158, 138, 208, 20, 117, 53,
                                              103, 81, 126, 234, 18, 0, 206, 76, 28, 20, 158, 138, 208, 20, 117, 53}));
    ASSERT_TRUE(ctx.Finish(nullptr, 0));

    key = Bytes("My secret key!!!My secret key!!!");
    ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::ECB, key.data(),
                          key.size(), nullptr, 0));
    ASSERT_TRUE(ctx.Update(data.data(), data.size(), enc.data(), enc.size()));
    EXPECT_EQ(enc, (std::vector<std::uint8_t>{154, 26, 109, 2, 146, 25, 9, 217, 179, 234, 4, 129, 2, 148, 181, 80,
                                              154, 26, 109, 2, 146, 25, 9, 217, 179, 234, 4, 129, 2, 148, 181, 80}));
    ASSERT_TRUE(ctx.Finish(nullptr, 0));
}

TEST_F(CryptoCoreTest, AesCbcKnownAnswers) {
    const std::vector<std::uint8_t> data = Bytes("My secret text!!My secret text!!");
    const std::vector<std::uint8_t> iv = Bytes("My secret iv!!!!");
    std::vector<std::uint8_t> enc(data.size());

    CryptoCore::AesContext ctx;
    std::vector<std::uint8_t> key = Bytes("My secret key!!!");
    ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::CBC, key.data(),
                          key.size(), iv.data(), iv.size()));
    ASSERT_TRUE(ctx.Update(data.data(), data.size(), enc.data(), enc.size()));
    EXPECT_EQ(enc,
              (std::vector<std::uint8_t>{5,   69, 219, 146, 167, 176, 184, 99, 29,  246, 79, 191, 234, 6,   46, 39,
                                         157, 47, 126, 102, 152, 34,  50,  4,  137, 167, 31, 110, 63,  141, 84, 145}));
    ASSERT_TRUE(ctx.Finish(nullptr, 0));

    key = Bytes("My secret key!!!My secret key!!!");
    ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::CBC, key.data(),
                          key.size(), iv.data(), iv.size()));
    ASSERT_TRUE(ctx.Update(data.data(), data.size(), enc.data(), enc.size()));
    EXPECT_EQ(enc,
              (std::vector<std::uint8_t>{166, 176, 138, 196, 78, 18,  148, 120, 139, 21, 172, 33,  92,  181, 5,   239,
                                         175, 111, 229, 214, 22, 186, 129, 95,  223, 46, 192, 103, 141, 105, 183, 91}));
    ASSERT_TRUE(ctx.Finish(nullptr, 0));
}

TEST_F(CryptoCoreTest, AesRoundTrips) {
    std::vector<std::uint8_t> data(64);
    for (std::size_t i = 0; i < data.size(); i++) {
        data[i] = static_cast<std::uint8_t>(i);
    }
    const std::vector<std::uint8_t> iv(16);
    for (const CryptoCore::AesContext::Cipher cipher :
         {CryptoCore::AesContext::Cipher::ECB, CryptoCore::AesContext::Cipher::CBC}) {
        const bool usesIv = cipher == CryptoCore::AesContext::Cipher::CBC;
        for (const std::size_t keySize : {std::size_t(16), std::size_t(32)}) {
            const std::vector<std::uint8_t> key(keySize);
            CryptoCore::AesContext ctx;
            std::vector<std::uint8_t> enc(data.size());
            ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, cipher, key.data(), key.size(),
                                  usesIv ? iv.data() : nullptr, usesIv ? iv.size() : 0));
            ASSERT_TRUE(ctx.Update(data.data(), 16, enc.data(), 16));
            ASSERT_TRUE(ctx.Update(data.data() + 16, 48, enc.data() + 16, 48));
            ASSERT_TRUE(ctx.Finish(nullptr, 0));
            EXPECT_NE(enc, data);

            std::vector<std::uint8_t> dec(data.size());
            ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::DECRYPT, cipher, key.data(), key.size(),
                                  usesIv ? iv.data() : nullptr, usesIv ? iv.size() : 0));
            ASSERT_TRUE(ctx.Update(enc.data(), 16, dec.data(), 16));
            ASSERT_TRUE(ctx.Update(enc.data() + 16, 48, dec.data() + 16, 48));
            ASSERT_TRUE(ctx.Finish(nullptr, 0));
            EXPECT_EQ(dec, data);
        }
    }
}

TEST_F(CryptoCoreTest, AesRejectsBadKeysAndModes) {
    CryptoCore::AesContext ctx;
    for (const std::size_t keySize : {std::size_t(0), std::size_t(15), std::size_t(17), std::size_t(33)}) {
        const std::vector<std::uint8_t> key(keySize);
        EXPECT_FALSE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::ECB, key.data(),
                               key.size(), nullptr, 0));
    }
    const std::vector<std::uint8_t> key(16);
    const Result<void> none = ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::NONE,
                                        key.data(), 16, nullptr, 0);
    ASSERT_FALSE(none);
    EXPECT_EQ(none.GetError().message, "Invalid parameter");
    // Mode NONE only resets the context.
    EXPECT_TRUE(
        ctx.Setup(CryptoCore::AesContext::Mode::NONE, CryptoCore::AesContext::Cipher::ECB, key.data(), 16, nullptr, 0));
    // A block cipher mode takes whole blocks only.
    ASSERT_TRUE(ctx.Setup(CryptoCore::AesContext::Mode::ENCRYPT, CryptoCore::AesContext::Cipher::ECB, key.data(), 16,
                          nullptr, 0));
    std::uint8_t partial[17] = {};
    std::uint8_t out[17] = {};
    EXPECT_FALSE(ctx.Update(partial, 17, out, 17));
}

TEST_F(CryptoCoreTest, CfbMatchesNistVector) {
    // NIST SP 800-38A, F.3.13 (CFB128-AES128.Encrypt), first block.
    const std::array<std::uint8_t, 16> key = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                              0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
    const std::array<std::uint8_t, 16> iv = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                             0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const std::array<std::uint8_t, 16> plain = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
                                                0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a};
    const std::array<std::uint8_t, 16> cipher = {0x3b, 0x3f, 0xd9, 0x2e, 0xb7, 0x2d, 0xad, 0x20,
                                                 0x33, 0x34, 0x49, 0xf8, 0xe8, 0x3c, 0xfb, 0x4a};
    std::array<std::uint8_t, 16> out = {};
    ASSERT_TRUE(CryptoCore::EncryptCfb(plain.data(), out.data(), out.size(), key.data(), key.size(), iv.data()));
    EXPECT_EQ(out, cipher);
    std::array<std::uint8_t, 16> back = {};
    ASSERT_TRUE(CryptoCore::DecryptCfb(out.data(), back.data(), back.size(), key.data(), key.size(), iv.data()));
    EXPECT_EQ(back, plain);
}

TEST_F(CryptoCoreTest, Base64MatchesRfc4648) {
    const std::pair<std::string_view, std::string_view> vectors[] = {{"", ""},
                                                                     {"f", "Zg=="},
                                                                     {"fo", "Zm8="},
                                                                     {"foo", "Zm9v"},
                                                                     {"foob", "Zm9vYg=="},
                                                                     {"fooba", "Zm9vYmE="},
                                                                     {"foobar", "Zm9vYmFy"}};
    for (const auto &[plain, encoded] : vectors) {
        const std::vector<std::uint8_t> bytes = Bytes(plain);
        EXPECT_EQ(CryptoCore::B64EncodeStr(bytes.data(), bytes.size()), encoded);
        std::vector<std::uint8_t> decoded(plain.size() + 1);
        std::size_t length = 0;
        ASSERT_TRUE(CryptoCore::B64Decode(decoded.data(), decoded.size(), &length,
                                          reinterpret_cast<const std::uint8_t *>(encoded.data()), encoded.size()));
        decoded.resize(length);
        EXPECT_EQ(decoded, bytes);
    }
    // A buffer too small for the text fails.
    std::uint8_t small[2];
    std::size_t length = 0;
    const std::vector<std::uint8_t> bytes = Bytes("foobar");
    EXPECT_FALSE(CryptoCore::B64Encode(small, sizeof(small), &length, bytes.data(), bytes.size()));
}

TEST_F(CryptoCoreTest, RandomBytes) {
    std::array<std::uint8_t, 32> a = {};
    std::array<std::uint8_t, 32> b = {};
    ASSERT_TRUE(CryptoCore::GenerateRandom(a.data(), a.size()));
    ASSERT_TRUE(CryptoCore::GenerateRandom(b.data(), b.size()));
    EXPECT_NE(a, b);

    // More than getentropy gives in one call.
    std::vector<std::uint8_t> entropy(1000);
    ASSERT_TRUE(GetEntropy(entropy.data(), static_cast<int>(entropy.size())));
    EXPECT_FALSE(std::all_of(entropy.begin(), entropy.end(), [](std::uint8_t byte) { return byte == 0; }));
}

TEST_F(CryptoCoreTest, RandomFallsBackToEntropyWhenNotInitialized) {
    CryptoCore::Finalize();
    std::array<std::uint8_t, 32> bytes = {};
    EXPECT_TRUE(CryptoCore::GenerateRandom(bytes.data(), bytes.size()));
    EXPECT_FALSE(std::all_of(bytes.begin(), bytes.end(), [](std::uint8_t byte) { return byte == 0; }));
    // TF-PSA-Crypto's hashes need no initialization: the texts are right either way.
    EXPECT_EQ(Sha1Text("Godot"), "a1e91f39b9fce6a9998b14bdbe2aa2b39dc2d201");
    CryptoCore::Initialize();
    EXPECT_EQ(Sha1Text("Godot"), "a1e91f39b9fce6a9998b14bdbe2aa2b39dc2d201");
}

} // namespace
} // namespace Runic::Core

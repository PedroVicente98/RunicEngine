/**************************************************************************/
/*  crypto_core.cpp                                                       */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/crypto/crypto_core.cpp, core/string/ustring.cpp (hex_encode_buffer and the hash texts and buffers); rewritten in Runic types.
#include "CryptoCore.hpp"

#include "Log.hpp"

#include <cstdlib>
#include <string_view>

#include <mbedtls/base64.h>
#include <psa/crypto.h>

namespace Runic::Core {

namespace {

// Godot's Error codes CryptoCore returns, with Godot's text (core/error/error_list.cpp).
Error ErrFailed() { return Fail("Failed"); }
Error ErrBug() { return Fail("Bug"); }
Error ErrInvalidParameter() { return Fail("Invalid parameter"); }

// Godot's ERR_FAIL_* and ERR_PRINT text.
void PrintCryptoError(const char *function, std::string_view error, std::string_view message = {}) {
    RUNIC_LOG_ERROR("RUNIC: crypto: {} (at {})", message.empty() ? error : message, function);
}

// psa_crypto's own success code is 0: Godot tests the returned int for "not zero".
constexpr int kPsaSucceeded = 0;
// base64: four characters for every three bytes, one more group for the rest, and the terminating zero.
constexpr std::size_t kB64InputGroup = 3;
constexpr std::size_t kB64OutputGroup = 4;
constexpr std::size_t kB64Terminator = 1;
constexpr int kBitsPerByteShift = 3; // key length in bytes << 3: in bits

} // namespace

// MD5
CryptoCore::Md5Context::Md5Context() { m_Ctx = std::calloc(1, sizeof(psa_hash_operation_t)); }

CryptoCore::Md5Context::~Md5Context() {
    psa_hash_abort(static_cast<psa_hash_operation_t *>(m_Ctx));
    std::free(m_Ctx);
}

Result<void> CryptoCore::Md5Context::Start() {
    const int ret = psa_hash_setup(static_cast<psa_hash_operation_t *>(m_Ctx), PSA_ALG_MD5);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Md5Context::Update(const std::uint8_t *src, std::size_t length) {
    const int ret = psa_hash_update(static_cast<psa_hash_operation_t *>(m_Ctx), src, length);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Md5Context::Finish(unsigned char hash[kMd5HashSize]) {
    std::size_t size = 0;
    const int ret = psa_hash_finish(static_cast<psa_hash_operation_t *>(m_Ctx), hash, kMd5HashSize, &size);
    if (ret != kPsaSucceeded) {
        psa_hash_abort(static_cast<psa_hash_operation_t *>(m_Ctx));
        return ErrFailed();
    }
    if (size != kMd5HashSize) {
        PrintCryptoError(__func__, "Condition \"size != 16\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    return {};
}

// SHA1
CryptoCore::Sha1Context::Sha1Context() { m_Ctx = std::calloc(1, sizeof(psa_hash_operation_t)); }

CryptoCore::Sha1Context::~Sha1Context() {
    psa_hash_abort(static_cast<psa_hash_operation_t *>(m_Ctx));
    std::free(m_Ctx);
}

Result<void> CryptoCore::Sha1Context::Start() {
    const int ret = psa_hash_setup(static_cast<psa_hash_operation_t *>(m_Ctx), PSA_ALG_SHA_1);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Sha1Context::Update(const std::uint8_t *src, std::size_t length) {
    const int ret = psa_hash_update(static_cast<psa_hash_operation_t *>(m_Ctx), src, length);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Sha1Context::Finish(unsigned char hash[kSha1HashSize]) {
    std::size_t size = 0;
    const int ret = psa_hash_finish(static_cast<psa_hash_operation_t *>(m_Ctx), hash, kSha1HashSize, &size);
    if (ret != kPsaSucceeded) {
        psa_hash_abort(static_cast<psa_hash_operation_t *>(m_Ctx));
        return ErrFailed();
    }
    if (size != kSha1HashSize) {
        PrintCryptoError(__func__, "Condition \"size != 20\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    return {};
}

// SHA256
CryptoCore::Sha256Context::Sha256Context() { m_Ctx = std::calloc(1, sizeof(psa_hash_operation_t)); }

CryptoCore::Sha256Context::~Sha256Context() {
    psa_hash_abort(static_cast<psa_hash_operation_t *>(m_Ctx));
    std::free(m_Ctx);
}

Result<void> CryptoCore::Sha256Context::Start() {
    const int ret = psa_hash_setup(static_cast<psa_hash_operation_t *>(m_Ctx), PSA_ALG_SHA_256);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Sha256Context::Update(const std::uint8_t *src, std::size_t length) {
    const int ret = psa_hash_update(static_cast<psa_hash_operation_t *>(m_Ctx), src, length);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Sha256Context::Finish(unsigned char hash[kSha256HashSize]) {
    std::size_t size = 0;
    const int ret = psa_hash_finish(static_cast<psa_hash_operation_t *>(m_Ctx), hash, kSha256HashSize, &size);
    if (ret != kPsaSucceeded) {
        psa_hash_abort(static_cast<psa_hash_operation_t *>(m_Ctx));
        return ErrFailed();
    }
    if (size != kSha256HashSize) {
        PrintCryptoError(__func__, "Condition \"size != 32\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    return {};
}

// AES256
CryptoCore::AesContext::AesContext() { m_Ctx = std::calloc(1, sizeof(psa_cipher_operation_t)); }

CryptoCore::AesContext::~AesContext() {
    psa_cipher_abort(static_cast<psa_cipher_operation_t *>(m_Ctx));
    psa_destroy_key(m_KeyId);
    std::free(m_Ctx);
}

void CryptoCore::AesContext::Reset() {
    psa_cipher_abort(static_cast<psa_cipher_operation_t *>(m_Ctx));
    psa_destroy_key(m_KeyId);
    m_KeyId = PSA_KEY_ID_NULL;
    m_Alg = PSA_ALG_NONE;
}

Result<void> CryptoCore::AesContext::Setup(Mode mode, Cipher cipher, const std::uint8_t *key, std::size_t keyLength,
                                           const std::uint8_t *iv, std::size_t ivSize) {
    Reset();
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    switch (mode) {
    case Mode::NONE:
        return {};
    case Mode::ENCRYPT:
    case Mode::DECRYPT:
        break;
    default:
        return ErrInvalidParameter();
    }
    switch (cipher) {
    case Cipher::CBC:
        m_Alg = PSA_ALG_CBC_NO_PADDING;
        break;
    case Cipher::ECB:
        m_Alg = PSA_ALG_ECB_NO_PADDING;
        break;
    case Cipher::CFB:
        m_Alg = PSA_ALG_CFB;
        break;
    default:
        return ErrInvalidParameter();
    }
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, m_Alg);
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, keyLength << kBitsPerByteShift);
    psa_key_id_t keyId = PSA_KEY_ID_NULL;
    int ret = psa_import_key(&attr, key, keyLength, &keyId);
    m_KeyId = keyId;
    if (ret != kPsaSucceeded) {
        return ErrFailed();
    }
    if (mode == Mode::ENCRYPT) {
        ret = psa_cipher_encrypt_setup(static_cast<psa_cipher_operation_t *>(m_Ctx), m_KeyId, m_Alg);
    } else {
        ret = psa_cipher_decrypt_setup(static_cast<psa_cipher_operation_t *>(m_Ctx), m_KeyId, m_Alg);
    }
    if (ret == PSA_SUCCESS && ivSize != 0) {
        ret = psa_cipher_set_iv(static_cast<psa_cipher_operation_t *>(m_Ctx), iv, ivSize);
    }
    if (ret != kPsaSucceeded) {
        Reset();
        return ErrFailed();
    }
    return {};
}

Result<void> CryptoCore::AesContext::Update(const std::uint8_t *src, std::size_t srcSize, std::uint8_t *dst,
                                            std::size_t dstSize) {
    std::size_t size = 0;
    const int ret = psa_cipher_update(static_cast<psa_cipher_operation_t *>(m_Ctx), src, srcSize, dst, dstSize, &size);
    if (ret != kPsaSucceeded) {
        return ErrFailed();
    }
    if (dstSize != size) {
        PrintCryptoError(__func__, "Condition \"p_dst_size != size\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    return {};
}

Result<void> CryptoCore::AesContext::Finish(std::uint8_t *dst, std::size_t dstSize) {
    std::size_t size = 0;
    const int ret = psa_cipher_finish(static_cast<psa_cipher_operation_t *>(m_Ctx), dst, dstSize, &size);
    Reset();
    if (ret != kPsaSucceeded) {
        return ErrFailed();
    }
    if (dstSize != size) {
        PrintCryptoError(__func__, "Condition \"p_dst_size != size\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    return {};
}

// CryptoCore
Result<void> CryptoCore::GenerateRandom(std::uint8_t *buffer, std::size_t bufferLength) {
    if (!s_Initialized) [[unlikely]] {
        // Fall back to raw get_entropy (might affect performance).
        return GetEntropy(buffer, static_cast<int>(bufferLength));
    }
    const int ret = psa_generate_random(buffer, bufferLength);
    if (ret != kPsaSucceeded) {
        PrintCryptoError(__func__, "Condition \"ret\" is true. Returning: FAILED");
        return ErrFailed();
    }
    return {};
}

std::string CryptoCore::B64EncodeStr(const std::uint8_t *src, std::size_t srcLength) {
    const std::size_t b64len = srcLength / kB64InputGroup * kB64OutputGroup + kB64OutputGroup + kB64Terminator;
    std::vector<std::uint8_t> b64buff(b64len);
    std::uint8_t *w64 = b64buff.data();
    std::size_t strlen = 0;
    const Result<void> ret = B64Encode(&w64[0], b64len, &strlen, src, srcLength);
    w64[strlen] = 0;
    return !ret ? std::string() : std::string(reinterpret_cast<const char *>(&w64[0]));
}

Result<void> CryptoCore::B64Encode(std::uint8_t *dst, std::size_t dstLength, std::size_t *outLength,
                                   const std::uint8_t *src, std::size_t srcLength) {
    const int ret = mbedtls_base64_encode(dst, dstLength, outLength, src, srcLength);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::B64Decode(std::uint8_t *dst, std::size_t dstLength, std::size_t *outLength,
                                   const std::uint8_t *src, std::size_t srcLength) {
    const int ret = mbedtls_base64_decode(dst, dstLength, outLength, src, srcLength);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Md5(const std::uint8_t *src, std::size_t srcLength, unsigned char hash[kMd5HashSize]) {
    if (PSA_HASH_LENGTH(PSA_ALG_MD5) != kMd5HashSize) {
        PrintCryptoError(__func__, "Condition \"PSA_HASH_LENGTH(PSA_ALG_MD5) != 16\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    std::size_t size = 0;
    const int ret = psa_hash_compute(PSA_ALG_MD5, src, srcLength, hash, kMd5HashSize, &size);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Sha1(const std::uint8_t *src, std::size_t srcLength, unsigned char hash[kSha1HashSize]) {
    if (PSA_HASH_LENGTH(PSA_ALG_SHA_1) != kSha1HashSize) {
        PrintCryptoError(__func__, "Condition \"PSA_HASH_LENGTH(PSA_ALG_SHA_1) != 20\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    std::size_t size = 0;
    const int ret = psa_hash_compute(PSA_ALG_SHA_1, src, srcLength, hash, kSha1HashSize, &size);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::Sha256(const std::uint8_t *src, std::size_t srcLength, unsigned char hash[kSha256HashSize]) {
    if (PSA_HASH_LENGTH(PSA_ALG_SHA_256) != kSha256HashSize) {
        PrintCryptoError(__func__, "Condition \"PSA_HASH_LENGTH(PSA_ALG_SHA_256) != 32\" is true. Returning: ERR_BUG");
        return ErrBug();
    }
    std::size_t size = 0;
    const int ret = psa_hash_compute(PSA_ALG_SHA_256, src, srcLength, hash, kSha256HashSize, &size);
    return ret != kPsaSucceeded ? Result<void>(ErrFailed()) : Result<void>();
}

Result<void> CryptoCore::EncryptCfb(const std::uint8_t *src, std::uint8_t *dst, std::size_t length,
                                    const std::uint8_t *key, std::size_t keyLength, const std::uint8_t iv[kAesIvSize]) {
    AesContext ctx;
    Result<void> err = ctx.Setup(AesContext::Mode::ENCRYPT, AesContext::Cipher::CFB, key, keyLength, iv, kAesIvSize);
    if (!err) {
        PrintCryptoError(__func__, "Condition \"err\" is true. Returning: err");
        return err;
    }
    err = ctx.Update(src, length, dst, length);
    if (!err) {
        PrintCryptoError(__func__, "Condition \"err\" is true. Returning: err");
        return err;
    }
    err = ctx.Finish(nullptr, 0);
    if (!err) {
        PrintCryptoError(__func__, "Condition \"err\" is true. Returning: err");
        return err;
    }
    return {};
}

Result<void> CryptoCore::DecryptCfb(const std::uint8_t *src, std::uint8_t *dst, std::size_t length,
                                    const std::uint8_t *key, std::size_t keyLength, const std::uint8_t iv[kAesIvSize]) {
    AesContext ctx;
    Result<void> err = ctx.Setup(AesContext::Mode::DECRYPT, AesContext::Cipher::CFB, key, keyLength, iv, kAesIvSize);
    if (!err) {
        PrintCryptoError(__func__, "Condition \"err\" is true. Returning: err");
        return err;
    }
    err = ctx.Update(src, length, dst, length);
    if (!err) {
        PrintCryptoError(__func__, "Condition \"err\" is true. Returning: err");
        return err;
    }
    err = ctx.Finish(nullptr, 0);
    if (!err) {
        PrintCryptoError(__func__, "Condition \"err\" is true. Returning: err");
        return err;
    }
    return {};
}

bool CryptoCore::s_Initialized = false;
void CryptoCore::Initialize() {
    if (s_Initialized) {
        PrintCryptoError(__func__, "Condition \"initialized\" is true.");
        return;
    }
#ifdef RUNIC_MBEDTLS_PLATFORM
    runic_mbedtls_platform_init();
#endif

    const int status = psa_crypto_init();
    if (status != PSA_SUCCESS) {
        PrintCryptoError(__func__, "Condition \"status != PSA_SUCCESS\" is true.",
                         "Failed to initialize psa crypto. Cryptographic functions will not work.");
        return;
    }
    s_Initialized = true;
}
void CryptoCore::Finalize() {
    if (!s_Initialized) {
        return;
    }
    s_Initialized = false;
    mbedtls_psa_crypto_free(); // Not part of PSA for reasons.
#ifdef RUNIC_MBEDTLS_PLATFORM
    runic_mbedtls_platform_free();
#endif
}

// String hashing (core/string/ustring.cpp). The hash arrays start zeroed where Godot leaves them uninitialized, so a
// hash that failed would read zeros, not indeterminate bytes (none fails: TF-PSA-Crypto hashes without
// initialization, and the length checks hold).
std::string HexEncodeBuffer(const std::uint8_t *buffer, int length) {
    static const char hex[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    constexpr int kHighNibbleShift = 4;
    constexpr std::uint8_t kLowNibbleMask = 0xF;

    std::string ret;
    ret.resize(static_cast<std::size_t>(length) * 2);
    char *retPtrw = ret.data();

    for (int i = 0; i < length; i++) {
        *retPtrw++ = hex[buffer[i] >> kHighNibbleShift];
        *retPtrw++ = hex[buffer[i] & kLowNibbleMask];
    }

    return ret;
}

std::string Md5Text(std::string_view text) {
    unsigned char hash[kMd5HashSize] = {};
    (void)CryptoCore::Md5(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), hash);
    return HexEncodeBuffer(hash, kMd5HashSize);
}

std::string Sha1Text(std::string_view text) {
    unsigned char hash[kSha1HashSize] = {};
    (void)CryptoCore::Sha1(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), hash);
    return HexEncodeBuffer(hash, kSha1HashSize);
}

std::string Sha256Text(std::string_view text) {
    unsigned char hash[kSha256HashSize] = {};
    (void)CryptoCore::Sha256(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), hash);
    return HexEncodeBuffer(hash, kSha256HashSize);
}

std::vector<std::uint8_t> Md5Buffer(std::string_view text) {
    unsigned char hash[kMd5HashSize] = {};
    (void)CryptoCore::Md5(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), hash);
    return std::vector<std::uint8_t>(hash, hash + kMd5HashSize);
}

std::vector<std::uint8_t> Sha1Buffer(std::string_view text) {
    unsigned char hash[kSha1HashSize] = {};
    (void)CryptoCore::Sha1(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), hash);
    return std::vector<std::uint8_t>(hash, hash + kSha1HashSize);
}

std::vector<std::uint8_t> Sha256Buffer(std::string_view text) {
    unsigned char hash[kSha256HashSize] = {};
    (void)CryptoCore::Sha256(reinterpret_cast<const std::uint8_t *>(text.data()), text.size(), hash);
    return std::vector<std::uint8_t>(hash, hash + kSha256HashSize);
}

} // namespace Runic::Core

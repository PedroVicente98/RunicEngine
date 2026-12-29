#pragma once

/**************************************************************************/
/*  godot_psa_config.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), thirdparty/mbedtls/godot/godot_psa_config.h; rewritten in Runic types.

// TF-PSA-Crypto's configuration for Runic::Core (TF_PSA_CRYPTO_CONFIG_FILE, set by the mbedtls recipe in
// cmake/Dependencies.cmake): Godot's, unchanged in what it enables. Runic builds Godot's "light" set (the recipe
// defines RUNIC_MBEDTLS_LIGHT, Godot's GODOT_MBEDTLS_LIGHT): Runic has no mbedtls module, so the full branch is kept
// only as Godot wrote it. Godot's platform_config.h is not taken: no Runic platform customizes the configuration, and
// RUNIC_PSA_INCLUDE_H (Godot's GODOT_PSA_INCLUDE_H) stays the hook one would use. Godot's THREADS_ENABLED is always
// true in Runic: the threading functions are always Core's (MbedtlsPlatform.cpp).

#ifdef RUNIC_PSA_INCLUDE_H

// Allow platforms to customize the mbedTLS configuration.
#include RUNIC_PSA_INCLUDE_H

#else

#if !defined(RUNIC_MBEDTLS_LIGHT)
// Full module build (include default mbedTLS config).
#include <psa/crypto_config.h>

#if !(defined(__linux__) && defined(__aarch64__))
// ARMv8 hardware AES operations. Detection only possible on linux.
// May technically be supported on some ARM32 arches but doesn't seem
// to be in our current Linux SDK's neon-fp-armv8.
#undef MBEDTLS_AESCE_C
#endif

#if defined(__has_feature)
#if __has_feature(memory_sanitizer)
// MemorySanitizer is incompatible with ASM.
#undef MBEDTLS_HAVE_ASM
#undef MBEDTLS_AESNI_C
#endif
#endif

#else // RUNIC_MBEDTLS_LIGHT

// Light build for CryptoCore when module is disabled
#include <limits.h>

// For AES
#define MBEDTLS_AES_C
#define MBEDTLS_BASE64_C
#define MBEDTLS_CTR_DRBG_C
#define MBEDTLS_ENTROPY_C
#define MBEDTLS_MD_C
#define MBEDTLS_MD5_C
#define MBEDTLS_SHA1_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_PLATFORM_ZEROIZE_ALT

#define MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_PSA_CRYPTO_CLIENT

// Hashing
#define PSA_WANT_ALG_SHA_1
#define PSA_WANT_ALG_SHA_256
#define PSA_WANT_ALG_MD5

// Encryption
#define PSA_WANT_KEY_TYPE_AES
#define PSA_WANT_ALG_CBC_NO_PADDING
#define PSA_WANT_ALG_ECB_NO_PADDING
#define PSA_WANT_ALG_CFB

// This is only to pass a check in the mbedtls check_config.h header, none of
// the files we include as part of the core build uses it anyway, we already
// define MBEDTLS_PLATFORM_ZEROIZE_ALT which is the only relevant function.
#if defined(__MINGW32__)
#define MBEDTLS_PLATFORM_C
#endif

#endif

// Disable deprecated
#define MBEDTLS_DEPRECATED_REMOVED

// Runic mbedTLS platform implementation (Godot's GODOT_MBEDTLS_PLATFORM)
#define RUNIC_MBEDTLS_PLATFORM

#ifdef MBEDTLS_PSA_BUILTIN_GET_ENTROPY
#undef MBEDTLS_PSA_BUILTIN_GET_ENTROPY
#endif
#define MBEDTLS_PSA_DRIVER_GET_ENTROPY

#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT

#ifdef __cplusplus
extern "C" {
#endif
void runic_mbedtls_platform_init();
void runic_mbedtls_platform_free();
#ifdef __cplusplus
};
#endif

#endif // RUNIC_PSA_INCLUDE_H

/**************************************************************************/
/*  os_linuxbsd.cpp                                                       */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), platform/linuxbsd/os_linuxbsd.cpp, platform/windows/os_windows.cpp, platform/macos/os_macos.mm (get_entropy); rewritten in Runic types.
// Godot's OS::get_entropy for the platforms Runic builds on: getentropy on Linux with glibc 2.26 or later and on the
// BSDs (Godot's UNIX_GET_ENTROPY), /dev/urandom on other Unix systems, BCryptGenRandom on Windows and
// SecRandomCopyBytes on macOS. Godot's /dev/urandom loop is kept as Godot wrote it (P33).
#include "CryptoCore.hpp"

#include "Log.hpp"

#include <algorithm>
#include <string_view>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <bcrypt.h>
#elif defined(__APPLE__)
#include <Security/SecRandom.h>
#else
#include <unistd.h>
#if defined(__FreeBSD__) || defined(__OpenBSD__) ||                                                                    \
    (defined(__GLIBC_MINOR__) && (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 26))
// In <unistd.h>.
// One day... (defined(_XOPEN_SOURCE) && _XOPEN_SOURCE >= 700)
// https://publications.opengroup.org/standards/unix/c211
#define RUNIC_UNIX_GET_ENTROPY
#elif !defined(RUNIC_NO_URANDOM)
#include <fcntl.h>
#endif
#endif

namespace Runic::Core {

namespace {

Error ErrFailed() { return Fail("Failed"); }
[[maybe_unused]] Error ErrUnavailable() { return Fail("Unavailable"); }

[[maybe_unused]] void PrintEntropyError(const char *function, std::string_view error) {
    RUNIC_LOG_ERROR("RUNIC: crypto: {} (at {})", error, function);
}

// getentropy gives at most 256 bytes a call.
[[maybe_unused]] constexpr int kGetEntropyMaxBytes = 256;

} // namespace

#if defined(_WIN32)
Result<void> GetEntropy(std::uint8_t *buffer, int bytes) {
    const NTSTATUS status = BCryptGenRandom(nullptr, buffer, bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status != 0) {
        PrintEntropyError(__func__, "Condition \"status\" is true. Returning: FAILED");
        return ErrFailed();
    }
    return {};
}
#elif defined(__APPLE__)
Result<void> GetEntropy(std::uint8_t *buffer, int bytes) {
    const int status = SecRandomCopyBytes(kSecRandomDefault, bytes, buffer);
    return status == errSecSuccess ? Result<void>() : Result<void>(ErrFailed());
}
#else
Result<void> GetEntropy(std::uint8_t *buffer, int bytes) {
#if defined(RUNIC_UNIX_GET_ENTROPY)
    int left = bytes;
    int ofs = 0;
    do {
        const int chunk = std::min(left, kGetEntropyMaxBytes);
        if (getentropy(buffer + ofs, chunk) != 0) {
            PrintEntropyError(__func__, "Condition \"getentropy(r_buffer + ofs, chunk)\" is true. Returning: FAILED");
            return ErrFailed();
        }
        left -= chunk;
        ofs += chunk;
    } while (left > 0);
// Define this yourself if you don't want to fall back to /dev/urandom.
#elif !defined(RUNIC_NO_URANDOM)
    constexpr const char *kUrandomPath = "/dev/urandom";
    int r = open(kUrandomPath, O_RDONLY);
    if (r < 0) {
        PrintEntropyError(__func__, "Condition \"r < 0\" is true. Returning: FAILED");
        return ErrFailed();
    }
    int left = bytes;
    do {
        ssize_t ret = read(r, buffer, bytes);
        if (ret <= 0) {
            PrintEntropyError(__func__, "Condition \"ret <= 0\" is true. Returning: FAILED");
            return ErrFailed();
        }
        left -= ret;
    } while (left > 0);
#else
    (void)buffer;
    (void)bytes;
    return ErrUnavailable();
#endif
    return {};
}
#endif

} // namespace Runic::Core

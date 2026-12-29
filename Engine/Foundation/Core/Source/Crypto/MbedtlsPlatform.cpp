/**************************************************************************/
/*  godot_mbedtls_platform.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), thirdparty/mbedtls/godot/godot_mbedtls_platform.cpp; rewritten in Runic types.
// The platform functions Godot gives Mbed TLS, in Core's types (D79): the zeroize functions, the entropy source (the
// OS's, CryptoCore.hpp's GetEntropy) and the threading layer on std::mutex and std::condition_variable (Godot's
// BinaryMutex and ConditionVariable). They are C functions Mbed TLS calls; Core's archive holds both, so they resolve
// each other as in Godot's core.
#include "CryptoCore.hpp"
#include "Log.hpp"

#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>

#include <mbedtls/build_info.h>
#include <mbedtls/threading.h>
#include <tf-psa-crypto/build_info.h>

namespace {

// Godot's ERR_FAIL_* text for the checks below.
void PrintPlatformError(const char *function, std::string_view error) {
    RUNIC_LOG_ERROR("RUNIC: crypto: {} (at {})", error, function);
}

// Godot's entropy estimate: every byte the OS gives is random.
constexpr std::size_t kBitsPerByte = 8;
constexpr int kEntropyFailed = -1;
constexpr int kPlatformOk = 0;

} // namespace

extern "C" {
#ifdef MBEDTLS_PLATFORM_ZEROIZE_ALT
static void *(*const volatile memset_func)(void *, int, size_t) = memset;

void mbedtls_platform_zeroize(void *buf, size_t len) { memset_func(buf, 0, len); }

void mbedtls_zeroize_and_free(void *buf, size_t len) {
    if (buf != NULL) {
        mbedtls_platform_zeroize(buf, len);
    }
    free(buf);
}
#endif
#if defined(MBEDTLS_PSA_DRIVER_GET_ENTROPY)
int mbedtls_platform_get_entropy(uint32_t p_flags, size_t *r_estimate_bits, unsigned char *r_output,
                                 size_t p_output_size) {
    (void)p_flags;
    const Runic::Core::Result<void> err = Runic::Core::GetEntropy(r_output, static_cast<int>(p_output_size));
    if (!err) {
        PrintPlatformError(__func__, "Condition \"err != OK\" is true. Returning: -1");
        return kEntropyFailed;
    }
    *r_estimate_bits = p_output_size * kBitsPerByte;
    return kPlatformOk;
}
#endif
#if defined(MBEDTLS_THREADING_ALT)
int runic_mbedtls_mutex_init(mbedtls_platform_mutex_t *p_mutex) {
    if (p_mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    p_mutex->mutex = new std::mutex;
    return kPlatformOk;
}

void runic_mbedtls_mutex_free(mbedtls_platform_mutex_t *p_mutex) {
    if (p_mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex\" is null.");
        return;
    }
    if (p_mutex->mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex->mutex\" is null.");
        return;
    }
    delete static_cast<std::mutex *>(p_mutex->mutex);
}

int runic_mbedtls_mutex_lock(mbedtls_platform_mutex_t *p_mutex) {
    if (p_mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    if (p_mutex->mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex->mutex\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    static_cast<std::mutex *>(p_mutex->mutex)->lock();
    return kPlatformOk;
}

int runic_mbedtls_mutex_unlock(mbedtls_platform_mutex_t *p_mutex) {
    if (p_mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    if (p_mutex->mutex == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_mutex->mutex\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    static_cast<std::mutex *>(p_mutex->mutex)->unlock();
    return kPlatformOk;
}

int runic_mbedtls_cond_init(mbedtls_platform_condition_variable_t *p_cv) {
    if (p_cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    p_cv->cv = new std::condition_variable;
    return kPlatformOk;
}
void runic_mbedtls_cond_destroy(mbedtls_platform_condition_variable_t *p_cv) {
    if (p_cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv\" is null.");
        return;
    }
    if (p_cv->cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv->cv\" is null.");
        return;
    }
    delete static_cast<std::condition_variable *>(p_cv->cv);
}
int runic_mbedtls_cond_signal(mbedtls_platform_condition_variable_t *p_cv) {
    if (p_cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    if (p_cv->cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv->cv\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    static_cast<std::condition_variable *>(p_cv->cv)->notify_one();
    return kPlatformOk;
}
int runic_mbedtls_cond_broadcast(mbedtls_platform_condition_variable_t *p_cv) {
    if (p_cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    if (p_cv->cv == nullptr) {
        PrintPlatformError(__func__, "Parameter \"p_cv->cv\" is null.");
        return MBEDTLS_ERR_THREADING_USAGE_ERROR;
    }
    static_cast<std::condition_variable *>(p_cv->cv)->notify_all();
    return kPlatformOk;
}
int runic_mbedtls_cond_wait(mbedtls_platform_condition_variable_t *p_cv, mbedtls_platform_mutex_t *p_mutex) {
    // XXX: This function is not currently implemented but also **not used** by mbedTLS.
    // The library documentation states that this function is expected to be called with the mutex already locked.
    // This feels a bit strange (and not possible without changing Godot core API).
    // Use a verbose error so we can catch it if a future mbedTLS version starts using it.
    // (Godot keeps the body it would have under #if 0; Runic leaves it out, as the compiler does.)
    (void)p_cv;
    (void)p_mutex;
    PrintPlatformError(__func__, "Method/function failed. Returning: MBEDTLS_ERR_THREADING_USAGE_ERROR");
    return MBEDTLS_ERR_THREADING_USAGE_ERROR;
}
#endif
void runic_mbedtls_platform_init() {
#if defined(MBEDTLS_THREADING_ALT)
    mbedtls_threading_set_alt(runic_mbedtls_mutex_init, runic_mbedtls_mutex_free, runic_mbedtls_mutex_lock,
                              runic_mbedtls_mutex_unlock, runic_mbedtls_cond_init, runic_mbedtls_cond_destroy,
                              runic_mbedtls_cond_signal, runic_mbedtls_cond_broadcast, runic_mbedtls_cond_wait);
#endif
}
void runic_mbedtls_platform_free() {
#if defined(MBEDTLS_THREADING_ALT)
    mbedtls_threading_free_alt();
#endif
}
};

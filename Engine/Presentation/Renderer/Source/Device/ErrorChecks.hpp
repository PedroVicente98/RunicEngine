#pragma once
/**************************************************************************/
/*  error_macros.h                                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/error/error_macros.h, core/error/error_list.cpp; rewritten in Runic types.

// Runic::Renderer's error checks for the code it derives from Godot (REN-6, decision D56): Godot's ERR_FAIL_*,
// ERR_CONTINUE, ERR_PRINT, WARN_PRINT and CRASH_NOW_MSG (core/error/error_macros.h), one line each as Godot writes
// them, so a ported function keeps Godot's shape. A failed check logs Godot's text for it (the message when one is
// given, else the condition), with the file's area (`kErrorArea`, which every file using these defines once) and the
// function, then returns, continues or aborts as Godot's does. Godot's Error codes become the Result errors below,
// with Godot's text (core/error/error_list.cpp).

#include "Log.hpp"
#include "Result.hpp"

#include <cstdlib>
#include <string>
#include <string_view>

namespace Runic::Renderer::Detail {

inline void PrintError(std::string_view area, const char *function, std::string_view error,
                       std::string_view message = {}) {
    RUNIC_LOG_ERROR("RUNIC: {}: {} (at {})", area, message.empty() ? error : message, function);
}

inline void PrintIndexError(std::string_view area, const char *function, long long index, long long size,
                            const char *indexText, const char *sizeText, std::string_view message = {}) {
    if (message.empty()) {
        RUNIC_LOG_ERROR("RUNIC: {}: Index {} = {} is out of bounds ({} = {}). (at {})", area, indexText, index,
                        sizeText, size, function);
    } else {
        RUNIC_LOG_ERROR("RUNIC: {}: {} (at {})", area, message, function);
    }
}

// Godot's Error codes, with Godot's text.
inline Core::Error ErrFailed() { return Core::Fail("Failed"); }
inline Core::Error ErrUnavailable() { return Core::Fail("Unavailable"); }
inline Core::Error ErrInvalidParameter() { return Core::Fail("Invalid parameter"); }
inline Core::Error ErrCantCreate() { return Core::Fail("Can't create"); }
inline Core::Error ErrCantAcquireResource() { return Core::Fail("Can't acquire resource"); }
inline Core::Error ErrBug() { return Core::Fail("Bug"); }

} // namespace Runic::Renderer::Detail

#define RUNIC_ERR_FAIL_COND(cond)                                                                                      \
    do {                                                                                                               \
        if (cond) [[unlikely]] {                                                                                       \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Condition \"" #cond "\" is true.");           \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_COND_MSG(cond, message)                                                                         \
    do {                                                                                                               \
        if (cond) [[unlikely]] {                                                                                       \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Condition \"" #cond "\" is true.", message);  \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_COND_V(cond, retval)                                                                            \
    do {                                                                                                               \
        if (cond) [[unlikely]] {                                                                                       \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__,                                                \
                                                  "Condition \"" #cond "\" is true. Returning: " #retval);             \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_COND_V_MSG(cond, retval, message)                                                               \
    do {                                                                                                               \
        if (cond) [[unlikely]] {                                                                                       \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__,                                                \
                                                  "Condition \"" #cond "\" is true. Returning: " #retval, message);    \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_NULL(param)                                                                                     \
    do {                                                                                                               \
        if ((param) == nullptr) [[unlikely]] {                                                                         \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Parameter \"" #param "\" is null.");          \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_NULL_MSG(param, message)                                                                        \
    do {                                                                                                               \
        if ((param) == nullptr) [[unlikely]] {                                                                         \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Parameter \"" #param "\" is null.", message); \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_NULL_V(param, retval)                                                                           \
    do {                                                                                                               \
        if ((param) == nullptr) [[unlikely]] {                                                                         \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Parameter \"" #param "\" is null.");          \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_NULL_V_MSG(param, retval, message)                                                              \
    do {                                                                                                               \
        if ((param) == nullptr) [[unlikely]] {                                                                         \
            ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Parameter \"" #param "\" is null.", message); \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_INDEX(index, size)                                                                              \
    do {                                                                                                               \
        if (static_cast<long long>(index) < 0 || static_cast<long long>(index) >= static_cast<long long>(size))        \
            [[unlikely]] {                                                                                             \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size);                   \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_INDEX_MSG(index, size, message)                                                                 \
    do {                                                                                                               \
        if (static_cast<long long>(index) < 0 || static_cast<long long>(index) >= static_cast<long long>(size))        \
            [[unlikely]] {                                                                                             \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size, message);          \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_INDEX_V(index, size, retval)                                                                    \
    do {                                                                                                               \
        if (static_cast<long long>(index) < 0 || static_cast<long long>(index) >= static_cast<long long>(size))        \
            [[unlikely]] {                                                                                             \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size);                   \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_INDEX_V_MSG(index, size, retval, message)                                                       \
    do {                                                                                                               \
        if (static_cast<long long>(index) < 0 || static_cast<long long>(index) >= static_cast<long long>(size))        \
            [[unlikely]] {                                                                                             \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size, message);          \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_UNSIGNED_INDEX(index, size)                                                                     \
    do {                                                                                                               \
        if ((index) >= (size)) [[unlikely]] {                                                                          \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size);                   \
            return;                                                                                                    \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(index, size, retval)                                                           \
    do {                                                                                                               \
        if ((index) >= (size)) [[unlikely]] {                                                                          \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size);                   \
            return retval;                                                                                             \
        }                                                                                                              \
    } while (false)

#define RUNIC_ERR_FAIL()                                                                                               \
    do {                                                                                                               \
        ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Method/function failed.");                        \
        return;                                                                                                        \
    } while (false)

#define RUNIC_ERR_FAIL_MSG(message)                                                                                    \
    do {                                                                                                               \
        ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Method/function failed.", message);               \
        return;                                                                                                        \
    } while (false)

#define RUNIC_ERR_FAIL_V(retval)                                                                                       \
    do {                                                                                                               \
        ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Method/function failed. Returning: " #retval);    \
        return retval;                                                                                                 \
    } while (false)

#define RUNIC_ERR_FAIL_V_MSG(retval, message)                                                                          \
    do {                                                                                                               \
        ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Method/function failed. Returning: " #retval,     \
                                              message);                                                                \
        return retval;                                                                                                 \
    } while (false)

// Godot's RETURN_IF_ERROR: returns the error of a call that failed.
#define RUNIC_RETURN_IF_ERROR(expression)                                                                              \
    if (::Runic::Core::Result<void> runicPropagatedError = (expression); !runicPropagatedError) [[unlikely]] {         \
        return runicPropagatedError;                                                                                   \
    } else                                                                                                             \
        ((void)0)

// Inside a loop: logs and goes on with the next iteration.
#define RUNIC_ERR_CONTINUE(cond)                                                                                       \
    if (cond) [[unlikely]] {                                                                                           \
        ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Condition \"" #cond "\" is true. Continuing.");   \
        continue;                                                                                                      \
    } else                                                                                                             \
        ((void)0)

// Inside a loop: logs the message and leaves the loop.
#define RUNIC_ERR_BREAK_MSG(cond, message)                                                                             \
    if (cond) [[unlikely]] {                                                                                           \
        ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, "Condition \"" #cond "\" is true. Breaking.",      \
                                              message);                                                                \
        break;                                                                                                         \
    } else                                                                                                             \
        ((void)0)

#define RUNIC_ERR_PRINT(message) ::Runic::Renderer::Detail::PrintError(kErrorArea, __func__, message)

#define RUNIC_WARN_PRINT(message) RUNIC_LOG_WARNING("RUNIC: {}: {} (at {})", kErrorArea, message, __func__)

#define RUNIC_CRASH_NOW_MSG(message)                                                                                   \
    do {                                                                                                               \
        RUNIC_LOG_FATAL("RUNIC: {}: Method/function failed. {} (at {})", kErrorArea, message, __func__);               \
        std::abort();                                                                                                  \
    } while (false)

// Godot's CRASH_BAD_UNSIGNED_INDEX, which its LocalVector's operator[] runs: an index past the end stops the program.
#define RUNIC_CRASH_BAD_UNSIGNED_INDEX(index, size)                                                                    \
    do {                                                                                                               \
        if ((index) >= (size)) [[unlikely]] {                                                                          \
            ::Runic::Renderer::Detail::PrintIndexError(kErrorArea, __func__, static_cast<long long>(index),            \
                                                       static_cast<long long>(size), #index, #size);                   \
            std::abort();                                                                                              \
        }                                                                                                              \
    } while (false)

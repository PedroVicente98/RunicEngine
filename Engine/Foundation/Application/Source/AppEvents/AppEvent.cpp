// Application events (AppEvent.hpp).

#include "AppEvent.hpp"

#include <type_traits>

namespace Runic::Application {

const char *AppEventName(const AppEvent &event) noexcept {
    return std::visit(
        [](const auto &data) -> const char * { return std::decay_t<decltype(data)>::kName; },
        event.data);
}

namespace {
constexpr unsigned char kUtf8ContinuationMask = 0xC0;
constexpr unsigned char kUtf8Continuation = 0x80;
} // namespace

std::size_t CopyTextPrefix(std::string_view text, EventText &out) noexcept {
    std::size_t length = text.size() < kTextEventBytes ? text.size() : kTextEventBytes;
    // Step back over continuation bytes so the copy never ends inside a character.
    if (length < text.size()) {
        while (length > 0 &&
               (static_cast<unsigned char>(text[length]) & kUtf8ContinuationMask) == kUtf8Continuation) {
            --length;
        }
    }
    for (std::size_t i = 0; i < length; ++i) {
        out.bytes[i] = text[i];
    }
    out.size = static_cast<std::uint8_t>(length);
    return length;
}

} // namespace Runic::Application

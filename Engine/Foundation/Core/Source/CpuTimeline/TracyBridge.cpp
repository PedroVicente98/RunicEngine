// Tracy behind plain functions (TracyBridge.hpp). Tracy is built with TRACY_MANUAL_LIFETIME and TRACY_DELAYED_INIT
// (cmake/Dependencies.cmake), so nothing of it runs, no thread and no socket, until StartTracy.

#include "TracyBridge.hpp"

#if RUNIC_CPU_TIMELINE_TRACY

#include <atomic>
#include <cstring>
#include <mutex>

#include <tracy/TracyC.h>

namespace Runic::Core::Detail {

namespace {

constexpr std::uint32_t kDefaultColor = 0; // Tracy picks one
constexpr std::int32_t kActive = 1;
static_assert(sizeof(TracyCZoneCtx) <= sizeof(TracyZoneStorage), "Tracy's zone context outgrew its storage");

std::atomic<bool> g_Started{false}; // Tracy's own lifetime is per process
std::mutex g_StartMutex;

} // namespace

bool StartTracy() {
    const std::lock_guard lock(g_StartMutex);
    if (!g_Started.load(std::memory_order_acquire)) {
        ___tracy_startup_profiler();
        g_Started.store(true, std::memory_order_release);
    }
    return true;
}

bool TracyRunning() noexcept { return g_Started.load(std::memory_order_acquire); }

bool BeginTracyZone(std::string_view name, std::string_view file, std::uint32_t line,
                    TracyZoneStorage &storage) noexcept {
    if (!TracyRunning()) {
        return false;
    }
    const std::uint64_t location = ___tracy_alloc_srcloc_name(line, file.data(), file.size(), name.data(), name.size(),
                                                              name.data(), name.size(), kDefaultColor);
    const TracyCZoneCtx zone = ___tracy_emit_zone_begin_alloc(location, kActive);
    std::memcpy(storage.words, &zone, sizeof(zone));
    return true;
}

void EndTracyZone(const TracyZoneStorage &storage) noexcept {
    TracyCZoneCtx zone{};
    std::memcpy(&zone, storage.words, sizeof(zone));
    ___tracy_emit_zone_end(zone);
}

void NameTracyThread(const char *name) noexcept {
    if (TracyRunning()) {
        ___tracy_set_thread_name(name);
    }
}

} // namespace Runic::Core::Detail

#else

namespace Runic::Core::Detail {

bool StartTracy() { return false; }
bool TracyRunning() noexcept { return false; }
bool BeginTracyZone(std::string_view, std::string_view, std::uint32_t, TracyZoneStorage &) noexcept { return false; }
void EndTracyZone(const TracyZoneStorage &) noexcept {}
void NameTracyThread(const char *) noexcept {}

} // namespace Runic::Core::Detail

#endif

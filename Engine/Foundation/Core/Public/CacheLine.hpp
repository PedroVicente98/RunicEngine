#pragma once

#include <cstddef>

namespace Runic::Core {

// The size data written by different threads is aligned to: no two such fields share a cache line
// on the CPUs the Engine targets (PerWorker's slots, the two ends of a queue).
inline constexpr std::size_t kCacheLineBytes = 64;

} // namespace Runic::Core

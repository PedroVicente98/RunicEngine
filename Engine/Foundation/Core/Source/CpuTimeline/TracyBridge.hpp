// Tracy behind plain functions (DEV-4): TracyBridge.cpp is the one file that includes Tracy, and only in development
// builds (RUNIC_CPU_TIMELINE_TRACY); elsewhere every function does nothing. Private to Runic::Core.
#pragma once

#include <cstdint>
#include <string_view>

#include "CpuTimeline.hpp"

namespace Runic::Core::Detail {

bool StartTracy();
bool TracyRunning() noexcept;
// Begins a Tracy zone into the storage; false (and nothing begun) when Tracy does not run.
bool BeginTracyZone(std::string_view name, std::string_view file, std::uint32_t line, TracyZoneStorage &zone) noexcept;
void EndTracyZone(const TracyZoneStorage &zone) noexcept;
// Names the calling thread in Tracy's captures (the text must live as long as the thread).
void NameTracyThread(const char *name) noexcept;

} // namespace Runic::Core::Detail

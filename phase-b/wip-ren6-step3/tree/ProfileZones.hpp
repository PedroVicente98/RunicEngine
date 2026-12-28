#pragma once
// Runic::Renderer's profiling zones for the code it derives from Godot (REN-6, decision D60): Godot's
// GodotProfileZone, GodotProfileZoneGroupedFirst, GodotProfileZoneGrouped and GodotProfileZoneGroupedEndEarly
// (core/profiling/profiling.h), on Core's zones (RUNIC_ZONE), so they show in the CPU timeline and in Tracy. A group
// holds one zone at a time: each grouped zone ends where the next one of its group begins, and the last ends with the
// scope (or early). Development builds only, as RUNIC_ZONE.

#include "CpuTimeline.hpp"

#include <optional>

#define RUNIC_RENDER_ZONE(name) RUNIC_ZONE(name)

#if RUNIC_DEVELOPMENT_BUILD
#define RUNIC_RENDER_ZONE_GROUPED_FIRST(group, name)                                                                  \
    std::optional<::Runic::Core::Detail::ZoneScope> runicZoneGroup_##group;                                           \
    runicZoneGroup_##group.emplace(name, __FILE__, __LINE__)
#define RUNIC_RENDER_ZONE_GROUPED(group, name) runicZoneGroup_##group.emplace(name, __FILE__, __LINE__)
#define RUNIC_RENDER_ZONE_GROUPED_END_EARLY(group) runicZoneGroup_##group.reset()
#else
#define RUNIC_RENDER_ZONE_GROUPED_FIRST(group, name) static_cast<void>(0)
#define RUNIC_RENDER_ZONE_GROUPED(group, name) static_cast<void>(0)
#define RUNIC_RENDER_ZONE_GROUPED_END_EARLY(group) static_cast<void>(0)
#endif

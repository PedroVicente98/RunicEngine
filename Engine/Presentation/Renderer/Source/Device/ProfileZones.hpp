#pragma once
/**************************************************************************/
/*  profiling.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/profiling/profiling.h; rewritten in Runic types.

// Runic::Renderer's profiling zones for the code it derives from Godot (REN-6, decision D60): Godot's
// GodotProfileZone, GodotProfileZoneGroupedFirst, GodotProfileZoneGrouped and GodotProfileZoneGroupedEndEarly
// (core/profiling/profiling.h), on Core's zones (RUNIC_ZONE), so they show in the CPU timeline and in Tracy. A group
// holds one zone at a time: each grouped zone ends where the next one of its group begins, and the last ends with the
// scope (or early). Development builds only, as RUNIC_ZONE.

#include "CpuTimeline.hpp"

#include <optional>

#define RUNIC_RENDER_ZONE(name) RUNIC_ZONE(name)

#if RUNIC_DEVELOPMENT_BUILD
#define RUNIC_RENDER_ZONE_GROUPED_FIRST(group, name)                                                                   \
    std::optional<::Runic::Core::Detail::ZoneScope> runicZoneGroup_##group;                                            \
    runicZoneGroup_##group.emplace(name, __FILE__, __LINE__)
#define RUNIC_RENDER_ZONE_GROUPED(group, name) runicZoneGroup_##group.emplace(name, __FILE__, __LINE__)
#define RUNIC_RENDER_ZONE_GROUPED_END_EARLY(group) runicZoneGroup_##group.reset()
#else
#define RUNIC_RENDER_ZONE_GROUPED_FIRST(group, name) static_cast<void>(0)
#define RUNIC_RENDER_ZONE_GROUPED(group, name) static_cast<void>(0)
#define RUNIC_RENDER_ZONE_GROUPED_END_EARLY(group) static_cast<void>(0)
#endif

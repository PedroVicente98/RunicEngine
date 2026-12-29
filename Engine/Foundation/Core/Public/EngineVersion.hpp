#pragma once

// The engine's version and the commit its build comes from: what Godot's core/version.h gives its code
// (GODOT_VERSION_NUMBER and GODOT_VERSION_HASH, which Godot's shader cache names its files with). Not derived from
// Godot's code: Core's CMakeLists.txt writes the definitions (Generated/EngineVersion.cpp in the build folder) at every
// build, as Godot's build writes version_hash.gen.cpp. REN-6, decision D81.

#include <string_view>

namespace Runic::Core {

// RunicEngine's project version (its top CMakeLists.txt), such as "0.1.0".
std::string_view EngineVersionNumber();

// The commit the build comes from (git's 40 hexadecimal digits), read at every build; empty outside a git checkout.
std::string_view EngineVersionHash();

} // namespace Runic::Core

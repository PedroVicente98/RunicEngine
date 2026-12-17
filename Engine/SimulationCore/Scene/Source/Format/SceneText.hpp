#pragma once

// What the scene file's reader and the instantiation share (Runic::Scene::Detail).

#include <cstdint>
#include <string>
#include <string_view>

#include "ContentRegistry.hpp"

namespace Runic::Scene::Detail {

// Where a problem is: "file:line", or "the scene text" when the text came from no file.
Content::ContentSource SourceIn(std::string_view file, std::uint32_t line);
// engine.test_position <-> engine:test_position (the first '.' is the namespace's ':', the others '/').
std::string ComponentIdFromDotted(std::string_view dotted);
std::string DottedFromComponentId(std::string_view id);

} // namespace Runic::Scene::Detail

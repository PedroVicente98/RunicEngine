#pragma once

// The section registry (SCENE-1). Each module that owns scene data registers its section, as it registers Inspectors
// and streaming handlers: the region's environment, physics joints, navigation links, the editor's folders. A section
// no handler claims is kept as it is on save and reported once, so a file never loses data.

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Result.hpp"
#include "SceneFile.hpp"

namespace Runic::Scene {

struct SceneSectionHandler {
    std::string name;   // "environment"
    std::string syntax; // "json"
    // Called with the section when a scene is instantiated; a failure is reported as a problem with its source.
    std::function<Core::Result<void>(const SceneSection &)> read;
    // Called when a scene is captured: the section's new text, or nothing to keep the text it had.
    std::function<std::optional<std::string>()> write;
};

class SceneSectionRegistry {
  public:
    // False when the name is taken (the entities section is Scene's own) or the handler has no name.
    bool Add(SceneSectionHandler handler);
    const SceneSectionHandler *Find(std::string_view name) const noexcept;
    std::size_t Count() const noexcept { return m_Handlers.size(); }

  private:
    std::vector<SceneSectionHandler> m_Handlers;
};

} // namespace Runic::Scene

#pragma once

// The scene file (SCENE-1): .runicscene for worlds, regions, tests and menus and .runicprefab for prefabs, in one
// format (RunicDocs › Scenes, prefabs and the project file). Text, so git diffs stay readable:
//
//   runic-scene 1
//   kind = "region"
//   next_id = 3
//
//   === entities (flecs) ===
//   @id 1
//   harbor_gate {
//     engine.world_transform: {position: [1204.5, 12, -380.25]}
//   }
//
//   === environment (json) ===
//   { "fog": "env:harbor_fog" }
//
// The first line names the format and its version; header lines are "key = value" until the first section. Each
// section starts with "=== name (syntax) ===" and runs to the next one. The entities section is read here: each entity
// has its stable ID ("@id"), a name and its components, a component written by its content ID with '.' for ':' and
// '/' (engine:world_transform is engine.world_transform). Every other section is kept as its text, so a section no
// loaded module reads survives a save unchanged.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ContentRegistry.hpp"
#include "Result.hpp"
#include "SceneValue.hpp"

namespace Runic::Scene {

inline constexpr std::string_view kSceneMagic = "runic-scene";
inline constexpr std::uint32_t kSceneFormat = 1;
inline constexpr std::string_view kSceneExtension = ".runicscene";
inline constexpr std::string_view kPrefabExtension = ".runicprefab";
inline constexpr std::string_view kEntitiesSection = "entities";
inline constexpr std::string_view kEntitiesSyntax = "flecs";
// The header key Scene keeps: the next stable ID to give, so an ID is never given twice, even after a delete.
inline constexpr std::string_view kNextIdKey = "next_id";
inline constexpr std::uint64_t kFirstStableId = 1;

// A problem found in a scene, with where it is ("World/Main.runicscene:12").
struct SceneProblem {
    std::string message; // one sentence, the source included
    Content::ContentSource source;
};

struct SceneHeaderEntry {
    std::string key;
    std::string valueText; // as written: "\"region\"", "64"
};

struct SceneComponentRecord {
    std::string component; // its content ID: "engine:world_transform"
    SceneValue value;
    std::uint32_t line = Content::kNoLine;
};

struct SceneEntityRecord {
    std::uint64_t stableId = 0;
    std::string name; // letters, digits and '_'; unique in the scene
    std::vector<SceneComponentRecord> components;
    std::uint32_t line = Content::kNoLine;
};

// A section as it stands in the file. The entities section has its place here, with its text left empty: its
// content is SceneDocument::entities.
struct SceneSection {
    std::string name;
    std::string syntax;
    std::string text; // every line up to the next section, as written
    std::uint32_t line = Content::kNoLine;
};

struct SceneDocument {
    std::uint32_t format = kSceneFormat;
    std::string file;                     // where it was read from, for problems; may be empty
    std::vector<SceneHeaderEntry> header; // in file order, next_id not included
    std::uint64_t nextStableId = kFirstStableId;
    std::vector<SceneEntityRecord> entities;
    std::vector<SceneSection> sections; // in file order

    // A header value as written, or nothing.
    std::optional<std::string_view> Header(std::string_view key) const;
};

struct SceneRead {
    SceneDocument document;
    // What the reader skipped and why: a duplicate name or ID, a malformed component ID, a value that does not
    // parse, an unclosed entity. The rest of the scene is read.
    std::vector<SceneProblem> problems;
};

// Reads a scene's text. Fails only when the text is no scene ("not a scene: ...") or a newer format than this Engine
// reads; everything else is a problem in the result.
Core::Result<SceneRead> ParseScene(std::string_view text, std::string_view file = {});
// The canonical text: what ParseScene read from a canonical file writes that file again, byte for byte.
std::string WriteScene(const SceneDocument &document);

} // namespace Runic::Scene

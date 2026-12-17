// A scene into an ECS world and back (Scene.hpp); the codec and section registries.

#include "Scene.hpp"

#include "Format/SceneText.hpp"

#include <algorithm>
#include <format>
#include <set>

namespace Runic::Scene {

namespace {

constexpr std::string_view kSceneEntityDescription = "The entity's stable ID and name in its scene";

void FormatSceneEntity(const void *component, std::string &out) {
    const auto &entity = *static_cast<const SceneEntity *>(component);
    out = std::format("{} (stable ID {})", entity.name, entity.stableId);
}

void AddProblem(std::vector<SceneProblem> &problems, std::string_view file, std::uint32_t line,
                const std::string &sentence) {
    const Content::ContentSource source = Detail::SourceIn(file, line);
    problems.push_back(SceneProblem{std::format("{}: {}", source.ToText(), sentence), source});
}

} // namespace

// ---- registries ----------------------------------------------------------------------------------------------

bool SceneComponentCodecs::AddCodec(Codec codec) {
    const std::string name = codec.component;
    return m_Codecs.emplace(name, std::move(codec)).second;
}

const SceneComponentCodecs::Codec *SceneComponentCodecs::Find(std::string_view component) const noexcept {
    const auto found = m_Codecs.find(std::string(component));
    return found != m_Codecs.end() ? &found->second : nullptr;
}

bool SceneSectionRegistry::Add(SceneSectionHandler handler) {
    if (handler.name.empty() || handler.name == kEntitiesSection || Find(handler.name) != nullptr) {
        return false;
    }
    m_Handlers.push_back(std::move(handler));
    return true;
}

const SceneSectionHandler *SceneSectionRegistry::Find(std::string_view name) const noexcept {
    for (const SceneSectionHandler &handler : m_Handlers) {
        if (handler.name == name) {
            return &handler;
        }
    }
    return nullptr;
}

// ---- scenes and worlds ---------------------------------------------------------------------------------------

void RegisterSceneComponents(ECS::EntityWorld &world) {
    ECS::ComponentOptions options;
    options.description = kSceneEntityDescription;
    options.format = &FormatSceneEntity;
    world.RegisterComponent<SceneEntity>(kSceneEntityName, options);
}

InstantiateResult InstantiateScene(const SceneDocument &scene, ECS::EntityWorld &world,
                                   const SceneComponentCodecs &codecs, const SceneSectionRegistry &sections) {
    InstantiateResult result;
    for (const SceneEntityRecord &record : scene.entities) {
        const ECS::Entity entity = world.Create();
        world.Set(entity, SceneEntity{record.stableId, record.name});
        for (const SceneComponentRecord &component : record.components) {
            const SceneComponentCodecs::Codec *codec = codecs.Find(component.component);
            if (codec == nullptr) {
                AddProblem(result.problems, scene.file, component.line,
                           std::format("{}: no codec reads it; the component is skipped", component.component));
                continue;
            }
            if (Core::Result<void> loaded = codec->load(component.value, world, entity); !loaded) {
                AddProblem(
                    result.problems, scene.file, component.line,
                    std::format("{}: {}; the component is skipped", component.component, loaded.GetError().message));
            }
        }
        result.entities.push_back(entity);
    }
    for (const SceneSection &section : scene.sections) {
        if (section.name == kEntitiesSection) {
            continue;
        }
        const SceneSectionHandler *handler = sections.Find(section.name);
        if (handler == nullptr) {
            AddProblem(result.problems, scene.file, section.line,
                       std::format("the section {} ({}) is read by no loaded module: kept as it is", section.name,
                                   section.syntax));
            continue;
        }
        if (handler->read) {
            if (Core::Result<void> read = handler->read(section); !read) {
                AddProblem(
                    result.problems, scene.file, section.line,
                    std::format("the section {} ({}): {}", section.name, section.syntax, read.GetError().message));
            }
        }
    }
    return result;
}

CaptureResult CaptureScene(ECS::EntityWorld &world, const SceneComponentCodecs &codecs,
                           const SceneSectionRegistry &sections, const SceneDocument &base) {
    CaptureResult result;
    SceneDocument &scene = result.document;
    scene.format = kSceneFormat;
    scene.file = base.file;
    scene.header = base.header;
    scene.nextStableId = base.nextStableId;

    // The world's entities: those of a scene by stable ID, the others given the next IDs in a fixed order.
    std::vector<ECS::Entity> named;
    std::vector<ECS::Entity> unnamed;
    world.ForEachEntity([&](ECS::Entity entity) {
        const SceneEntity *sceneEntity = world.TryGet<SceneEntity>(entity);
        (sceneEntity != nullptr ? named : unnamed).push_back(entity);
        if (sceneEntity != nullptr && sceneEntity->stableId >= scene.nextStableId) {
            scene.nextStableId = sceneEntity->stableId + 1;
        }
    });
    std::sort(unnamed.begin(), unnamed.end(), [](ECS::Entity a, ECS::Entity b) { return a.Raw() < b.Raw(); });
    for (const ECS::Entity entity : unnamed) {
        const std::uint64_t id = scene.nextStableId++;
        world.Set(entity, SceneEntity{id, std::format("{}{}", kUnnamedEntityPrefix, id)});
        named.push_back(entity);
    }
    std::sort(named.begin(), named.end(), [&](ECS::Entity a, ECS::Entity b) {
        return world.Get<SceneEntity>(a).stableId < world.Get<SceneEntity>(b).stableId;
    });

    std::set<std::string, std::less<>> unsaved;
    for (const ECS::Entity entity : named) {
        const SceneEntity &sceneEntity = world.Get<SceneEntity>(entity);
        SceneEntityRecord record;
        record.stableId = sceneEntity.stableId;
        record.name = sceneEntity.name;
        world.ForEachComponentOf(entity, [&](const ECS::ComponentInfo &info, const void *component) {
            if (info.name == kSceneEntityName) {
                return;
            }
            const SceneComponentCodecs::Codec *codec = codecs.Find(info.name);
            if (codec == nullptr) {
                unsaved.emplace(info.name);
                return;
            }
            record.components.push_back(SceneComponentRecord{std::string(info.name), codec->save(component)});
        });
        std::sort(
            record.components.begin(), record.components.end(),
            [](const SceneComponentRecord &a, const SceneComponentRecord &b) { return a.component < b.component; });
        scene.entities.push_back(std::move(record));
    }
    for (const std::string &component : unsaved) {
        AddProblem(result.problems, scene.file, Content::kNoLine,
                   std::format("{}: no codec saves it; the scene leaves it out", component));
    }

    // The sections: as they were, or as their handlers write them; the entities section first when it is new.
    scene.sections = base.sections;
    const bool hasEntities = std::any_of(scene.sections.begin(), scene.sections.end(),
                                         [](const SceneSection &section) { return section.name == kEntitiesSection; });
    if (!hasEntities) {
        SceneSection entities;
        entities.name = std::string(kEntitiesSection);
        entities.syntax = std::string(kEntitiesSyntax);
        scene.sections.insert(scene.sections.begin(), std::move(entities));
    }
    for (SceneSection &section : scene.sections) {
        const SceneSectionHandler *handler = section.name == kEntitiesSection ? nullptr : sections.Find(section.name);
        if (handler != nullptr && handler->write) {
            if (std::optional<std::string> text = handler->write()) {
                section.text = std::move(*text);
            }
        }
    }
    return result;
}

} // namespace Runic::Scene

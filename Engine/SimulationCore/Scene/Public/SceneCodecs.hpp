#pragma once

// How a component is saved in a scene and read back (SCENE-1), until ECS-3 describes component fields and the
// conversion becomes generic (owner, 17 December 2026). The module that owns a component, or the program that
// composes it, adds its two functions under the component's ECS name:
//
//   codecs.Add<WorldTransform>(kWorldTransformName, SaveTransform, LoadTransform);

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "Entity.hpp"
#include "EntityWorld.hpp"
#include "Result.hpp"
#include "SceneValue.hpp"

namespace Runic::Scene {

class SceneComponentCodecs {
  public:
    template <class T> using SaveFunction = std::function<SceneValue(const T &)>;
    template <class T> using LoadFunction = std::function<Core::Result<T>(const SceneValue &)>;

    // The type-erased pair Scene calls.
    struct Codec {
        std::string component;
        std::function<SceneValue(const void *component)> save;
        // Reads the value and gives the entity the component; fails with why the value is wrong.
        std::function<Core::Result<void>(const SceneValue &, ECS::EntityWorld &, ECS::Entity)> load;
    };

    // Adds a component's pair; false when the component already has one (the first stays).
    template <class T> bool Add(std::string_view component, SaveFunction<T> save, LoadFunction<T> load) {
        Codec codec;
        codec.component = std::string(component);
        codec.save = [save = std::move(save)](const void *value) { return save(*static_cast<const T *>(value)); };
        codec.load = [load = std::move(load)](const SceneValue &value, ECS::EntityWorld &world,
                                              ECS::Entity entity) -> Core::Result<void> {
            Core::Result<T> read = load(value);
            if (!read) {
                return Core::Fail(read.GetError().message);
            }
            world.Set<T>(entity, read.Value());
            return {};
        };
        return AddCodec(std::move(codec));
    }

    const Codec *Find(std::string_view component) const noexcept;
    std::size_t Count() const noexcept { return m_Codecs.size(); }

  private:
    bool AddCodec(Codec codec);
    std::unordered_map<std::string, Codec> m_Codecs;
};

} // namespace Runic::Scene

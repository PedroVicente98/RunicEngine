#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "FrameTime.hpp"
#include "InputMapping.hpp"
#include "Layer.hpp"
#include "Result.hpp"

// The Input layer (CLI-2): the Application layer that owns the client's input contexts. It sits
// below the layers that draw UI (the development overlay, later the game's UI), so it receives only
// what no layer above it handled. Each update it runs the command builders in the order they were
// added, each with the map of its context, then ends the frame of every map: a builder reads the
// actions and pushes the commands they mean into the simulation's command queues
// (Simulation::CommandQueue), the only door input has into the world. It handles no event: layers
// below still see them.
//
// Contexts (RunicDocs › UI, input and animation › Input): each context has its own action map
// (an InputMap), and the layer keeps a stack of active contexts that starts with one. Every context
// in the stack receives every event; priorities and a context that consumes input come later
// without changing this API.

namespace Runic::Client {

inline constexpr std::string_view kInputLayerName = "Input";
// The name of the first context when the program gives none.
inline constexpr std::string_view kFirstInputContextName = "engine:default";

// Reads the actions of this frame and pushes the commands they mean.
using CommandBuilder = std::function<void(const InputMap &map, const Application::FrameTime &time)>;

class InputLayer final : public Application::Layer {
  public:
    explicit InputLayer(std::string_view firstContext = kFirstInputContextName);
    ~InputLayer() override;

    // The first context's map: the bottom of the stack, never popped.
    InputMap &Map() noexcept;
    const InputMap &Map() const noexcept;

    // ---- Contexts ------------------------------------------------------------------------------
    // Pushes a new context on top of the stack, under a unique "namespace:name", and returns its
    // map. It receives events from the next one on.
    Core::Result<InputMap *> PushContext(std::string_view name);
    // Pops the top context, which must be called name; its actions are released and its builders
    // stop. The first context is never popped.
    Core::Result<void> PopContext(std::string_view name);
    // The map of an active context, or null.
    InputMap *FindContext(std::string_view name) noexcept;
    std::size_t ContextCount() const noexcept;

    // A builder, run every update after the ones added before it, with the map of the context
    // called context (empty: the first). The name is for logs. Fails when no such context is
    // active.
    Core::Result<void> AddCommandBuilder(std::string_view name, CommandBuilder builder, std::string_view context = {});

    // Keys and mouse buttons go to every context's map; losing the window's focus releases every
    // action.
    void OnEvent(Application::AppEvent &event) override;
    // The builders, then every map's EndFrame.
    void OnUpdate(const Application::FrameTime &time) override;

  private:
    struct Context {
        std::string name;
        std::unique_ptr<InputMap> map;
    };
    struct Builder {
        std::string name;
        std::string context;
        CommandBuilder build;
    };

    std::vector<Context> m_Contexts; // the stack, first at the bottom
    std::vector<Builder> m_Builders;
};

} // namespace Runic::Client

// The Input layer (InputLayer.hpp): AppEvents into every context's InputMap, then the command
// builders.

#include "InputLayer.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "Assert.hpp"

namespace Runic::Client {

namespace {

constexpr char kNamespaceSeparator = ':';
// The first context sits at the bottom of the stack and is never popped.
constexpr std::size_t kFirstContext = 0;
constexpr std::size_t kOnlyTheFirst = 1;

} // namespace

InputLayer::InputLayer(std::string_view firstContext) : Layer(std::string(kInputLayerName)) {
    m_Contexts.push_back({std::string(firstContext), std::make_unique<InputMap>()});
}

InputLayer::~InputLayer() = default;

InputMap &InputLayer::Map() noexcept { return *m_Contexts[kFirstContext].map; }

const InputMap &InputLayer::Map() const noexcept { return *m_Contexts[kFirstContext].map; }

Core::Result<InputMap *> InputLayer::PushContext(std::string_view name) {
    if (name.find(kNamespaceSeparator) == std::string_view::npos) {
        return Core::Fail(std::format("the input context name '{}' is not namespace:name", name));
    }
    if (FindContext(name) != nullptr) {
        return Core::Fail(std::format("an input context called '{}' is already active", name));
    }
    m_Contexts.push_back({std::string(name), std::make_unique<InputMap>()});
    return m_Contexts.back().map.get();
}

Core::Result<void> InputLayer::PopContext(std::string_view name) {
    if (m_Contexts.size() == kOnlyTheFirst) {
        return Core::Fail(std::format("the first input context '{}' is never popped", name));
    }
    if (m_Contexts.back().name != name) {
        return Core::Fail(
            std::format("the input context '{}' is not the top of the stack ('{}' is)", name, m_Contexts.back().name));
    }
    m_Contexts.back().map->ReleaseAll();
    std::erase_if(m_Builders, [name](const Builder &builder) { return builder.context == name; });
    m_Contexts.pop_back();
    return {};
}

InputMap *InputLayer::FindContext(std::string_view name) noexcept {
    const auto found =
        std::find_if(m_Contexts.begin(), m_Contexts.end(), [name](const Context &c) { return c.name == name; });
    return found == m_Contexts.end() ? nullptr : found->map.get();
}

std::size_t InputLayer::ContextCount() const noexcept { return m_Contexts.size(); }

Core::Result<void> InputLayer::AddCommandBuilder(std::string_view name, CommandBuilder builder,
                                                 std::string_view context) {
    RUNIC_ASSERT(builder != nullptr);
    const std::string_view owner = context.empty() ? std::string_view(m_Contexts[kFirstContext].name) : context;
    if (FindContext(owner) == nullptr) {
        return Core::Fail(std::format("the command builder '{}' names no active input context '{}'", name, owner));
    }
    m_Builders.push_back({std::string(name), std::string(owner), std::move(builder)});
    return {};
}

void InputLayer::OnEvent(Application::AppEvent &event) {
    if (event.handled) {
        return; // a layer above (a UI) kept it
    }
    if (const auto *focus = event.As<Application::WindowFocusEvent>(); focus != nullptr && !focus->focused) {
        // The releases of keys held now may never come: let go of everything.
        for (Context &context : m_Contexts) {
            context.map->ReleaseAll();
        }
        return;
    }
    for (Context &context : m_Contexts) {
        context.map->Feed(event);
    }
}

void InputLayer::OnUpdate(const Application::FrameTime &time) {
    for (const Builder &builder : m_Builders) {
        builder.build(*FindContext(builder.context), time);
    }
    for (Context &context : m_Contexts) {
        context.map->EndFrame();
    }
}

} // namespace Runic::Client

// RunicClient: the Engine's own game-agnostic client (RunicDocs › Repositories, build targets and
// processes › Processes). Engine slices show their client results here; it is never shipped.
//
// Slice 1 (Window and layers): the window layer (WIN-1, SDL3) at the bottom of the stack, and an
// event log layer at the top that writes every key, text, composition, resize, focus and gamepad
// event it receives. Slice 5 (Debug drawing and the overlay): the debug scene layer between them
// draws a lit scene with debug shapes through Runic::Renderer (REN-3, REN-4) and, in development
// builds, pushes the development overlay (DEV-1: F1 overlay, F2 debug shapes, F3 view mode).
//
//   RunicClient                      opens a window; close it to exit with code 0
//   RunicClient --quit-after 60      runs 60 frames and exits (the CTest programs.runic_client,
//                                    on SDL's offscreen driver)
//   RunicClient --headless           opens no window (programs.runic_client_headless)
//   RunicClient --screenshot f.ppm   writes the scene's last frame (no overlay) to f.ppm when it stops
//   RunicClient --text-input         turns text input on over the whole window, so an input
//                                    method's composition and committed text are logged
//   RunicClient --tracy              development builds: starts Tracy, so the Tracy profiler can
//                                    connect on localhost and capture the CPU timeline's zones (DEV-4)
//   RunicClient --moving-entities    slice 8: walkers steered by commands in a local simulation 20 km
//                                    from the world's origin, extracted into the RenderFrame (CLI-1) and
//                                    drawn from it alone through the renderer's presenter (REN-5)
//   RunicClient --walk               slice 10: a capsule walks on terrain 8,600 km from the world's origin under the
//                                    keys (W A S D by place, Shift+W, Space, R): Jolt physics (PHYS-1, PHYS-2), the
//                                    physics bridge (SIM-8) and input mapping (CLI-2)
//   RunicClient --walk --walk-script presses R, Space and R by itself (the CTest programs.runic_client_walk)
//   RunicClient --cooked <folder> [--cooked-spawn -10,1,10] [--walk-script]
//                                    slice 12: the walk on a folder runic-cook wrote: its meshes drawn through the
//                                    renderer in their render cells, the capsule on their cooked collision from the
//                                    spawn point (relative to the first cell's origin), mirrored placements included
//                                    (the CTests programs.runic_client_cooked and
//                                    programs.runic_client_cooked_mirrored)

#include "Application.hpp"
#include "CookedWorld.hpp"
#include "CpuTimeline.hpp"
#include "DebugSceneLayer.hpp"
#include "DebugShapes.hpp"
#include "EntryPoint.hpp"
#include "InputLayer.hpp"
#include "Layer.hpp"
#include "Log.hpp"
#include "MovingEntities.hpp"
#include "PresentationLayer.hpp"
#include "RenderData/RenderFrameExchange.hpp"
#include "SimulationLayer.hpp"
#include "SimulationRuntime.hpp"
#include "SpatialScene.hpp"
#include "WalkScene.hpp"
#include "WindowLayer.hpp"

#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

using namespace Runic::Application;
using Runic::Window::TextInputArea;
using Runic::Window::WindowLayer;
using Runic::Window::WindowLayerSpec;

constexpr const char *kProgramName = "RunicClient";
constexpr const char *kWindowTitle = "RunicClient";
constexpr std::string_view kTextInputFlag = "--text-input";
constexpr std::string_view kTracyFlag = "--tracy";
constexpr std::string_view kMovingEntitiesFlag = "--moving-entities";
constexpr std::string_view kWalkFlag = "--walk";
constexpr std::string_view kWalkScriptFlag = "--walk-script";
constexpr std::string_view kServerViewFlag = "--server-view";
constexpr std::string_view kSpatialFlag = "--spatial";
constexpr std::string_view kCookedFlag = "--cooked";
constexpr std::string_view kCookedSpawnFlag = "--cooked-spawn";
constexpr const char *kCookedLayerName = "engine:cooked_world";
// The swapchain presents with vsync; the loop's own rate is the ceiling when it does not (no GPU).
constexpr std::uint32_t kFramesPerSecond = 60;

// A layer that never attaches, with a reason: how the client stops before its first frame (a cooked folder that
// cannot be read).
class FailedLayer final : public Layer {
  public:
    FailedLayer(const char *name, std::string reason) : Layer(name), m_Reason(std::move(reason)) {}
    Runic::Core::Result<void> OnAttach(LayerContext &) override { return Runic::Core::Fail(m_Reason); }

  private:
    std::string m_Reason;
};

// Logs the events that reach it and handles none, so a close request still stops the client.
class EventLogLayer final : public Layer {
  public:
    EventLogLayer(WindowLayer &window, bool textInput) : Layer("EventLog"), m_Window(window), m_TextInput(textInput) {}

    Runic::Core::Result<void> OnAttach(LayerContext &) override {
        if (m_TextInput && m_Window.GetWindow() != nullptr) {
            const auto size = m_Window.GetWindow()->DrawableSize();
            m_Window.GetWindow()->StartTextInput(
                TextInputArea{0, 0, static_cast<std::int32_t>(size.width), static_cast<std::int32_t>(size.height), 0});
            RUNIC_LOG_INFO("RUNIC: text input on");
        }
        return {};
    }

    void OnEvent(AppEvent &event) override {
        if (const KeyEvent *key = event.As<KeyEvent>()) {
            RUNIC_LOG_INFO("RUNIC: event Key scancode={} key={} modifiers={} {}{}", key->scancode, key->key,
                           key->modifiers, key->pressed ? "down" : "up", key->repeat ? " repeat" : "");
        } else if (const TextInputEvent *text = event.As<TextInputEvent>()) {
            RUNIC_LOG_INFO("RUNIC: event TextInput \"{}\"", text->text.View());
        } else if (const TextEditingEvent *editing = event.As<TextEditingEvent>()) {
            RUNIC_LOG_INFO("RUNIC: event TextEditing \"{}\" cursor={}", editing->text.View(), editing->cursor);
        } else if (const WindowResizeEvent *resize = event.As<WindowResizeEvent>()) {
            RUNIC_LOG_INFO("RUNIC: event WindowResize {}x{}", resize->width, resize->height);
        } else if (const GamepadDeviceEvent *pad = event.As<GamepadDeviceEvent>()) {
            RUNIC_LOG_INFO("RUNIC: event GamepadDevice {} {}", pad->device, pad->connected ? "connected" : "gone");
        } else if (!event.Is<MouseMoveEvent>() && !event.Is<GamepadAxisEvent>()) {
            RUNIC_LOG_INFO("RUNIC: event {}", AppEventName(event));
        }
    }

  private:
    WindowLayer &m_Window;
    bool m_TextInput = false;
};

} // namespace

std::unique_ptr<Application> Runic::Application::CreateApplication(const CommandLine &command) {
    ApplicationSpec spec{kProgramName, LoopPolicy::Fixed(kFramesPerSecond),
                         command.QuitAfterFrames().value_or(ApplicationSpec::kRunUntilStopped)};
    auto application = std::make_unique<Application>(std::move(spec));
    WindowLayerSpec windowSpec;
    windowSpec.window.title = kWindowTitle;
    windowSpec.headless = command.Has(Runic::Window::kHeadlessFlag);
    auto window = std::make_unique<WindowLayer>(std::move(windowSpec));
    WindowLayer &windowLayer = *window;
    application->PushLayer(std::move(window));
    if (command.Has(kMovingEntitiesFlag)) {
        // Slice 8: the world's layers, the Presentation layer that extracts it into frames, and the scene layer that
        // draws the frames alone. The exchange outlives the application, which owns every layer.
        static Runic::RenderData::RenderFrameExchange frames;
        auto runtime = std::make_unique<Runic::Simulation::SimulationRuntime>(Runic::Simulation::SimulationSpec{});
        Runic::Simulation::SimulationRuntime &simulation = *runtime;
        auto presentation = std::make_unique<Runic::Client::PresentationLayer>(
            Runic::Client::PresentationLayerSpec{&frames, &simulation.Entities(), nullptr});
        Runic::Client::PresentationLayer &present = *presentation;
        application->PushLayer(std::make_unique<Runic::Simulation::SimulationLayer>(std::move(runtime)));
        application->PushLayer(std::make_unique<RunicClient::MovingEntitiesLayer>(simulation, present.Camera()));
        present.Extractors().Emplace<Runic::Client::DebugShapeExtractor>(
            std::string(Runic::Client::kDebugShapeExtractorName), simulation.Entities());
        application->PushLayer(std::move(presentation));
        application->PushLayer(std::make_unique<RunicClient::DebugSceneLayer>(windowLayer, &frames));
    } else if (command.Has(kWalkFlag) || command.Has(kCookedFlag)) {
        // Slice 10: the Input layer under the world, so this frame's commands reach this frame's ticks; the walk scene
        // enables physics and adds its systems before the first tick; the frames are drawn alone, as in slice 8.
        // Slice 12: with --cooked, the walk is on a cooked world, whose meshes the scene layer draws.
        static Runic::RenderData::RenderFrameExchange frames;
        static std::optional<RunicClient::CookedWorld> cooked; // outlives the application, as the frames do
        Runic::Math::Vec3 spawn(0.0f);
        if (const auto folder = command.ValueOf(kCookedFlag)) {
            auto loaded = RunicClient::LoadCookedWorld(std::string(*folder));
            if (!loaded) {
                application->PushLayer(std::make_unique<FailedLayer>(kCookedLayerName, loaded.GetError().message));
                return application;
            }
            cooked = std::move(loaded.Value());
            if (const auto text = command.ValueOf(kCookedSpawnFlag)) {
                const auto parsed = RunicClient::ParseVector(*text);
                if (!parsed.has_value()) {
                    application->PushLayer(std::make_unique<FailedLayer>(
                        kCookedLayerName, std::format("{} {} is not x,y,z", kCookedSpawnFlag, *text)));
                    return application;
                }
                spawn = *parsed;
            }
        }
        const RunicClient::CookedWorld *world = cooked.has_value() ? &*cooked : nullptr;
        auto input = std::make_unique<Runic::Client::InputLayer>();
        Runic::Client::InputLayer &inputLayer = *input;
        application->PushLayer(std::move(input));
        auto runtime = std::make_unique<Runic::Simulation::SimulationRuntime>(Runic::Simulation::SimulationSpec{});
        Runic::Simulation::SimulationRuntime &simulation = *runtime;
        auto presentation = std::make_unique<Runic::Client::PresentationLayer>(
            Runic::Client::PresentationLayerSpec{&frames, &simulation.Entities(), nullptr});
        Runic::Client::PresentationLayer &present = *presentation;
        application->PushLayer(std::make_unique<Runic::Simulation::SimulationLayer>(std::move(runtime)));
        auto walk =
            std::make_unique<RunicClient::WalkSceneLayer>(simulation, present.Camera(), inputLayer, world, spawn);
        walk->RegisterExtractors(present.Extractors(), frames.Meshes());
        walk->SetServerView(command.Has(kServerViewFlag));
        present.Extractors().Emplace<Runic::Client::DebugShapeExtractor>(
            std::string(Runic::Client::kDebugShapeExtractorName), simulation.Entities());
        application->PushLayer(std::move(walk));
        application->PushLayer(std::move(presentation));
        auto scene = std::make_unique<RunicClient::DebugSceneLayer>(windowLayer, &frames);
        scene->SetCookedWorld(world);
        application->PushLayer(std::move(scene));
    } else if (command.Has(kSpatialFlag)) {
        // Slice 14: the spatial index and volumes of a local simulation, drawn as the walk is (no input, no physics).
        static Runic::RenderData::RenderFrameExchange frames;
        auto runtime = std::make_unique<Runic::Simulation::SimulationRuntime>(Runic::Simulation::SimulationSpec{});
        Runic::Simulation::SimulationRuntime &simulation = *runtime;
        auto presentation = std::make_unique<Runic::Client::PresentationLayer>(
            Runic::Client::PresentationLayerSpec{&frames, &simulation.Entities(), nullptr});
        application->PushLayer(std::make_unique<Runic::Simulation::SimulationLayer>(std::move(runtime)));
        auto spatial = std::make_unique<RunicClient::SpatialSceneLayer>(simulation, presentation->Camera());
        spatial->RegisterExtractors(presentation->Extractors());
        application->PushLayer(std::move(spatial));
        application->PushLayer(std::move(presentation));
        application->PushLayer(std::make_unique<RunicClient::DebugSceneLayer>(windowLayer, &frames));
    } else {
        application->PushLayer(std::make_unique<RunicClient::DebugSceneLayer>(windowLayer));
    }
    application->PushLayer(std::make_unique<EventLogLayer>(windowLayer, command.Has(kTextInputFlag)));
    if ((command.Has(kWalkFlag) || command.Has(kCookedFlag)) && command.Has(kWalkScriptFlag)) {
        application->PushLayer(std::make_unique<RunicClient::WalkScriptLayer>());
    }
    if (command.Has(kTracyFlag)) {
        if (Runic::Core::CpuTimeline::StartTracy()) {
            RUNIC_LOG_INFO("RUNIC: Tracy started: connect the Tracy profiler on localhost");
        } else {
            RUNIC_LOG_WARNING("RUNIC: {} needs a development build", kTracyFlag);
        }
    }
    RUNIC_LOG_INFO("RUNIC: {} started", kProgramName);
    return application;
}

RUNIC_ENTRY_POINT()

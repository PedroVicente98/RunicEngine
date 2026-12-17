#pragma once

// Slice 8 (Moving entities): walkers patrol squares on a plane, steered only through a command queue. A driver at
// 20 Hz decides where each walker heads and queues a Steer command; the Commands phase applies it; the Movement phase
// moves the walker; the Presentation layer (CLI-1) extracts every entity as a debug shape into the RenderFrame, and
// the debug scene layer hands that frame to Runic::Renderer's presenter (REN-5), which draws it and nothing else. The
// scene stands 20 km from the world's origin, so what is drawn there proves the camera-relative cells. The layer also
// flies the camera around the plane. Neutral content: engine: names only.

#include <memory>
#include <string_view>

#include "ClientCamera.hpp"
#include "FrameTime.hpp"
#include "Layer.hpp"
#include "SimulationRuntime.hpp"
#include "WorldSpace.hpp"

namespace RunicClient {

inline constexpr std::string_view kMovingEntitiesLayerName = "engine:moving_entities";

// Where the scene stands: 20 km out on x, 15 km on z.
inline constexpr Runic::Core::WorldPosition kMovingSceneCenter{20'000.0, 0.0, -15'000.0};

class MovingEntitiesLayer final : public Runic::Application::Layer {
  public:
    // runtime: the local simulation, owned by the Simulation layer below this one; camera: the Presentation layer's,
    // above. Both outlive this layer.
    MovingEntitiesLayer(Runic::Simulation::SimulationRuntime &runtime, Runic::Client::ClientCamera &camera);
    ~MovingEntitiesLayer() override;

    // Moves the camera along its orbit.
    void OnUpdate(const Runic::Application::FrameTime &time) override;
    // Logs what the walkers did.
    void OnDetach() override;

  private:
    struct State;
    std::unique_ptr<State> m_State;
};

} // namespace RunicClient

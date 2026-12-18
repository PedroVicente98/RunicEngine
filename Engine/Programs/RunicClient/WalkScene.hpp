#pragma once

// Slice 10 (Physics): a capsule walks on static terrain 8,600 km from the world's origin under keyboard control. The
// terrain is a Jolt mesh far out; the capsule is a physics character (PHYS-2) that the physics bridge keeps in step
// with its entity (SIM-8); keys become actions in the Input layer (CLI-2), a command builder turns the actions into
// walk commands, and the Commands phase hands them to the character. The camera follows the capsule; the terrain is
// drawn as debug triangles and everything else as debug shapes, from the RenderFrame alone. Neutral content: engine:
// names only. Slice 12: given a cooked world (--cooked), the capsule walks on its cooked collision instead, from a
// spawn point relative to its first cell, and the cooked meshes are drawn by the scene layer.
//
//   W A S D     walk, relative to the camera (by place: Z Q S D on AZERTY)     Shift+W   run (its own action)
//   Space       jump                                                         R         walk on its own, on and off
//   left click  mark (logged)

#include <cstdint>
#include <memory>
#include <string_view>

#include "ClientCamera.hpp"
#include "ExtractorRegistry.hpp"
#include "FrameTime.hpp"
#include "InputLayer.hpp"
#include "Layer.hpp"
#include "Math.hpp"
#include "RenderData/DebugMeshes.hpp"
#include "SimulationRuntime.hpp"

namespace RunicClient {

struct CookedWorld;

inline constexpr std::string_view kWalkSceneLayerName = "engine:walk_scene";
inline constexpr std::string_view kWalkScriptLayerName = "engine:walk_script";
inline constexpr std::string_view kTerrainExtractorName = "engine:demo_terrain";
inline constexpr std::string_view kPhysicsGeometryExtractorName = "engine:demo_physics_geometry";

class WalkSceneLayer final : public Runic::Application::Layer {
  public:
    // runtime: the local simulation (physics is enabled on it here); camera: the Presentation layer's; input: the
    // Input layer, whose first context gets the scene's actions and preset and which runs its command builder. All
    // outlive this layer. cooked: nullptr walks on the built-in terrain; otherwise on the cooked world's bodies, from
    // spawn (relative to its first cell's origin); it outlives this layer.
    WalkSceneLayer(Runic::Simulation::SimulationRuntime &runtime, Runic::Client::ClientCamera &camera,
                   Runic::Client::InputLayer &input, const CookedWorld *cooked = nullptr,
                   Runic::Math::Vec3 spawn = Runic::Math::Vec3(0.0f));
    ~WalkSceneLayer() override;

    // Registers the terrain extractor (the terrain's triangles and the controls above the capsule) and, slice 11, the
    // physics geometry extractor (Physics' own view of the bodies and the capsule near the camera, the terrain as a
    // cached mesh in meshes, the frame exchange's library) on the Presentation layer's registry.
    void RegisterExtractors(Runic::Client::ExtractorRegistry &registry, Runic::RenderData::DebugMeshLibrary &meshes);

    // Slice 11: "See what the server sees" (the collision over everything, not depth-tested), a switch in the overlay.
    void SetServerView(bool on) noexcept;
    void OnDevUI() override;

    // Logs what the capsule did.
    void OnDetach() override;

    struct State; // the scene's own, defined in WalkScene.cpp

  private:
    std::unique_ptr<State> m_State;
};

// Presses keys at fixed frames as the window would, for the walk's CTest: R (walk on its own), Space (jump), then R
// again (stop). It sits at the top of the stack, so its events pass through every layer like a player's.
class WalkScriptLayer final : public Runic::Application::Layer {
  public:
    WalkScriptLayer();
    Runic::Core::Result<void> OnAttach(Runic::Application::LayerContext &context) override;
    void OnUpdate(const Runic::Application::FrameTime &time) override;

  private:
    Runic::Application::LayerContext *m_Context = nullptr;
};

} // namespace RunicClient

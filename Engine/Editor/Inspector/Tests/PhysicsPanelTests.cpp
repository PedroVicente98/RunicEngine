// EDT-3: the Physics Panel draws the model's model inside the editor's shell. Bodies are selectable with their
// properties: through the list or through a pick the viewport turns into a ray.

#include "PhysicsPanel.hpp"

#include <gtest/gtest.h>

#include <imgui.h>

#include "PhysicsBridge.hpp"
#include "SimulationRuntime.hpp"
#include "WorldComponents.hpp"

using namespace Runic;
using namespace Runic::Inspector;
using Core::WorldPosition;
using Math::Vec3;

namespace {

const WorldPosition kFarAway{5'000'000.0, 120.0, -7'000'000.0};

// Two static boxes 8,600 km out, each an entity's.
struct World {
    Simulation::SimulationRuntime runtime;
    Physics::BodyHandle first;
    Physics::BodyHandle second;

    World() {
        Simulation::PhysicsBridge &bridge = runtime.EnablePhysics();
        Physics::PhysicsWorld &physics = bridge.World();
        Physics::BodyDesc desc;
        desc.shape = physics.AddShape("engine:test_box", Physics::BoxShape(Vec3(1.0f))).Value();
        desc.layer = physics.Layers().Find(Physics::kStaticLayerName);
        ECS::Entity a = runtime.Entities().Create();
        runtime.Entities().Set(a, Spatial::WorldTransform{kFarAway, Spatial::kNoRotation});
        bridge.AddBody(a, desc);
        ECS::Entity b = runtime.Entities().Create();
        runtime.Entities().Set(
            b, Spatial::WorldTransform{{kFarAway.x + 5.0, kFarAway.y, kFarAway.z}, Spatial::kNoRotation});
        bridge.AddBody(b, desc);
        for (int i = 0; i < 4; ++i) {
            runtime.RunMasterTick();
        }
        first = runtime.Entities().Get<Simulation::PhysicsBody>(a).handle;
        second = runtime.Entities().Get<Simulation::PhysicsBody>(b).handle;
    }
};

// Runs one ImGui frame with the panel drawn in a window, as the shell does.
void DrawOnce(PhysicsPanel &panel) {
    ImGui::NewFrame();
    ImGui::Begin("engine:test_window");
    panel.Draw();
    ImGui::End();
    ImGui::EndFrame();
}

class PhysicsPanelTest : public ::testing::Test {
  protected:
    void SetUp() override {
        m_Context = ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.DisplaySize = ImVec2(800.0f, 600.0f);
        io.DeltaTime = 1.0f / 60.0f;
        // No renderer backend: say the renderer takes textures, so ImGui builds the font atlas as it needs it.
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.IniFilename = nullptr; // no imgui.ini left where the tests run
    }
    void TearDown() override { ImGui::DestroyContext(m_Context); }

  private:
    ImGuiContext *m_Context = nullptr;
};

} // namespace

TEST_F(PhysicsPanelTest, IsAnEngineInspectionPanel) {
    World world;
    PhysicsPanelModel model(world.runtime);
    PhysicsPanel panel(model, [] { return kFarAway; });
    EXPECT_EQ(panel.Spec().id, kPhysicsPanelId);
    EXPECT_EQ(panel.Spec().title, kPhysicsPanelTitle);
    EXPECT_EQ(panel.Spec().slot, EditorUI::DockSlot::Right);
    EXPECT_TRUE(panel.ServerViewOn());
    EXPECT_TRUE(panel.ServerView().overVisuals);
}

TEST_F(PhysicsPanelTest, ListsTheBodiesNearTheCamera) {
    World world;
    PhysicsPanelModel model(world.runtime);
    WorldPosition camera = kFarAway;
    PhysicsPanel panel(model, [&camera] { return camera; });
    DrawOnce(panel);
    EXPECT_EQ(panel.ListedBodies(), 2u);
    camera = {0.0, 0.0, 0.0}; // 8,600 km away from both
    DrawOnce(panel);
    EXPECT_EQ(panel.ListedBodies(), 0u);
}

TEST_F(PhysicsPanelTest, APickInTheViewportSelectsTheBody) {
    World world;
    PhysicsPanelModel model(world.runtime);
    PhysicsPanel panel(model, [] { return kFarAway; });
    // A click selects by default; turned off, the "Pick a body" button arms one click.
    EXPECT_TRUE(panel.ClickSelects());
    EXPECT_TRUE(panel.IsPicking());
    panel.SetClickSelects(false);
    EXPECT_FALSE(panel.IsPicking());
    panel.StartPick();
    EXPECT_TRUE(panel.IsPicking());
    // The viewport's click: a ray straight down onto the second box.
    const Physics::BodyHandle picked =
        model.Pick({kFarAway.x + 5.0, kFarAway.y + 20.0, kFarAway.z}, Vec3(0.0f, -1.0f, 0.0f));
    panel.FinishPick(picked);
    EXPECT_FALSE(panel.IsPicking());
    EXPECT_EQ(model.Selected(), world.second);
    // The selection's properties are what the panel draws.
    DrawOnce(panel);
    EXPECT_FALSE(model.Inspect(model.Selected()).properties.empty());
    // A click that meets nothing clears the selection.
    panel.StartPick();
    panel.FinishPick({});
    EXPECT_FALSE(model.Selected().IsValid());
    // With a click selecting, every click picks and picking stays on.
    panel.SetClickSelects(true);
    panel.FinishPick(picked);
    EXPECT_TRUE(panel.IsPicking());
    EXPECT_EQ(model.Selected(), world.second);
}

// CLI-2: input mapping, actions and the command builder. Key presses become movement commands; a
// modifier plus a key is its own action; input a layer above handled (a UI) never reaches the
// actions. Keys are bound by place or by letter; contexts stack, starting with one.

#include "InputLayer.hpp"
#include "InputMapping.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "CommandLine.hpp"
#include "CommandQueue.hpp"
#include "LayerStack.hpp"
#include "SimulationRuntime.hpp"

namespace Math = Runic::Math;

using namespace Runic;
using namespace Runic::Client;
using Application::AppEvent;
using Application::KeyEvent;
using Application::kModifierShift;
using Application::MouseButton;
using Application::MouseButtonEvent;

namespace {

// Keys as the window layer reports them: the key's place (its scancode, the USB usage named after
// the US layout) and the letter it types in the current layout (its key code).
struct TestKey {
    std::uint32_t scancode;
    std::uint32_t letter;
};
constexpr TestKey kKeyW{26, 'w'};
constexpr TestKey kKeyA{4, 'a'};
constexpr TestKey kKeyS{22, 's'};
constexpr TestKey kKeyD{7, 'd'};
constexpr TestKey kKeyQ{20, 'q'};
constexpr TestKey kKeyE{8, 'e'};
constexpr TestKey kKey1{30, '1'};
constexpr TestKey kKeyI{12, 'i'};

constexpr InputKey Place(TestKey key) { return KeyInput(key.scancode); }

AppEvent Press(TestKey key, std::uint32_t modifiers = Application::kNoModifiers) {
    return AppEvent{KeyEvent{key.letter, modifiers, true, false, key.scancode}};
}
AppEvent Release(TestKey key, std::uint32_t modifiers = Application::kNoModifiers) {
    return AppEvent{KeyEvent{key.letter, modifiers, false, false, key.scancode}};
}
AppEvent Repeat(TestKey key) {
    return AppEvent{KeyEvent{key.letter, Application::kNoModifiers, true, true, key.scancode}};
}

// The movement actions on W, A, S and D, in a preset.
void AddWalking(InputMap &map, MovementActions &move) {
    move.forward = map.AddAction("engine:test_forward").Value();
    move.back = map.AddAction("engine:test_back").Value();
    move.left = map.AddAction("engine:test_left").Value();
    move.right = map.AddAction("engine:test_right").Value();
    InputPreset preset{"engine:test_wasd",
                       {Bind(move.forward, Place(kKeyW)), Bind(move.back, Place(kKeyS)), Bind(move.left, Place(kKeyA)),
                        Bind(move.right, Place(kKeyD))}};
    ASSERT_TRUE(map.AddPreset(preset).HasValue());
    ASSERT_TRUE(map.UsePreset("engine:test_wasd").HasValue());
}

// A command the test's world takes: walk this way.
struct WalkCommand {
    Math::Vec3 direction{0.0f};
};

// A LayerContext that only counts what layers ask of it.
class QuietContext final : public Application::LayerContext {
  public:
    const Application::CommandLine &Command() const override { return m_Command; }
    std::uint64_t FramesRun() const override { return 0; }
    void PostEvent(const AppEvent &) override {}
    void RequestStop(int) override {}
    Runic::Core::Result<void> PostToMainThread(Runic::Core::Task) override { return {}; }
    void PushLayer(std::unique_ptr<Application::Layer>) override {}
    void PushOverlay(std::unique_ptr<Application::Layer>) override {}
    void PopLayer(const Application::Layer &) override {}
    void ReplaceLayer(const Application::Layer &, std::unique_ptr<Application::Layer>) override {}

  private:
    Application::CommandLine m_Command;
};

// A layer that stands for a UI above the Input layer (the overlay's, a game's): it handles the key
// it owns.
class KeyTakingLayer final : public Application::Layer {
  public:
    explicit KeyTakingLayer(TestKey key) : Layer("engine:test_ui"), m_Key(key) {}
    void OnEvent(AppEvent &event) override {
        if (const auto *key = event.As<KeyEvent>(); key != nullptr && key->scancode == m_Key.scancode) {
            event.handled = true;
        }
    }

  private:
    TestKey m_Key;
};

} // namespace

TEST(InputMapping, KeyPressesBecomeMovementCommands) {
    // The Input layer's builder turns the movement actions into a command each update; the
    // simulation applies it in its Commands phase.
    Simulation::SimulationRuntime runtime;
    Simulation::CommandQueue<WalkCommand> walks(runtime, "engine:test_walks");
    std::vector<Math::Vec3> applied;
    runtime.AddSystem({"engine:test_apply_walks", Simulation::ScheduleSlot::Hz30Realtime,
                       [&](const Simulation::TickContext &) {
                           walks.Drain(
                               [&](const WalkCommand &walk) { applied.push_back(walk.direction); });
                       },
                       Simulation::RealtimePhase::Commands});

    InputLayer input;
    MovementActions move;
    AddWalking(input.Map(), move);
    // The camera looks along +X from the west: forward is +X, right is +Z.
    const Core::WorldPosition eye{-10.0, 5.0, 0.0};
    const Core::WorldPosition target{0.0, 0.0, 0.0};
    ASSERT_TRUE(input
                    .AddCommandBuilder("engine:test_walk",
                                       [&](const InputMap &map, const Application::FrameTime &) {
                                           walks.Push({WorldMovement(MovementDirection(map, move), eye, target)});
                                       })
                    .HasValue());

    AppEvent forward = Press(kKeyW);
    input.OnEvent(forward);
    input.OnUpdate({});
    AppEvent right = Press(kKeyD);
    input.OnEvent(right);
    input.OnUpdate({});
    AppEvent stop = Release(kKeyW);
    input.OnEvent(stop);
    AppEvent stopToo = Release(kKeyD);
    input.OnEvent(stopToo);
    input.OnUpdate({});
    runtime.RunMasterTick(); // the realtime slot runs on master tick 0

    ASSERT_EQ(applied.size(), 3u);
    EXPECT_NEAR(applied[0].x, 1.0f, 1e-5f); // W: forward, +X
    EXPECT_NEAR(applied[0].z, 0.0f, 1e-5f);
    const float diagonal = 1.0f / std::sqrt(2.0f);
    EXPECT_NEAR(applied[1].x, diagonal, 1e-5f); // W and D: forward and right, length 1
    EXPECT_NEAR(applied[1].z, diagonal, 1e-5f);
    EXPECT_NEAR(applied[1].y, 0.0f, 1e-6f);
    EXPECT_EQ(applied[2], Math::Vec3(0.0f)); // released: stand
}

TEST(InputMapping, AModifierPlusAKeyMapsToItsOwnAction) {
    InputMap map;
    MovementActions move;
    AddWalking(map, move);
    const ActionId first = map.AddAction("engine:test_skill_1").Value();
    const ActionId sixth = map.AddAction("engine:test_skill_6").Value();
    InputPreset skills{
        "engine:test_skills",
        {Bind(first, Place(kKey1)), Bind(sixth, Place(kKey1), kModifierShift), Bind(move.forward, Place(kKeyW))}};
    ASSERT_TRUE(map.AddPreset(skills).HasValue());
    ASSERT_TRUE(map.UsePreset("engine:test_skills").HasValue());

    map.Feed(Press(kKey1, kModifierShift));
    EXPECT_TRUE(map.WasPressed(sixth));
    EXPECT_FALSE(map.WasPressed(first)); // the more specific binding wins
    map.Feed(Release(kKey1, kModifierShift));
    map.EndFrame();

    map.Feed(Press(kKey1));
    EXPECT_TRUE(map.WasPressed(first));
    EXPECT_FALSE(map.WasPressed(sixth));
    map.Feed(Release(kKey1));
    map.EndFrame();

    // Nothing binds Shift+W: W walks with Shift held.
    map.Feed(Press(kKeyW, kModifierShift));
    EXPECT_TRUE(map.IsHeld(move.forward));
}

TEST(InputMapping, AChordIsItsOwnActionAndNotAlsoItsKeys) {
    InputMap map;
    const ActionId q = map.AddAction("engine:test_q").Value();
    const ActionId e = map.AddAction("engine:test_e").Value();
    const ActionId both = map.AddAction("engine:test_q_and_e").Value();
    const std::array<InputKey, 2> chord{Place(kKeyQ), Place(kKeyE)};
    ASSERT_TRUE(
        map.AddPreset({"engine:test_chords", {Bind(q, Place(kKeyQ)), Bind(e, Place(kKeyE)), Chord(both, chord)}})
            .HasValue());
    ASSERT_TRUE(map.UsePreset("engine:test_chords").HasValue());

    map.Feed(Press(kKeyQ));
    EXPECT_TRUE(map.IsHeld(q));
    map.Feed(Press(kKeyE)); // the chord completes: it takes over from Q
    EXPECT_TRUE(map.IsHeld(both));
    EXPECT_FALSE(map.IsHeld(q));
    EXPECT_TRUE(map.WasReleased(q));
    EXPECT_FALSE(map.WasPressed(e));
    map.Feed(Release(kKeyQ)); // E alone again
    EXPECT_FALSE(map.IsHeld(both));
    EXPECT_TRUE(map.IsHeld(e));
}

TEST(InputMapping, ATapShorterThanAFrameIsNotLostAndRepeatsAreNotPresses) {
    InputMap map;
    MovementActions move;
    AddWalking(map, move);
    map.Feed(Press(kKeyW));
    map.Feed(Release(kKeyW));
    EXPECT_FALSE(map.IsHeld(move.forward));
    EXPECT_EQ(map.Presses(move.forward), 1u);
    EXPECT_EQ(map.Releases(move.forward), 1u);
    map.EndFrame();
    EXPECT_EQ(map.Presses(move.forward), 0u);

    map.Feed(Press(kKeyW));
    map.Feed(Repeat(kKeyW)); // a repeat
    map.Feed(Repeat(kKeyW));
    EXPECT_EQ(map.Presses(move.forward), 1u);
    EXPECT_TRUE(map.IsHeld(move.forward));
}

TEST(InputMapping, MouseButtonsBindLikeKeys) {
    InputMap map;
    const ActionId attack = map.AddAction("engine:test_attack").Value();
    const ActionId heavy = map.AddAction("engine:test_heavy_attack").Value();
    ASSERT_TRUE(map.AddPreset({"engine:test_mouse",
                               {Bind(attack, MouseInput(MouseButton::Left)),
                                Bind(heavy, MouseInput(MouseButton::Left), kModifierShift)}})
                    .HasValue());
    ASSERT_TRUE(map.UsePreset("engine:test_mouse").HasValue());
    map.Feed(AppEvent{MouseButtonEvent{MouseButton::Left, true, 10.0f, 10.0f, kModifierShift}});
    EXPECT_TRUE(map.IsHeld(heavy));
    EXPECT_FALSE(map.IsHeld(attack));
    map.Feed(AppEvent{MouseButtonEvent{MouseButton::Left, false, 10.0f, 10.0f, kModifierShift}});
    EXPECT_FALSE(map.IsHeld(heavy));
}

TEST(InputMapping, InputALayerAboveHandledNeverReachesTheActions) {
    // A layer above the Input layer that handles an event (the overlay's UI, a game's) keeps it
    // from the actions.
    Application::LayerStack stack;
    auto owned = std::make_unique<InputLayer>();
    InputLayer &input = *owned;
    MovementActions move;
    AddWalking(input.Map(), move);
    stack.PushLayer(std::move(owned));
    stack.PushLayer(std::make_unique<KeyTakingLayer>(kKeyS)); // the "UI" takes S
    QuietContext context;
    ASSERT_TRUE(stack.ApplyPendingChanges(context).HasValue());

    AppEvent taken = Press(kKeyS);
    stack.DispatchEvent(taken);
    AppEvent reaching = Press(kKeyW);
    stack.DispatchEvent(reaching);
    EXPECT_FALSE(input.Map().IsHeld(move.back));
    EXPECT_TRUE(input.Map().IsHeld(move.forward));
    stack.DetachAll();
}

TEST(InputMapping, LosingFocusReleasesEveryAction) {
    InputLayer input;
    MovementActions move;
    AddWalking(input.Map(), move);
    AppEvent forward = Press(kKeyW);
    input.OnEvent(forward);
    input.OnUpdate({});
    AppEvent unfocused{Application::WindowFocusEvent{false}};
    input.OnEvent(unfocused);
    EXPECT_FALSE(input.Map().IsHeld(move.forward));
    EXPECT_TRUE(input.Map().WasReleased(move.forward));
    // The release the window never saw never comes; pressing W again is a new press.
    AppEvent again = Press(kKeyW);
    input.OnEvent(again);
    EXPECT_TRUE(input.Map().WasPressed(move.forward));
}

TEST(InputMapping, PresetsAreTheGamesAndAreChecked) {
    InputMap map;
    MovementActions move;
    AddWalking(map, move);
    EXPECT_FALSE(map.AddAction("engine:test_forward").HasValue()); // taken
    EXPECT_FALSE(map.AddAction("forward").HasValue());             // no namespace
    EXPECT_EQ(map.FindAction("engine:test_back"), move.back);
    EXPECT_EQ(map.ActionName(move.left), "engine:test_left");

    EXPECT_FALSE(map.AddPreset({"engine:test_wasd", {}}).HasValue()); // taken
    EXPECT_FALSE(map.AddPreset({"engine:test_ghost", {Bind(ActionId(99), Place(kKeyW))}}).HasValue()); // no such action
    InputBinding empty;
    empty.action = move.forward;
    EXPECT_FALSE(map.AddPreset({"engine:test_empty", {empty}}).HasValue()); // no key
    const std::array<InputKey, 2> twice{Place(kKeyW), Place(kKeyW)};
    EXPECT_FALSE(map.AddPreset({"engine:test_twice", {Chord(move.forward, twice)}}).HasValue());
    EXPECT_FALSE(map.UsePreset("engine:test_missing").HasValue());

    // Another preset: the keys of a left-handed player (any keys the Game picks).
    ASSERT_TRUE(map.AddPreset({"engine:test_left_handed", {Bind(move.forward, Place(kKeyI))}}).HasValue());
    map.Feed(Press(kKeyW));
    ASSERT_TRUE(map.IsHeld(move.forward));
    ASSERT_TRUE(map.UsePreset("engine:test_left_handed").HasValue());
    EXPECT_FALSE(map.IsHeld(move.forward)); // switching releases everything
    EXPECT_EQ(map.ActivePreset(), "engine:test_left_handed");
    map.Feed(Press(kKeyI));
    EXPECT_TRUE(map.IsHeld(move.forward));
}

TEST(InputMapping, MovementFollowsTheCamerasHeading) {
    InputMap map;
    MovementActions move;
    AddWalking(map, move);
    map.Feed(Press(kKeyW));
    map.Feed(Press(kKeyA));
    const Math::Vec2 asked = MovementDirection(map, move);
    EXPECT_NEAR(asked.x, -1.0f / std::sqrt(2.0f), 1e-6f); // left
    EXPECT_NEAR(asked.y, 1.0f / std::sqrt(2.0f), 1e-6f);  // and forward
    map.Feed(Press(kKeyS));                               // forward and back cancel
    EXPECT_EQ(MovementDirection(map, move), Math::Vec2(-1.0f, 0.0f));

    // A camera far out looking along -Z: forward is -Z, right is +X.
    const Core::WorldPosition eye{5'000'000.0, 10.0, -7'000'000.0};
    const Core::WorldPosition target{5'000'000.0, 0.0, -7'000'010.0};
    const Math::Vec3 forward = WorldMovement(Math::Vec2(0.0f, 1.0f), eye, target);
    EXPECT_NEAR(forward.z, -1.0f, 1e-6f);
    const Math::Vec3 right = WorldMovement(Math::Vec2(1.0f, 0.0f), eye, target);
    EXPECT_NEAR(right.x, 1.0f, 1e-6f);
    EXPECT_EQ(WorldMovement(Math::Vec2(0.0f), eye, target), Math::Vec3(0.0f));
}

TEST(InputMapping, AKeyIsBoundByItsPlaceWhateverTheLayout) {
    InputMap map;
    MovementActions move;
    AddWalking(map, move);
    // On a French (AZERTY) keyboard the key in W's US place types z: it still walks forward.
    constexpr TestKey kAzertyZ{kKeyW.scancode, 'z'};
    map.Feed(Press(kAzertyZ));
    EXPECT_TRUE(map.IsHeld(move.forward));
    map.Feed(Release(kAzertyZ));
    EXPECT_FALSE(map.IsHeld(move.forward));
    // The key that types w there sits in Z's US place, which nothing binds.
    constexpr TestKey kAzertyW{29, 'w'};
    map.Feed(Press(kAzertyW));
    EXPECT_FALSE(map.IsHeld(move.forward));
}

TEST(InputMapping, ABindingMayAskForTheLetterInstead) {
    InputMap map;
    const ActionId inventory = map.AddAction("engine:test_inventory").Value();
    ASSERT_TRUE(map.AddPreset({"engine:test_letters", {Bind(inventory, LetterInput(kKeyI.letter))}}).HasValue());
    ASSERT_TRUE(map.UsePreset("engine:test_letters").HasValue());
    map.Feed(Press(kKeyI));
    EXPECT_TRUE(map.IsHeld(inventory));
    map.Feed(Release(kKeyI));
    EXPECT_FALSE(map.IsHeld(inventory));
    // On a layout that puts i somewhere else, the letter follows it.
    constexpr TestKey kElsewhere{kKeyQ.scancode, kKeyI.letter};
    map.Feed(Press(kElsewhere));
    EXPECT_TRUE(map.IsHeld(inventory));
    // Its release lets go of the letter it typed when pressed, even if the layout changed since.
    map.Feed(Release(TestKey{kKeyQ.scancode, kKeyQ.letter}));
    EXPECT_FALSE(map.IsHeld(inventory));
}

TEST(InputMapping, ContextsStackStartingWithOne) {
    InputLayer input("engine:test_walk_context");
    EXPECT_EQ(input.ContextCount(), 1u);
    EXPECT_EQ(input.FindContext("engine:test_walk_context"), &input.Map());
    MovementActions move;
    AddWalking(input.Map(), move);

    Core::Result<InputMap *> pushed = input.PushContext("engine:test_menu");
    ASSERT_TRUE(pushed.HasValue());
    InputMap &menu = *pushed.Value();
    EXPECT_EQ(input.ContextCount(), 2u);
    EXPECT_FALSE(input.PushContext("engine:test_menu").HasValue()); // the name is taken
    EXPECT_FALSE(input.PushContext("menu").HasValue());             // no namespace
    const ActionId close = menu.AddAction("engine:test_close").Value();
    ASSERT_TRUE(menu.AddPreset({"engine:test_menu_keys", {Bind(close, Place(kKeyE))}}).HasValue());
    ASSERT_TRUE(menu.UsePreset("engine:test_menu_keys").HasValue());

    // Each builder reads the map of its own context.
    int walkBuilds = 0;
    int closes = 0;
    ASSERT_TRUE(input
                    .AddCommandBuilder("engine:test_walk",
                                       [&](const InputMap &map, const Application::FrameTime &) {
                                           walkBuilds += map.IsHeld(move.forward) ? 1 : 0;
                                       })
                    .HasValue());
    ASSERT_TRUE(
        input
            .AddCommandBuilder(
                "engine:test_close",
                [&](const InputMap &map, const Application::FrameTime &) { closes += map.WasPressed(close) ? 1 : 0; },
                "engine:test_menu")
            .HasValue());
    EXPECT_FALSE(
        input
            .AddCommandBuilder(
                "engine:test_ghost", [](const InputMap &, const Application::FrameTime &) {}, "engine:test_missing")
            .HasValue());

    // Every context in the stack receives every event.
    AppEvent forward = Press(kKeyW);
    input.OnEvent(forward);
    AppEvent closing = Press(kKeyE);
    input.OnEvent(closing);
    input.OnUpdate({});
    EXPECT_EQ(walkBuilds, 1);
    EXPECT_EQ(closes, 1);

    // Popping the top context releases its actions and stops its builders; the first stays.
    EXPECT_FALSE(input.PopContext("engine:test_walk_context").HasValue()); // not the top
    ASSERT_TRUE(input.PopContext("engine:test_menu").HasValue());
    EXPECT_EQ(input.ContextCount(), 1u);
    EXPECT_EQ(input.FindContext("engine:test_menu"), nullptr);
    input.OnUpdate({});
    EXPECT_EQ(closes, 1);
    EXPECT_EQ(walkBuilds, 2);
    EXPECT_FALSE(input.PopContext("engine:test_walk_context").HasValue()); // never the first
}

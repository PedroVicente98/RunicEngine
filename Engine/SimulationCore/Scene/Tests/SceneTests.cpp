// SCENE-1's Done when: loading and saving returns the same file; simulating from the copy gives the same result as
// from the original; an unknown section survives a save. Also stable IDs, the section registry and the problems a
// scene can have, each with its source.

#include "Scene.hpp"

#include "EntityWorld.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Scene;

namespace {

struct TestPosition {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};
struct TestSpin {
    float rate = 0.0f;
    float angle = 0.0f;
};
struct TestLabel {
    std::string text;
};
struct TestUnsaved {
    int value = 0;
};

void RegisterTestComponents(ECS::EntityWorld &world) {
    RegisterSceneComponents(world);
    world.RegisterComponent<TestPosition>("engine:test_position");
    world.RegisterComponent<TestSpin>("engine:test_spin");
    world.RegisterComponent<TestLabel>("engine:test_label");
    world.RegisterComponent<TestUnsaved>("engine:test_unsaved");
}

SceneComponentCodecs TestCodecs() {
    SceneComponentCodecs codecs;
    codecs.Add<TestPosition>(
        "engine:test_position",
        [](const TestPosition &p) {
            return SceneValue::Object()
                .Add("x", SceneValue::Number(p.x))
                .Add("y", SceneValue::Number(p.y))
                .Add("z", SceneValue::Number(p.z));
        },
        [](const SceneValue &v) -> Core::Result<TestPosition> {
            const auto x = v.NumberField("x");
            const auto y = v.NumberField("y");
            const auto z = v.NumberField("z");
            if (!x || !y || !z) {
                return Core::Fail(!x ? x.GetError().message : !y ? y.GetError().message : z.GetError().message);
            }
            return TestPosition{x.Value(), y.Value(), z.Value()};
        });
    codecs.Add<TestSpin>(
        "engine:test_spin",
        [](const TestSpin &s) {
            return SceneValue::Object().Add("angle", SceneValue::Float(s.angle)).Add("rate", SceneValue::Float(s.rate));
        },
        [](const SceneValue &v) -> Core::Result<TestSpin> {
            const auto angle = v.NumberField("angle");
            const auto rate = v.NumberField("rate");
            if (!angle || !rate) {
                return Core::Fail(!angle ? angle.GetError().message : rate.GetError().message);
            }
            return TestSpin{static_cast<float>(rate.Value()), static_cast<float>(angle.Value())};
        });
    codecs.Add<TestLabel>(
        "engine:test_label",
        [](const TestLabel &l) { return SceneValue::Object().Add("text", SceneValue::Text(l.text)); },
        [](const SceneValue &v) -> Core::Result<TestLabel> {
            auto text = v.TextField("text");
            if (!text) {
                return Core::Fail(text.GetError().message);
            }
            return TestLabel{text.Value()};
        });
    return codecs;
}

// A canonical scene: what WriteScene gives for it is this text again.
constexpr const char *kTestScene = R"(runic-scene 1
kind = "test"
id = "engine:test_scene"
next_id = 4

=== entities (flecs) ===
@id 1
ground {
  engine.test_position: {x: 0, y: 0, z: 0}
}

@id 2
spinner {
  engine.test_label: {text: "turns \"fast\""}
  engine.test_position: {x: 3, y: 1, z: -2.5}
  engine.test_spin: {angle: 0, rate: 0.5}
}

@id 3
slow_spinner {
  engine.test_position: {x: -3, y: 1, z: 2.25}
  engine.test_spin: {angle: 0.25, rate: 0.1}
}

=== weather (json) ===
{ "rain": 0.25,
  "wind": [1, 0, 0] }

=== editor (json) ===
{ "folders": { "Props": ["spinner"] } }
)";

constexpr const char *kTestFile = "World/test.runicscene";

// One fixed step of a small simulation: each spinner turns and moves along its heading.
void Step(ECS::EntityWorld &world) {
    constexpr float kStep = 1.0f / 30.0f;
    world.ForEachEntity([&](ECS::Entity entity) {
        TestSpin *spin = world.TryGet<TestSpin>(entity);
        TestPosition *position = world.TryGet<TestPosition>(entity);
        if (spin == nullptr || position == nullptr) {
            return;
        }
        spin->angle += spin->rate * kStep;
        position->x += std::cos(spin->angle) * kStep;
        position->z += std::sin(spin->angle) * kStep;
    });
}

struct Loaded {
    ECS::EntityWorld world;
    SceneDocument document;
    std::vector<SceneProblem> problems;
};

void Load(Loaded &loaded, const char *text, const SceneComponentCodecs &codecs, const SceneSectionRegistry &sections) {
    RegisterTestComponents(loaded.world);
    auto read = ParseScene(text, kTestFile);
    ASSERT_TRUE(read) << read.GetError().message;
    loaded.document = read.Value().document;
    loaded.problems = read.Value().problems;
    InstantiateResult made = InstantiateScene(loaded.document, loaded.world, codecs, sections);
    loaded.problems.insert(loaded.problems.end(), made.problems.begin(), made.problems.end());
}

bool HasProblem(const std::vector<SceneProblem> &problems, const std::string &part) {
    for (const SceneProblem &problem : problems) {
        if (problem.message.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string ProblemsText(const std::vector<SceneProblem> &problems) {
    std::string text;
    for (const SceneProblem &problem : problems) {
        text += problem.message + "\n";
    }
    return text;
}

} // namespace

TEST(Scene, LoadingAndSavingReturnsTheSameFile) {
    const SceneComponentCodecs codecs = TestCodecs();
    const SceneSectionRegistry sections;
    Loaded loaded;
    Load(loaded, kTestScene, codecs, sections);
    EXPECT_EQ(loaded.world.EntityCount(), 3u);

    const CaptureResult saved = CaptureScene(loaded.world, codecs, sections, loaded.document);
    EXPECT_TRUE(saved.problems.empty()) << ProblemsText(saved.problems);
    EXPECT_EQ(WriteScene(saved.document), kTestScene);
    // Writing what was read, without a world, gives the file too.
    EXPECT_EQ(WriteScene(loaded.document), kTestScene);
}

TEST(Scene, AnUnknownSectionSurvivesASaveAndIsReported) {
    const SceneComponentCodecs codecs = TestCodecs();
    const SceneSectionRegistry sections; // nothing reads weather or editor
    Loaded loaded;
    Load(loaded, kTestScene, codecs, sections);
    EXPECT_TRUE(HasProblem(loaded.problems, "weather (json)")) << ProblemsText(loaded.problems);
    EXPECT_TRUE(HasProblem(loaded.problems, "kept as it is"));
    EXPECT_TRUE(HasProblem(loaded.problems, "World/test.runicscene:25")); // the weather section's line

    const std::string saved = WriteScene(CaptureScene(loaded.world, codecs, sections, loaded.document).document);
    EXPECT_NE(saved.find("=== weather (json) ===\n{ \"rain\": 0.25,\n  \"wind\": [1, 0, 0] }\n"), std::string::npos);
}

TEST(Scene, SimulatingFromTheCopyGivesTheSameResultAsFromTheOriginal) {
    const SceneComponentCodecs codecs = TestCodecs();
    const SceneSectionRegistry sections;
    Loaded original;
    Load(original, kTestScene, codecs, sections);
    // Run the original for a while, save it, and load the save into a second world.
    constexpr int kWarmUpSteps = 37;
    for (int i = 0; i < kWarmUpSteps; ++i) {
        Step(original.world);
    }
    const std::string saved = WriteScene(CaptureScene(original.world, codecs, sections, original.document).document);
    Loaded copy;
    Load(copy, saved.c_str(), codecs, sections);

    constexpr int kSteps = 300;
    for (int i = 0; i < kSteps; ++i) {
        Step(original.world);
        Step(copy.world);
    }
    const std::string fromOriginal =
        WriteScene(CaptureScene(original.world, codecs, sections, original.document).document);
    const std::string fromCopy = WriteScene(CaptureScene(copy.world, codecs, sections, copy.document).document);
    EXPECT_EQ(fromCopy, fromOriginal);
    EXPECT_NE(fromOriginal, saved); // the spinners moved
}

TEST(Scene, StableIdsSurviveRenamesAndAreNeverGivenTwice) {
    const SceneComponentCodecs codecs = TestCodecs();
    const SceneSectionRegistry sections;
    Loaded loaded;
    Load(loaded, kTestScene, codecs, sections);
    ECS::Entity spinner;
    ECS::Entity slow;
    loaded.world.ForEachEntity([&](ECS::Entity entity) {
        const SceneEntity *scene = loaded.world.TryGet<SceneEntity>(entity);
        if (scene != nullptr && scene->stableId == 2) {
            spinner = entity;
        }
        if (scene != nullptr && scene->stableId == 3) {
            slow = entity;
        }
    });
    ASSERT_TRUE(loaded.world.IsAlive(spinner));
    loaded.world.Get<SceneEntity>(spinner).name = "renamed_spinner";
    loaded.world.Destroy(slow);
    const ECS::Entity added = loaded.world.Create();
    loaded.world.Set(added, TestPosition{1.0, 2.0, 3.0});

    const CaptureResult saved = CaptureScene(loaded.world, codecs, sections, loaded.document);
    const SceneDocument &scene = saved.document;
    ASSERT_EQ(scene.entities.size(), 3u);
    EXPECT_EQ(scene.entities[1].stableId, 2u);
    EXPECT_EQ(scene.entities[1].name, "renamed_spinner");
    EXPECT_EQ(scene.entities[2].stableId, 4u); // 3 was deleted and is not given again
    EXPECT_EQ(scene.entities[2].name, "entity_4");
    EXPECT_EQ(scene.nextStableId, 5u);
    // The new entity keeps its ID from now on.
    EXPECT_EQ(loaded.world.Get<SceneEntity>(added).stableId, 4u);
    EXPECT_NE(WriteScene(scene).find("next_id = 5\n"), std::string::npos);
}

TEST(Scene, ARegisteredSectionIsReadAndWrittenByItsHandler) {
    const SceneComponentCodecs codecs = TestCodecs();
    SceneSectionRegistry sections;
    std::optional<std::string> weather;
    ASSERT_TRUE(sections.Add({"weather", "json",
                              [&](const SceneSection &section) -> Core::Result<void> {
                                  weather = section.text;
                                  return {};
                              },
                              []() -> std::optional<std::string> { return std::string("{ \"rain\": 1 }\n\n"); }}));
    EXPECT_FALSE(sections.Add({"weather", "json", {}, {}}));
    EXPECT_FALSE(sections.Add({std::string(kEntitiesSection), "flecs", {}, {}}));

    Loaded loaded;
    Load(loaded, kTestScene, codecs, sections);
    ASSERT_TRUE(weather.has_value());
    EXPECT_EQ(*weather, "{ \"rain\": 0.25,\n  \"wind\": [1, 0, 0] }\n\n");
    EXPECT_FALSE(HasProblem(loaded.problems, "weather (json)"));
    EXPECT_TRUE(HasProblem(loaded.problems, "editor (json)"));

    const std::string saved = WriteScene(CaptureScene(loaded.world, codecs, sections, loaded.document).document);
    EXPECT_NE(saved.find("=== weather (json) ===\n{ \"rain\": 1 }\n\n=== editor (json) ===\n"), std::string::npos);
}

TEST(Scene, ProblemsAreReportedWithTheirSourceAndTheRestIsRead) {
    constexpr const char *kBadScene = R"(runic-scene 1
next_id = 9

=== entities (flecs) ===
@id 1
crate {
  engine.test_position: {x: 1, y: 2, z: 3}
}

@id 1
other_crate {
  engine.test_position: {x: 1, y: 2, z: 3}
}

@id 2
crate {
  engine.test_position: {x: 1, y: 2, z: 3}
}

@id 3
bad_value {
  engine.test_position: {x: 1, y: }
  Engine.Bad: {x: 1}
  engine.test_unsaved: {value: 2}
  engine.test_spin: {rate: "fast", angle: 0}
}

@id 4
unclosed {
  engine.test_position: {x: 1, y: 2, z: 3}
)";
    const SceneComponentCodecs codecs = TestCodecs();
    const SceneSectionRegistry sections;
    Loaded loaded;
    Load(loaded, kBadScene, codecs, sections);
    const std::string all = ProblemsText(loaded.problems);
    EXPECT_TRUE(HasProblem(loaded.problems, "World/test.runicscene:10")) << all; // the second @id 1
    EXPECT_TRUE(HasProblem(loaded.problems, "stable ID 1 is used twice")) << all;
    EXPECT_TRUE(HasProblem(loaded.problems, "the name crate is used twice")) << all;
    EXPECT_TRUE(HasProblem(loaded.problems, "World/test.runicscene:22")) << all; // the value that does not parse
    EXPECT_TRUE(HasProblem(loaded.problems, "World/test.runicscene:23")) << all; // Engine.Bad: not a content ID
    EXPECT_TRUE(HasProblem(loaded.problems, "engine:test_unsaved: no codec reads it")) << all;
    EXPECT_TRUE(HasProblem(loaded.problems, "rate: is text, not a number")) << all;
    EXPECT_TRUE(HasProblem(loaded.problems, "unclosed is not closed")) << all;
    // crate (id 1) and bad_value (made without its bad components) are in the world.
    EXPECT_EQ(loaded.world.EntityCount(), 2u);
}

TEST(Scene, TextThatIsNoSceneOrANewerFormatFails) {
    EXPECT_NE(ParseScene("hello\n").GetError().message.find("not a scene"), std::string::npos);
    EXPECT_EQ(ParseScene("runic-scene 2\n").GetError().message,
              "runic-scene 2 is a newer format than this Engine reads (1)");
}

TEST(Scene, ACapturedWorldSavesOnlyWhatItCanAndSaysWhatItCannot) {
    const SceneComponentCodecs codecs = TestCodecs();
    const SceneSectionRegistry sections;
    ECS::EntityWorld world;
    RegisterTestComponents(world);
    const ECS::Entity entity = world.Create();
    world.Set(entity, TestPosition{1.5, 0.0, -2.0});
    world.Set(entity, TestUnsaved{7});

    const CaptureResult saved = CaptureScene(world, codecs, sections, SceneDocument{});
    EXPECT_TRUE(HasProblem(saved.problems, "engine:test_unsaved")) << ProblemsText(saved.problems);
    EXPECT_EQ(WriteScene(saved.document), R"(runic-scene 1
next_id = 2

=== entities (flecs) ===
@id 1
entity_1 {
  engine.test_position: {x: 1.5, y: 0, z: -2}
}

)");
}

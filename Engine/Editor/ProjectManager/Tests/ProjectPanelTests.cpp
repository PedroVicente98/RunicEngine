// EDT-2's project manager panel in the EditorUI shell (no window): New and Open through the panel, the callback a
// program hears, and the panel drawn with a project open.

#include "CommandLine.hpp"
#include "EditorUILayer.hpp"
#include "ProjectPanel.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

using namespace Runic;
using namespace Runic::ProjectManager;

namespace {

class TestContext final : public Application::LayerContext {
  public:
    const Application::CommandLine &Command() const override { return m_Command; }
    std::uint64_t FramesRun() const override { return 0; }
    void PostEvent(const Application::AppEvent &) override {}
    void RequestStop(int) override {}
    Core::Result<void> PostToMainThread(Core::Task) override { return {}; }
    void PushLayer(std::unique_ptr<Application::Layer>) override {}
    void PushOverlay(std::unique_ptr<Application::Layer>) override {}
    void PopLayer(const Application::Layer &) override {}
    void ReplaceLayer(const Application::Layer &, std::unique_ptr<Application::Layer>) override {}
    void ForEachLayer(const std::function<void(Application::Layer &)> &) override {}

  private:
    Application::CommandLine m_Command;
};

std::filesystem::path TempFolder(const char *name) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "runic_project_panel_tests" / name;
    std::filesystem::remove_all(folder);
    return folder;
}

} // namespace

TEST(ProjectPanel, CreatesAndOpensProjectsAndTellsTheProgram) {
    const std::filesystem::path base = TempFolder("panel");
    int opened = 0;
    std::string lastName;
    EditorUI::EditorUILayerSpec spec;
    spec.layoutFolder = base / "layouts";
    EditorUI::EditorUILayer shell(spec);
    auto panel = std::make_unique<ProjectPanel>(base / "recent.json", [&](const Project &project) {
        ++opened;
        lastName = project.data.gameName;
    });
    ProjectPanel &projects = *panel;
    ASSERT_TRUE(shell.Panels().Add(std::move(panel)));
    TestContext context;
    ASSERT_TRUE(shell.OnAttach(context));
    for (int frame = 0; frame < 2; ++frame) {
        shell.OnUpdate({});
    }
    EXPECT_EQ(projects.Current(), nullptr);

    NewProjectSpec create;
    create.folder = base / "PanelGame";
    create.name = "PanelGame";
    create.gameNamespace = "game";
    ASSERT_TRUE(projects.Create(create));
    ASSERT_NE(projects.Current(), nullptr);
    EXPECT_EQ(opened, 1);
    EXPECT_EQ(lastName, "PanelGame");
    for (int frame = 0; frame < 2; ++frame) {
        shell.OnUpdate({});
    }
    EXPECT_GE(shell.LastFrame().panelsDrawn, 1u);

    ASSERT_TRUE(projects.Open(create.folder));
    EXPECT_EQ(opened, 2);
    EXPECT_FALSE(projects.Open(base / "missing"));
    EXPECT_EQ(opened, 2);
    EXPECT_EQ(projects.Current()->data.gameName, "PanelGame"); // a failed Open keeps the open project
    shell.OnDetach();
}

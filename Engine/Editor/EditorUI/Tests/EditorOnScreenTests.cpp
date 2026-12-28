// EDT-1's acceptance tests on a GPU: the shell opens on a window (SDL's offscreen driver), draws its title bar, dock
// space and themed panels to the window's screen with the validation layer silent, and a viewport panel shows a
// render target through ShowTexture. SDL's offscreen driver places no windows, so panels stay in the main window there
// (the OS windows of panels dragged out are RunicEditor's CTest programs.runic_editor_viewports, on X11). Without a
// Vulkan device the tests skip, unless RUNIC_TEST_REQUIRE_GPU is set.

#include "CommandLine.hpp"
#include "EditorPanel.hpp"
#include "EditorUILayer.hpp"
#include "WindowLayer.hpp"

#include <gtest/gtest.h>
#include <imgui.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

using namespace Runic;
using namespace Runic::EditorUI;

namespace {

bool EnvironmentFlag(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && std::strcmp(value, "1") == 0;
}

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

// A panel that shows a texture, as the Viewport panel shows its render target.
class ImagePanel final : public Panel {
  public:
    explicit ImagePanel(std::uint64_t &shown) : m_Shown(shown) {
        m_Spec.id = "engine:test_image";
        m_Spec.title = "Image";
    }
    const PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override {
        if (m_Shown != 0) {
            ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_Shown)), ImVec2(64.0f, 64.0f));
            drawnImages++;
        }
        ImGui::TextUnformatted("engine:test_image");
    }
    int drawnImages = 0;

  private:
    PanelSpec m_Spec;
    std::uint64_t &m_Shown;
};

class EditorOnScreen : public ::testing::Test {
  protected:
    std::unique_ptr<Window::WindowLayer> windowLayer;
    TestContext context;
    std::string skipReason;

    void SetUp() override {
        setenv("SDL_VIDEO_DRIVER", "offscreen", 1);
        Window::WindowLayerSpec spec;
        spec.window.title = "engine:test_editor";
        spec.window.width = 800;
        spec.window.height = 500;
        spec.window.borderless = true;
        windowLayer = std::make_unique<Window::WindowLayer>(spec);
        if (Core::Result<void> attached = windowLayer->OnAttach(context); !attached) {
            skipReason = attached.GetError().message;
            windowLayer.reset();
        }
    }

    void TearDown() override {
        if (windowLayer) {
            windowLayer->OnDetach();
        }
    }

    EditorUILayerSpec Spec(const char *folder) const {
        EditorUILayerSpec spec;
        spec.window = windowLayer.get();
        spec.applicationName = "engine:test_editor";
        spec.layoutFolder = std::filesystem::temp_directory_path() / "runic_editorui_tests" / folder;
        std::filesystem::remove_all(spec.layoutFolder);
        spec.validation = EnvironmentFlag("RUNIC_TEST_REQUIRE_VALIDATION") ? Renderer::Validation::Required
                                                                           : Renderer::Validation::IfAvailable;
        return spec;
    }

    // The shell attached on the window, or a skip (no GPU).
    bool Attach(EditorUILayer &layer) {
        if (!windowLayer) {
            return false;
        }
        if (Core::Result<void> attached = layer.OnAttach(context); !attached) {
            skipReason = attached.GetError().message;
            return false;
        }
        return true;
    }

    bool Skip() {
        if (EnvironmentFlag("RUNIC_TEST_REQUIRE_GPU")) {
            ADD_FAILURE() << "no window or Vulkan device: " << skipReason;
        }
        return true;
    }

    void RunFrames(EditorUILayer &layer, int frames) {
        for (int i = 0; i < frames; ++i) {
            windowLayer->OnBeginFrame();
            Application::FrameTime time;
            time.frame = static_cast<std::uint64_t>(i);
            layer.OnUpdate(time);
            layer.OnRender();
        }
    }

    static void ExpectValidationClean(EditorUILayer &layer) {
        const Renderer::ValidationReport report = layer.Device()->ValidationMessages();
        EXPECT_EQ(report.errors, 0u) << report.firstMessage;
        EXPECT_EQ(report.warnings, 0u) << report.firstMessage;
    }
};

} // namespace

TEST_F(EditorOnScreen, DrawsTheShellWithTheValidationLayerSilent) {
    EditorUILayer layer(Spec("on_screen"));
    std::uint64_t none = 0;
    ASSERT_TRUE(layer.Panels().Emplace<ImagePanel>(none));
    if (!Attach(layer) && Skip()) {
        GTEST_SKIP() << skipReason;
    }
    ASSERT_NE(layer.Device(), nullptr);
    EXPECT_EQ(layer.MainScreen(), Renderer::kMainWindowId);
    const std::uint64_t framesBefore = layer.Device()->GetFramesDrawn();
    RunFrames(layer, 4);
    EXPECT_EQ(layer.LastFrame().panelsDrawn, 1u);
    EXPECT_EQ(layer.LastFrame().viewports, 1u);
    EXPECT_GT(layer.LastFrame().drawCommands, 0u); // counted only when the screen was prepared and drawn
    // One swap_buffers a frame, and the frame Godot flushes and begins when the first ScreenPrepareForDrawing makes
    // the swap chain's images.
    EXPECT_EQ(layer.Device()->GetFramesDrawn() - framesBefore, 4u + 1u);
    EXPECT_FALSE(layer.MultiViewportActive()); // the offscreen driver places no windows
    ExpectValidationClean(layer);
    layer.OnDetach();
}

TEST_F(EditorOnScreen, APanelShowsARenderTarget) {
    EditorUILayer layer(Spec("render_target"));
    std::uint64_t shown = 0;
    ASSERT_TRUE(layer.Panels().Emplace<ImagePanel>(shown));
    if (!Attach(layer) && Skip()) {
        GTEST_SKIP() << skipReason;
    }
    Renderer::TextureFormat target;
    target.format = Renderer::DataFormat::R8G8B8A8Unorm;
    target.width = 64;
    target.height = 64;
    target.usageBits =
        Renderer::TextureUsageBits(Renderer::TextureUsage::Sampling | Renderer::TextureUsage::ColorAttachment);
    const Renderer::TextureId texture = layer.Device()->TextureCreate(target, Renderer::TextureView());
    ASSERT_TRUE(texture);
    layer.Device()->SetResourceName(texture, "engine:test_render_target");
    shown = layer.ShowTexture(texture);
    ASSERT_NE(shown, 0u);
    RunFrames(layer, 3);
    auto *panel = static_cast<ImagePanel *>(layer.Panels().Find("engine:test_image"));
    EXPECT_GT(panel->drawnImages, 0);
    EXPECT_GT(layer.LastFrame().drawCommands, 1u); // the text and the image
    layer.ForgetTexture(shown);
    shown = 0;
    layer.Device()->FreeRid(texture);
    RunFrames(layer, 1);
    ExpectValidationClean(layer);
    layer.OnDetach();
}

// See DevOverlayLayer.hpp. Not derived: ImGui's own frame loop (NewFrame, the windows, Render), with the Engine's
// layer, events and RenderDevice in place of a platform and a renderer backend.

#include "DevOverlayLayer.hpp"

#include "Overlay/ImGuiInput.hpp"
#include "Overlay/ImGuiRenderer.hpp"
#include "Overlay/TraceLayout.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <variant>

namespace Runic::DevOverlay {

namespace {

using Renderer::DebugLayer;
using Renderer::ViewMode;

// ImGui needs a positive frame time; the first frame has none.
constexpr float kFirstFrameSeconds = 1.0f / 60.0f;
constexpr float kMillisecondsPerSecond = 1000.0f;
constexpr const char *kBackendName = "runic_devoverlay";
constexpr const char *kPageTitle = "Runic";
constexpr ImVec2 kPagePosition{10.0f, 10.0f};
constexpr ImVec2 kPageSize{340.0f, 0.0f}; // the height follows the content

// The trace window (DEV-4): a row per thread, a line per zone depth.
constexpr const char *kTraceTitle = "Trace";
constexpr ImVec2 kTracePosition{360.0f, 10.0f};
constexpr ImVec2 kTraceSize{620.0f, 0.0f}; // the height follows the threads
constexpr float kTraceLineHeight = 18.0f;
constexpr float kTraceLabelPadding = 3.0f;       // between a bar's edge and its name
constexpr float kTraceLabelMinimumWidth = 24.0f; // a narrower bar shows its name only on hover
constexpr float kBarAlpha = 0.85f;
constexpr float kBarSaturation = 0.55f;
constexpr float kBarValue = 0.8f;
constexpr float kHueSteps = 360.0f; // a zone's colour comes from its name's hash, in whole degrees
constexpr ImU32 kBarText = IM_COL32(16, 16, 16, 255);

constexpr std::array<ViewMode, 4> kViewModes = {ViewMode::Normal, ViewMode::Unshaded, ViewMode::Wireframe,
                                                ViewMode::Overdraw};
constexpr std::array<const char *, 4> kViewModeNames = {"Normal", "Unshaded", "Wireframe", "Overdraw"};
constexpr std::array<const char *, Renderer::kDebugLayerCount> kDebugLayerNames = {"Shapes", "Physics geometry"};
// A layer added to the Renderer without a name here would reach ImGui as a null label.
static_assert(std::ranges::none_of(kDebugLayerNames, [](const char *name) { return name == nullptr; }),
              "every debug layer needs its name in the overlay");

std::size_t ViewModeIndex(ViewMode mode) {
    for (std::size_t i = 0; i < kViewModes.size(); i++) {
        if (kViewModes[i] == mode) {
            return i;
        }
    }
    return 0;
}

// The same zone name keeps its colour from frame to frame.
ImU32 BarColor(std::string_view name) {
    const float hue = float(std::hash<std::string_view>{}(name) % std::size_t(kHueSteps)) / kHueSteps;
    float red = 0.0f;
    float green = 0.0f;
    float blue = 0.0f;
    ImGui::ColorConvertHSVtoRGB(hue, kBarSaturation, kBarValue, red, green, blue);
    return ImGui::GetColorU32(ImVec4(red, green, blue, kBarAlpha));
}

void RenderInfoRow(const char *name, const Renderer::RenderInfo &info) {
    ImGui::Text("%-8s %6u objects %8u primitives %5u draws", name, info.objects, info.primitives, info.drawCalls);
}

} // namespace

struct DevOverlayLayer::Impl {
    DevOverlaySpec spec;
    ImGuiContext *context = nullptr;
    std::optional<Detail::ImGuiRenderer> renderer;
    Application::LayerContext *layers = nullptr;
    DevOverlayFrame frame;
    bool frameReady = false; // an ImGui frame was built and uploaded, and not yet drawn
    float frameSeconds = kFirstFrameSeconds;

    // Makes this overlay's context ImGui's current one for the scope (the editor may have its own).
    struct Current {
        explicit Current(ImGuiContext *context) : previous(ImGui::GetCurrentContext()) {
            ImGui::SetCurrentContext(context);
        }
        ~Current() { ImGui::SetCurrentContext(previous); }
        Current(const Current &) = delete;
        Current &operator=(const Current &) = delete;
        ImGuiContext *previous;
    };

    ImVec2 DisplaySize() const {
        if (spec.device != nullptr && spec.screen) {
            const Renderer::ScreenInfo info = spec.device->GetScreenInfo(spec.screen);
            if (info.size.width > 0 && info.size.height > 0) {
                return {float(info.size.width), float(info.size.height)};
            }
        }
        return {float(spec.size.width), float(spec.size.height)};
    }

    void DrawPage() {
        ImGui::SetNextWindowPos(kPagePosition, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(kPageSize, ImGuiCond_FirstUseEver);
        if (ImGui::Begin(kPageTitle)) {
            ImGui::Text("Frame %.2f ms (%.0f fps)", frameSeconds * kMillisecondsPerSecond, 1.0f / frameSeconds);
            ImGui::TextDisabled("F1 overlay  F2 shapes  F3 view mode");
            if (spec.scene != nullptr) {
                ImGui::SeparatorText("Debug layers");
                for (std::size_t i = 0; i < Renderer::kDebugLayerCount; i++) {
                    const auto layer = static_cast<DebugLayer>(i);
                    bool shown = spec.scene->IsDebugLayerVisible(layer);
                    if (ImGui::Checkbox(kDebugLayerNames[i], &shown)) {
                        spec.scene->SetDebugLayerVisible(layer, shown);
                    }
                }
                ImGui::SeparatorText("View mode");
                const std::size_t current = ViewModeIndex(spec.scene->GetViewMode());
                for (std::size_t i = 0; i < kViewModes.size(); i++) {
                    if (ImGui::RadioButton(kViewModeNames[i], i == current)) {
                        spec.scene->SetViewMode(kViewModes[i]);
                    }
                    if (i + 1 < kViewModes.size()) {
                        ImGui::SameLine();
                    }
                }
                ImGui::SeparatorText("Render info");
                const Renderer::RenderStats &stats = spec.scene->LastRenderStats();
                ImGui::Text("Instances %u visible, %u culled, %u shadow casters", stats.visibleInstances,
                            stats.culledInstances, stats.shadowCasters);
                RenderInfoRow("Visible", stats.visible);
                RenderInfoRow("Shadow", stats.shadow);
                RenderInfoRow("Debug", stats.debug);
                ImGui::Text("Debug vertices %u", stats.debugVertices);
            }
        }
        ImGui::End();
    }

    void DrawTrace() {
        if (spec.timeline == nullptr) {
            return;
        }
        spec.timeline->EndFrame();
        const Core::CpuFrame trace = spec.timeline->LatestFrame();
        ImGui::SetNextWindowPos(kTracePosition, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(kTraceSize, ImGuiCond_FirstUseEver);
        if (ImGui::Begin(kTraceTitle)) {
            ImGui::Text("CPU frame %llu: %.2f ms", static_cast<unsigned long long>(trace.index),
                        std::chrono::duration<double, std::milli>(trace.length).count());
            const float width = ImGui::GetContentRegionAvail().x;
            for (const Detail::TraceRow &row : Detail::LayOutTrace(trace, width)) {
                frame.traceThreads++;
                if (row.dropped > 0) {
                    ImGui::Text("%.*s (%u zones not kept)", int(row.thread.size()), row.thread.data(), row.dropped);
                } else {
                    ImGui::Text("%.*s", int(row.thread.size()), row.thread.data());
                }
                const ImVec2 origin = ImGui::GetCursorScreenPos();
                ImDrawList &draw = *ImGui::GetWindowDrawList();
                for (const Detail::TraceBar &bar : row.bars) {
                    frame.traceZones++;
                    const ImVec2 min{origin.x + bar.x0, origin.y + float(bar.depth) * kTraceLineHeight};
                    const ImVec2 max{origin.x + bar.x1, min.y + kTraceLineHeight - 1.0f};
                    draw.AddRectFilled(min, max, BarColor(bar.name));
                    if (max.x - min.x >= kTraceLabelMinimumWidth) {
                        const ImVec4 clip{min.x, min.y, max.x - kTraceLabelPadding, max.y};
                        draw.AddText(nullptr, 0.0f, {min.x + kTraceLabelPadding, min.y + 1.0f}, kBarText,
                                     bar.name.data(), bar.name.data() + bar.name.size(), 0.0f, &clip);
                    }
                    if (ImGui::IsMouseHoveringRect(min, max)) {
                        ImGui::SetTooltip("%.*s  %.3f ms", int(bar.name.size()), bar.name.data(), bar.milliseconds);
                    }
                }
                ImGui::Dummy({width, float(row.lines) * kTraceLineHeight});
            }
        }
        ImGui::End();
    }
};

DevOverlayLayer::DevOverlayLayer(const DevOverlaySpec &spec) : Layer("DevOverlay"), m_Impl(std::make_unique<Impl>()) {
    m_Impl->spec = spec;
}

DevOverlayLayer::~DevOverlayLayer() { OnDetach(); }

Core::Result<void> DevOverlayLayer::OnAttach(Application::LayerContext &context) {
    Impl &impl = *m_Impl;
    impl.layers = &context;
    if (impl.context != nullptr) {
        return {};
    }
    ImGuiContext *previous = ImGui::GetCurrentContext();
    impl.context = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr; // no imgui.ini: the overlay's layout is fixed
    io.LogFilename = nullptr;
    io.BackendRendererName = kBackendName;
    io.BackendPlatformName = kBackendName;
    // ImGui 1.92's texture protocol: the renderer creates, updates and destroys ImGui's textures.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::StyleColorsDark();
    if (impl.spec.device != nullptr) {
        impl.renderer.emplace(*impl.spec.device);
        if (Core::Result<void> ready = impl.renderer->Initialize(); !ready) {
            impl.renderer.reset();
            ImGui::DestroyContext(impl.context);
            impl.context = nullptr;
            ImGui::SetCurrentContext(previous);
            return ready;
        }
    }
    ImGui::SetCurrentContext(previous);
    return {};
}

void DevOverlayLayer::OnDetach() {
    Impl &impl = *m_Impl;
    if (impl.context == nullptr) {
        return;
    }
    {
        Impl::Current current(impl.context);
        if (impl.renderer) {
            impl.renderer->DestroyTextures(ImGui::GetPlatformIO().Textures);
            impl.renderer.reset();
        }
    }
    ImGui::DestroyContext(impl.context); // restores no context of its own: the previous one stays current
    impl.context = nullptr;
    impl.layers = nullptr;
    impl.frameReady = false;
}

void DevOverlayLayer::OnEvent(Application::AppEvent &event) {
    Impl &impl = *m_Impl;
    if (const auto *key = event.As<Application::KeyEvent>(); key != nullptr && key->pressed && !key->repeat) {
        if (key->scancode == impl.spec.toggleKey) {
            SetVisible(!IsVisible());
            event.handled = true;
            return;
        }
        if (key->scancode == impl.spec.debugShapesKey && impl.spec.scene != nullptr) {
            ToggleDebugLayer(DebugLayer::Shapes);
            event.handled = true;
            return;
        }
        if (key->scancode == impl.spec.viewModeKey && impl.spec.scene != nullptr) {
            NextViewMode();
            event.handled = true;
            return;
        }
    }
    if (impl.context == nullptr || !impl.spec.visible) {
        return;
    }
    Impl::Current current(impl.context);
    if (Detail::FeedEvent(ImGui::GetIO(), event)) {
        event.handled = true;
    }
}

void DevOverlayLayer::OnUpdate(const Application::FrameTime &time) {
    Impl &impl = *m_Impl;
    impl.frame = {};
    impl.frameReady = false;
    if (impl.context == nullptr || !impl.spec.visible) {
        return;
    }
    Impl::Current current(impl.context);
    ImGuiIO &io = ImGui::GetIO();
    const float seconds = std::chrono::duration<float>(time.delta).count();
    impl.frameSeconds = seconds > 0.0f ? seconds : kFirstFrameSeconds;
    io.DeltaTime = impl.frameSeconds;
    io.DisplaySize = impl.DisplaySize();
    ImGui::NewFrame();
    impl.DrawPage();
    impl.DrawTrace();
    if (impl.layers != nullptr) {
        impl.layers->ForEachLayer([&impl](Application::Layer &layer) {
            layer.OnDevUI();
            impl.frame.devUiLayers++;
        });
    }
    ImGui::Render();
    // ImGui's textures and this frame's vertices go to the GPU now: the device takes uploads only while no
    // list is open, and Record runs inside the program's screen list.
    impl.frameReady = impl.renderer.has_value() && impl.renderer->Upload(*ImGui::GetDrawData());
}

void DevOverlayLayer::Record(Renderer::DrawListId list) {
    Impl &impl = *m_Impl;
    if (impl.spec.device == nullptr || !impl.spec.screen) {
        return;
    }
    Record(list, impl.spec.device->GetScreenInfo(impl.spec.screen).format);
}

void DevOverlayLayer::Record(Renderer::DrawListId list, const Renderer::FramebufferFormat &format) {
    Impl &impl = *m_Impl;
    if (!impl.frameReady) {
        return;
    }
    Impl::Current current(impl.context);
    ImDrawData *data = ImGui::GetDrawData();
    if (data == nullptr) {
        return;
    }
    const Detail::ImGuiRenderer::Drawn drawn = impl.renderer->Render(*data, list, format);
    impl.frame.drawCommands = drawn.commands;
    impl.frame.vertices = drawn.vertices;
    impl.frameReady = false;
}

void DevOverlayLayer::SetScreen(Renderer::ScreenId screen) { m_Impl->spec.screen = screen; }

void DevOverlayLayer::SetVisible(bool visible) {
    Impl &impl = *m_Impl;
    impl.spec.visible = visible;
    if (!visible && impl.context != nullptr) {
        // Hidden, ImGui keeps nothing held: no key or button stays down for when it comes back.
        Impl::Current current(impl.context);
        ImGui::GetIO().ClearInputKeys();
        ImGui::GetIO().ClearInputMouse();
    }
}

bool DevOverlayLayer::IsVisible() const { return m_Impl->spec.visible; }

void DevOverlayLayer::ToggleDebugLayer(DebugLayer layer) {
    if (Renderer::SceneRenderer *scene = m_Impl->spec.scene; scene != nullptr) {
        scene->SetDebugLayerVisible(layer, !scene->IsDebugLayerVisible(layer));
    }
}

void DevOverlayLayer::NextViewMode() {
    if (Renderer::SceneRenderer *scene = m_Impl->spec.scene; scene != nullptr) {
        const std::size_t next = (ViewModeIndex(scene->GetViewMode()) + 1) % kViewModes.size();
        scene->SetViewMode(kViewModes[next]);
    }
}

const DevOverlayFrame &DevOverlayLayer::LastFrame() const { return m_Impl->frame; }

} // namespace Runic::DevOverlay

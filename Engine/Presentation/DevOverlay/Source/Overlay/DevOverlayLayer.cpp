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
#include <cstdio>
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

// The trace window (DEV-4): a row per thread, a line per zone depth.
constexpr const char *kTraceTitle = "Trace";
constexpr ImVec2 kTracePosition{360.0f, 10.0f};
constexpr ImVec2 kTraceSize{640.0f, 340.0f};
constexpr float kTraceRefreshSeconds = 0.5f; // the trace shows one frame this long, so it can be read
constexpr float kMinimumWindowPx = 120.0f;
constexpr float kScreenMarginPx = 10.0f;
constexpr const char *kTraceRowsId = "trace_rows";
constexpr const char *kPauseLabel = "Pause";
constexpr const char *kWholeFrameLabel = "Whole frame";
constexpr const char *kWholeFrameHelp =
    "Off: the window spans the part of the frame with work, from the first zone's start to the last one's end. On: "
    "the whole frame, the wait for the display included.";
constexpr const char *kZoneTableId = "trace_zones";
constexpr const char *kZoneColumn = "Zone";
constexpr const char *kThreadColumn = "Thread";
constexpr const char *kStartColumn = "Start ms";
constexpr const char *kTimeColumn = "Time ms";
constexpr const char *kShareColumn = "% frame";
constexpr int kZoneColumns = 5;
constexpr float kNumberColumnPx = 70.0f;
constexpr float kThreadColumnPx = 90.0f;
constexpr float kTraceThreadNamePx = 72.0f; // the timeline's left column, for the threads' names
constexpr float kRulerHeight = 18.0f;
constexpr float kRulerTickPx = 5.0f;
constexpr float kRulerSpacingPx = 70.0f;  // the ruler's marks are at least this far apart
constexpr float kRowGapPx = 4.0f;         // between two threads' rows
constexpr float kBarGapPx = 1.0f;         // between two bars that touch
constexpr float kZoneIndentPx = 12.0f;    // per depth in the zone table
constexpr float kTimelineMaxShare = 0.5f; // the timeline takes at most this share of the window's height
constexpr float kPercent = 100.0f;
constexpr ImU32 kRulerLine = IM_COL32(255, 255, 255, 60);
constexpr ImU32 kRowLine = IM_COL32(255, 255, 255, 25);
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
// What each layer holds, on hover: a layer a scene does not fill draws nothing when switched.
constexpr std::array<const char *, Renderer::kDebugLayerCount> kDebugLayerHelp = {
    "Debug shapes the scene's systems draw (F2).",
    "The collision a physics world hands over: RunicClient --walk and --cooked, the editor's server view. Empty "
    "in scenes without physics, such as the default debug scene.",
};
static_assert(std::ranges::none_of(kDebugLayerHelp, [](const char *help) { return help == nullptr; }),
              "every debug layer needs its help line");

// Every overlay window stays inside the screen and is never larger than it: a window that grows with its content
// (AlwaysAutoResize) or one the screen shrank under is moved and clamped back, so nothing spills past the edges.
bool BeginOverlayWindow(const char *title, ImVec2 position, ImVec2 size, ImGuiWindowFlags flags) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 room(std::max(kMinimumWindowPx, display.x - kScreenMarginPx * 2.0f),
                      std::max(kMinimumWindowPx, display.y - kScreenMarginPx * 2.0f));
    ImGui::SetNextWindowPos(position, ImGuiCond_FirstUseEver);
    if (size.x > 0.0f) {
        ImGui::SetNextWindowSize(ImVec2(std::min(size.x, room.x), std::min(size.y, room.y)), ImGuiCond_FirstUseEver);
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(kMinimumWindowPx, 0.0f), room);
    const bool open = ImGui::Begin(title, nullptr, flags);
    const ImVec2 at = ImGui::GetWindowPos();
    const ImVec2 extent = ImGui::GetWindowSize();
    const ImVec2 inside(std::clamp(at.x, 0.0f, std::max(0.0f, display.x - extent.x)),
                        std::clamp(at.y, 0.0f, std::max(0.0f, display.y - extent.y)));
    if (inside.x != at.x || inside.y != at.y) {
        ImGui::SetWindowPos(inside);
    }
    return open;
}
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
    Core::CpuFrame shownTrace; // the frame the trace window shows
    float traceAge = 0.0f;     // seconds it has been shown
    bool tracePaused = false;
    bool traceWholeFrame = false; // the window spans the frame's work, not its wait for the display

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
        if (spec.device != nullptr && spec.screen != Renderer::kInvalidWindowId) {
            const int width = spec.device->ScreenGetWidth(spec.screen);
            const int height = spec.device->ScreenGetHeight(spec.screen);
            if (width > 0 && height > 0) {
                return {float(width), float(height)};
            }
        }
        return {float(spec.size.width), float(spec.size.height)};
    }

    void DrawPage() {
        if (BeginOverlayWindow(kPageTitle, kPagePosition, ImVec2(0.0f, 0.0f), ImGuiWindowFlags_AlwaysAutoResize)) {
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
                    ImGui::SetItemTooltip("%s", kDebugLayerHelp[i]);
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

    // The bars: a name column, then a ruler and one row per thread, inside the window's width.
    void DrawTimeline(const Core::CpuFrame &trace, const Detail::TraceSpan &span) {
        const float width = ImGui::GetContentRegionAvail().x - kTraceThreadNamePx;
        if (width <= 0.0f) {
            return;
        }
        const std::vector<Detail::TraceRow> rows = Detail::LayOutTrace(trace, width, span);
        float height = kRulerHeight;
        for (const Detail::TraceRow &row : rows) {
            height += float(std::max(row.lines, 1u)) * kTraceLineHeight + kRowGapPx;
        }
        const float shown = std::min(height, ImGui::GetContentRegionAvail().y * kTimelineMaxShare);
        ImGui::BeginChild(kTraceRowsId, {0.0f, shown});
        ImDrawList &draw = *ImGui::GetWindowDrawList();
        const ImVec2 top = ImGui::GetCursorScreenPos();
        const float left = top.x + kTraceThreadNamePx;
        // The ruler: milliseconds from the span's start.
        for (const Detail::RulerTick &tick : Detail::RulerTicks(span, width, kRulerSpacingPx)) {
            const float x = left + tick.x;
            draw.AddLine({x, top.y + kRulerHeight - kRulerTickPx}, {x, top.y + height}, kRulerLine);
            char label[32];
            std::snprintf(label, sizeof(label), "%.3g ms", tick.milliseconds);
            draw.AddText({x + kTraceLabelPadding, top.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), label);
        }
        float y = top.y + kRulerHeight;
        for (const Detail::TraceRow &row : rows) {
            frame.traceThreads++;
            const float rowHeight = float(std::max(row.lines, 1u)) * kTraceLineHeight;
            draw.AddLine({top.x, y}, {left + width, y}, kRowLine);
            const ImVec4 nameClip{top.x, y, left - kTraceLabelPadding, y + rowHeight};
            draw.AddText(nullptr, 0.0f, {top.x, y + 1.0f}, ImGui::GetColorU32(ImGuiCol_Text), row.thread.data(),
                         row.thread.data() + row.thread.size(), 0.0f, &nameClip);
            if (row.dropped > 0 && ImGui::IsMouseHoveringRect({top.x, y}, {left, y + rowHeight})) {
                ImGui::SetTooltip("%u zones not kept", row.dropped);
            }
            for (const Detail::TraceBar &bar : row.bars) {
                frame.traceZones++;
                const ImVec2 min{left + bar.x0, y + float(bar.depth) * kTraceLineHeight};
                const ImVec2 max{left + std::max(bar.x1 - kBarGapPx, bar.x0 + Detail::kMinimumBarWidth),
                                 min.y + kTraceLineHeight - kBarGapPx};
                draw.AddRectFilled(min, max, BarColor(bar.name));
                if (max.x - min.x >= kTraceLabelMinimumWidth) {
                    const ImVec4 clip{min.x, min.y, max.x - kTraceLabelPadding, max.y};
                    draw.AddText(nullptr, 0.0f, {min.x + kTraceLabelPadding, min.y + 1.0f}, kBarText, bar.name.data(),
                                 bar.name.data() + bar.name.size(), 0.0f, &clip);
                }
                if (ImGui::IsMouseHoveringRect(min, max)) {
                    ImGui::SetTooltip("%.*s  %.3f ms", int(bar.name.size()), bar.name.data(), bar.milliseconds);
                }
            }
            y += rowHeight + kRowGapPx;
        }
        ImGui::Dummy({kTraceThreadNamePx + width, height});
        ImGui::EndChild();
    }

    // Every zone of the frame as a table: what the bars show, with its numbers, readable at any length.
    void DrawZoneTable(const Core::CpuFrame &trace, double frameMs) {
        constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                           ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                           ImGuiTableFlags_SizingFixedFit;
        if (!ImGui::BeginTable(kZoneTableId, kZoneColumns, kFlags)) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(kZoneColumn, ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(kThreadColumn, ImGuiTableColumnFlags_WidthFixed, kThreadColumnPx);
        ImGui::TableSetupColumn(kStartColumn, ImGuiTableColumnFlags_WidthFixed, kNumberColumnPx);
        ImGui::TableSetupColumn(kTimeColumn, ImGuiTableColumnFlags_WidthFixed, kNumberColumnPx);
        ImGui::TableSetupColumn(kShareColumn, ImGuiTableColumnFlags_WidthFixed, kNumberColumnPx);
        ImGui::TableHeadersRow();
        for (const Detail::TraceEntry &entry : Detail::ListZones(trace)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Indent(float(entry.depth) * kZoneIndentPx + kZoneIndentPx);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(BarColor(entry.name)), "%.*s", int(entry.name.size()),
                               entry.name.data());
            ImGui::Unindent(float(entry.depth) * kZoneIndentPx + kZoneIndentPx);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(entry.thread.data(), entry.thread.data() + entry.thread.size());
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", entry.startMilliseconds);
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", entry.milliseconds);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", frameMs > 0.0 ? entry.milliseconds / frameMs * double(kPercent) : 0.0);
        }
        ImGui::EndTable();
    }

    void DrawTrace() {
        if (spec.timeline == nullptr) {
            return;
        }
        spec.timeline->EndFrame();
        // One frame stays on screen for kTraceRefreshSeconds (or while paused): a new frame each frame flickers.
        traceAge += frameSeconds;
        if (!tracePaused && (traceAge >= kTraceRefreshSeconds || shownTrace.threads.empty())) {
            shownTrace = spec.timeline->LatestFrame();
            traceAge = 0.0f;
        }
        const Core::CpuFrame &trace = shownTrace;
        if (BeginOverlayWindow(kTraceTitle, kTracePosition, kTraceSize, ImGuiWindowFlags_None)) {
            const Detail::TraceSpan span = traceWholeFrame ? Detail::WholeFrame(trace) : Detail::WorkSpan(trace);
            const double frameMs = std::chrono::duration<double, std::milli>(trace.length).count();
            const double spanMs = std::chrono::duration<double, std::milli>(span.end - span.begin).count();
            ImGui::Text("Frame %llu: %.2f ms, work %.2f ms", static_cast<unsigned long long>(trace.index), frameMs,
                        spanMs);
            ImGui::SameLine();
            ImGui::Checkbox(kPauseLabel, &tracePaused);
            ImGui::SameLine();
            ImGui::Checkbox(kWholeFrameLabel, &traceWholeFrame);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", kWholeFrameHelp);
            }
            DrawTimeline(trace, span);
            DrawZoneTable(trace, frameMs);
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
    if (impl.spec.device == nullptr || impl.spec.screen == Renderer::kInvalidWindowId) {
        return;
    }
    Record(list, impl.spec.device->ScreenGetFramebufferFormat(impl.spec.screen));
}

void DevOverlayLayer::Record(Renderer::DrawListId list, Renderer::FramebufferFormatId format) {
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

void DevOverlayLayer::SetScreen(Renderer::WindowId screen) { m_Impl->spec.screen = screen; }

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

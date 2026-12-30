// See EditorPanels.hpp.

#include "EditorPanels.hpp"

#include "EditorIcons.hpp"
#include "EditorWidgets.hpp"
#include "Math.hpp"
#include "RenderData/Color.hpp"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <string_view>

namespace RunicEditor {

namespace {

using Runic::Math::Mat4;
using Runic::Math::Vec3;
using Runic::Math::Vec4;
namespace EditorUI = Runic::EditorUI;
namespace RenderData = Runic::RenderData;
namespace Renderer = Runic::Renderer;

constexpr const char *kViewportId = "engine:viewport";
constexpr const char *kViewportTitle = "Viewport";
constexpr const char *kLogId = "engine:log";
constexpr const char *kLogTitle = "Log";
constexpr const char *kAboutId = "engine:about";
constexpr const char *kAboutTitle = "About";
constexpr const char *kHelpMenu = "Help/About";

// The viewport's scene: a ground, a box, a sphere and a capsule, seen from a camera circling them.
constexpr std::uint32_t kSceneShapes = 4;
constexpr float kOrbitRadiansPerFrame = 0.004f;
constexpr float kOrbitRadiusM = 9.0f;
constexpr float kCameraHeightM = 4.0f;
const Vec3 kTarget(0.0f, 0.5f, 0.0f);
constexpr std::uint32_t kMinimumTargetPx = 8;
const Vec3 kSunFrom(4.0f, 8.0f, 3.0f);
constexpr Runic::Core::WorldPosition kGroundCenter{0.0, -0.05, 0.0};
const Vec3 kGroundSize(12.0f, 0.1f, 12.0f);
constexpr Runic::Core::WorldPosition kBoxCenter{-1.5, 0.5, 0.0};
constexpr Runic::Core::WorldPosition kSphereCenter{0.5, 0.5, 1.0};
constexpr Runic::Core::WorldPosition kCapsuleCenter{1.8, 0.9, -0.8};
const Vec3 kUnitSize(1.0f);
const Vec3 kCapsuleSize(0.6f, 1.8f, 0.6f);
constexpr std::uint64_t kFirstShapeId = 1;

// The log keeps this many lines.
constexpr std::size_t kLogLines = 2000;
constexpr const char *kLevelSeparator = ": ";
constexpr float kFillRemaining = 1.0f; // ImGui: a width below zero ends that far from the right edge
constexpr float kAllRoomLeft = 0.0f;

constexpr float kHalf = 0.5f;
constexpr float kOne = 1.0f;
constexpr float kTwo = 2.0f;

Vec3 CameraEye(float orbit) {
    return Vec3(std::cos(orbit) * kOrbitRadiusM, kCameraHeightM, std::sin(orbit) * kOrbitRadiusM);
}

Mat4 LookFrom(Vec3 eye, Vec3 target) {
    const Vec3 back = Runic::Math::Normalize(eye - target);
    const Vec3 right = Runic::Math::Normalize(Runic::Math::Cross(Runic::Math::kUp, back));
    const Vec3 up = Runic::Math::Cross(back, right);
    Mat4 m(1.0f);
    m[0] = Vec4(right, 0.0f);
    m[1] = Vec4(up, 0.0f);
    m[2] = Vec4(back, 0.0f);
    m[3] = Vec4(eye, 1.0f);
    return m;
}

} // namespace

// ---- the Viewport ------------------------------------------------------------------------------------------------

ViewportPanel::ViewportPanel(EditorUI::EditorUILayer &shell, RenderData::RenderFrameExchange *frames)
    : m_Shell(shell), m_Shapes(kSceneShapes), m_FrameSource(frames) {
    m_Spec.id = kViewportId;
    m_Spec.title = kViewportTitle;
    m_Spec.icon = EditorUI::kIconMonitor;
    m_Spec.slot = EditorUI::DockSlot::Center;
}

void ViewportPanel::ReleaseDeviceResources() {
    if (m_Shown != 0) {
        m_Shell.ForgetTexture(m_Shown);
        m_Shown = 0;
    }
    if (m_Scene && m_Target) {
        m_Scene->Free(m_Target);
    }
    m_Target = {};
    m_TargetSize = {};
    m_Scene.reset();
    m_SceneFailed = false; // a new device, a new scene
}

bool ViewportPanel::EnsureScene() {
    if (m_Scene || m_SceneFailed) {
        return static_cast<bool>(m_Scene);
    }
    Renderer::RenderDevice *device = m_Shell.Device();
    if (device == nullptr) {
        m_SceneFailed = true;
        return false;
    }
    auto scene = Renderer::SceneRenderer::Create(*device);
    if (!scene) {
        RUNIC_LOG_WARNING("RUNIC: editor: the viewport has no scene: {}", scene.GetError().message);
        m_SceneFailed = true;
        return false;
    }
    m_Scene = std::move(scene).Value();
    Renderer::DirectionalLightSpec sun;
    sun.shadow = true;
    m_Scene->CreateDirectionalLight(sun, LookFrom(kSunFrom, Runic::Math::kZero3));
    if (m_FrameSource != nullptr) {
        return true; // the world's frames bring the shapes
    }
    // The fixed scene's shapes, written once: the presenter makes them and keeps them.
    RenderData::ShapeInstanceWriter writer(kSceneShapes);
    writer.Begin(m_Shapes);
    const Runic::Math::Quat still = Runic::Math::IdentityQuat();
    std::uint64_t id = kFirstShapeId;
    writer.Add(Runic::Core::RenderInstanceId(id++), RenderData::ShapeKind::Box, kGroundCenter, still, kGroundSize,
               RenderData::kDebugInactive);
    writer.Add(Runic::Core::RenderInstanceId(id++), RenderData::ShapeKind::Box, kBoxCenter, still, kUnitSize,
               RenderData::kDebugAuthoritative);
    writer.Add(Runic::Core::RenderInstanceId(id++), RenderData::ShapeKind::Sphere, kSphereCenter, still, kUnitSize,
               RenderData::kDebugBeneficial);
    writer.Add(Runic::Core::RenderInstanceId(id++), RenderData::ShapeKind::Capsule, kCapsuleCenter, still, kCapsuleSize,
               RenderData::kDebugPredicted);
    writer.End();
    m_Scene->PresentShapes(m_Shapes);
    return true;
}

void ViewportPanel::EnsureTarget(std::uint32_t width, std::uint32_t height) {
    if (m_Target && m_TargetSize.width == width && m_TargetSize.height == height) {
        return;
    }
    if (m_Shown != 0) {
        m_Shell.ForgetTexture(m_Shown);
        m_Shown = 0;
    }
    if (m_Target) {
        m_Scene->Free(m_Target);
    }
    m_Target = m_Scene->CreateRenderTarget({width, height});
    m_TargetSize = {width, height};
    if (m_Target) {
        m_Shown = m_Shell.ShowTexture(m_Scene->GetRenderTargetTexture(m_Target));
    }
}

void ViewportPanel::Draw() {
    if (!EnsureScene()) {
        ImGui::TextDisabled("No GPU: the viewport draws nothing.");
        return;
    }
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const auto width = static_cast<std::uint32_t>(std::max(area.x, 0.0f));
    const auto height = static_cast<std::uint32_t>(std::max(area.y, 0.0f));
    if (width < kMinimumTargetPx || height < kMinimumTargetPx) {
        return;
    }
    EnsureTarget(width, height);
    if (!m_Target || m_Shown == 0) {
        return;
    }
    // The newest frame's shapes; a frame already presented is not read again.
    if (m_FrameSource != nullptr) {
        if (const RenderData::RenderFrame *frame = m_FrameSource->ReadNewest()) {
            m_Scene->PresentShapes(frame->shapes);
        }
    }
    m_Orbit += kOrbitRadiansPerFrame;
    Renderer::CameraSpec camera;
    camera.transform = LookFrom(CameraEye(m_Orbit), kTarget);
    DrawServerView(camera);
    // Godot's RenderingServer::draw: the compositor's frame, by ImGui's frame step; the editor's UI layer ends it when
    // it swaps the device's buffers (the compositor's end_frame does only that).
    m_Scene->BeginFrame(static_cast<double>(ImGui::GetIO().DeltaTime));
    m_Scene->Render(m_Target, camera);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_Shown)), area);
    if (m_PhysicsPanel != nullptr && m_PhysicsPanel->IsPicking() && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        const ImVec2 mouse = ImGui::GetMousePos();
        Pick(camera, (mouse.x - corner.x) / area.x, (mouse.y - corner.y) / area.y, area.x / area.y);
    }
    m_Frames++;
}

void ViewportPanel::SetPhysics(std::unique_ptr<Runic::Inspector::PhysicsPanelModel> inspector,
                               Runic::Inspector::PhysicsPanel *panel) {
    m_PhysicsModel = std::move(inspector);
    m_PhysicsPanel = panel;
}

Runic::Core::WorldPosition ViewportPanel::CameraPosition() const noexcept {
    const Vec3 eye = CameraEye(m_Orbit);
    return {eye.x, eye.y, eye.z};
}

void ViewportPanel::DrawServerView(const Renderer::CameraSpec &camera) {
    m_PhysicsGeometry.Clear();
    if (m_PhysicsModel != nullptr && m_PhysicsPanel != nullptr && m_PhysicsPanel->ServerViewOn()) {
        m_PhysicsModel->DrawServerView(camera.origin, m_PhysicsPanel->ServerView(), m_PhysicsGeometry,
                                       &m_PhysicsMeshes);
        const RenderData::DebugBatch batch = m_PhysicsPanel->ServerView().overVisuals
                                                 ? RenderData::DebugBatch::Overlay
                                                 : RenderData::DebugBatch::WorldDepth;
        m_MostPhysicsLines = std::max<std::size_t>(
            m_MostPhysicsLines, m_PhysicsGeometry.VertexCount(batch, RenderData::DebugPrimitive::Lines));
    }
    m_Scene->SetPhysicsGeometry(m_PhysicsGeometry, &m_PhysicsMeshes);
}

void ViewportPanel::Pick(const Renderer::CameraSpec &camera, float across, float down, float aspect) {
    // The click's ray: from the eye through the point of the image clicked, in the camera's frame (+X right, +Y up,
    // looking down -Z).
    const float tanHalf = std::tan(camera.fovDegrees * Runic::Math::kRadiansPerDegree * kHalf);
    const float x = (across * kTwo - kOne) * tanHalf * aspect;
    const float y = (kOne - down * kTwo) * tanHalf;
    const Vec3 right(camera.transform[0]);
    const Vec3 up(camera.transform[1]);
    const Vec3 back(camera.transform[2]);
    const Vec3 eye(camera.transform[3]);
    const Runic::Core::WorldPosition from = camera.origin + Runic::Core::WorldDelta{eye.x, eye.y, eye.z};
    const Runic::Physics::BodyHandle picked = m_PhysicsModel->Pick(from, right * x + up * y - back);
    m_PhysicsPanel->FinishPick(picked);
    RUNIC_LOG_INFO("RUNIC: editor: the viewport picked {}",
                   picked.IsValid() ? "body " + std::to_string(picked.Value()) : std::string("nothing"));
}

// ---- the Log -----------------------------------------------------------------------------------------------------

LogPanel::LogPanel() {
    m_Spec.id = kLogId;
    m_Spec.title = kLogTitle;
    m_Spec.icon = EditorUI::kIconScrollText;
    m_Spec.slot = EditorUI::DockSlot::Bottom;
    Runic::Core::SetLogSink(&LogPanel::Sink, this);
}

LogPanel::~LogPanel() { Runic::Core::SetLogSink(nullptr, nullptr); }

void LogPanel::Sink(const Runic::Core::LogRecord &record, void *user) {
    // The default sink's line, then the panel's copy.
    const std::string_view level = Runic::Core::LogLevelName(record.level);
    std::fprintf(stderr, "%.*s: %.*s\n", static_cast<int>(level.size()), level.data(),
                 static_cast<int>(record.message.size()), record.message.data());
    auto &panel = *static_cast<LogPanel *>(user);
    const std::lock_guard lock(panel.m_Mutex);
    panel.m_Lines.emplace_back(std::string(level) + kLevelSeparator + std::string(record.message));
    panel.m_Added++;
    if (panel.m_Lines.size() > kLogLines) {
        panel.m_Lines.pop_front();
    }
}

// The log as one text the user selects and copies across lines (Ctrl+C, or the right-click menu), with a filter, a
// copy button and a switch that keeps the newest line in view.
void LogPanel::Draw() {
    const std::lock_guard lock(m_Mutex);
    if (ImGui::Button((EditorUI::IconText(EditorUI::kIconCopy) + " Copy").c_str())) {
        EditorUI::CopyToClipboard(m_Text);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        m_Lines.clear();
        m_Added++;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &m_FollowNewest);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-kFillRemaining);
    const bool filterChanged = ImGui::InputTextWithHint("##log_filter", "Filter", m_Filter.data(), m_Filter.size());
    const bool arrived = m_Added != m_Shown;
    if (arrived || filterChanged) {
        const std::string_view filter(m_Filter.data());
        m_Text.clear();
        for (const std::string &line : m_Lines) {
            if (filter.empty() || line.find(filter) != std::string::npos) {
                m_Text += line;
                m_Text += '\n';
            }
        }
        m_Shown = m_Added;
    }
    EditorUI::SelectableTextBlock(kLogId, m_Text, kAllRoomLeft, m_FollowNewest && arrived);
}

// ---- About -------------------------------------------------------------------------------------------------------

AboutPanel::AboutPanel(EditorUI::EditorUILayer &shell) : m_Shell(shell) {
    m_Spec.id = kAboutId;
    m_Spec.title = kAboutTitle;
    m_Spec.icon = EditorUI::kIconInfo;
    m_Spec.menu = kHelpMenu;
    m_Spec.slot = EditorUI::DockSlot::Bottom;
}

void AboutPanel::Draw() {
    ImGui::TextUnformatted("RunicEditor (Phase A)");
    ImGui::Separator();
    if (Renderer::RenderDevice *device = m_Shell.Device()) {
        EditorUI::SelectableValue("GPU", device->GetDeviceName());
        EditorUI::SelectableValue("Vulkan", device->GetDeviceApiVersion());
        EditorUI::SelectableValue("Validation", device->ValidationMessages().enabled ? "on" : "off");
    } else {
        ImGui::TextDisabled("No GPU");
    }
    EditorUI::SelectableValue("Panels in their own windows", m_Shell.MultiViewportActive() ? "on" : "off");
    EditorUI::SelectableValue("Own title bar", m_Shell.CustomTitleBarActive() ? "on" : "off");
    EditorUI::SelectableValue("Theme", m_Shell.CurrentTheme().name);
    EditorUI::SelectableValue("Layouts", m_Shell.Layouts().Folder().string());
    const EditorUI::EditorFrameStats &frame = m_Shell.LastFrame();
    EditorUI::SelectableValue("Viewports", std::to_string(frame.viewports));
    EditorUI::SelectableValue("Own windows", std::to_string(frame.ownWindows));
}

} // namespace RunicEditor

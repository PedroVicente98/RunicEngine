#include "DebugSceneLayer.hpp"

#include "CommandLine.hpp"
#include "CookedWorld.hpp"
#include "Log.hpp"
#include "Math.hpp"
#include "RenderData/Color.hpp"
#include "RenderData/DebugDraw.hpp"
#include "RenderData/RenderCell.hpp"

#if RUNIC_CLIENT_DEV_OVERLAY
#include "DevOverlayLayer.hpp"

#include <imgui.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace RunicClient {

using namespace Runic::Renderer;
using Runic::Math::Mat4;
using Runic::Math::Vec3;
using Runic::Math::Vec4;
using Runic::RenderData::DebugBatch;
using Runic::RenderData::DebugDraw;
using Runic::RenderData::PackABGR;
using Runic::RenderData::PackedColor;
using Runic::RenderData::WithAlpha;

namespace {

constexpr const char *kApplicationName = "RunicClient";
constexpr ClearColor kBackground{0.0f, 0.0f, 0.0f, 1.0f}; // under the blit, which covers it
constexpr LabelColor kSceneLabelColor{0.3f, 0.7f, 0.9f, 1.0f};
constexpr const char *kSceneLabel = "RunicClient debug scene";
constexpr std::uint64_t kReportEveryFrames = 600; // how often the layer reports frames
constexpr std::uint32_t kScreenshotLayer = 0;     // the render target's only layer
constexpr std::uint64_t kNoFramesDrawn = 0;
constexpr std::string_view kScreenshotFlag = "--screenshot";
constexpr std::string_view kMainThreadName = "main"; // in the CPU timeline
constexpr std::size_t kRgbaBytes = 4;
constexpr std::size_t kRgbBytes = 3;
constexpr const char *kPpmMagic = "P6";
constexpr int kPpmMaxValue = 255;

// The material: Godot's standard lit model with a color (the same shading language REN-3 compiles).
constexpr const char *kMaterialPath = "engine:client_lit.gdshader";
constexpr const char *kMaterialCode = R"(shader_type spatial;
render_mode blend_mix, depth_draw_opaque, cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec4 albedo : source_color = vec4(1.0);
uniform float roughness : hint_range(0.0, 1.0) = 0.8;

void fragment() {
	ALBEDO = albedo.rgb;
	ROUGHNESS = roughness;
}
)";
constexpr const char *kAlbedoParameter = "albedo";
constexpr Color kCubeColor{0.85f, 0.45f, 0.2f, 1.0f};
constexpr Color kGroundColor{0.35f, 0.38f, 0.42f, 1.0f};
// Slice 12: cooked meshes have no material of their own yet (textures wait for the Renderer's formats): one stone grey.
constexpr Color kCookedColor{0.55f, 0.53f, 0.5f, 1.0f};

// The scene: a cube of side 1 standing on a plane of 12 by 12 metres.
constexpr float kCubeHalf = 0.5f;
constexpr float kGroundHalf = 6.0f;
constexpr Vec3 kCubeCenter{0.0f, kCubeHalf, 0.0f};
constexpr std::size_t kCubeFaces = 6;
constexpr std::size_t kFaceCorners = 4;

// The sun, high and from the camera's left, with its shadow: where it is seen from the scene's center.
constexpr float kSunElevationRadians = 0.95f;
constexpr float kSunYawRadians = 1.35f;
constexpr float kSunEnergy = 1.0f;
constexpr float kShadowDistance = 30.0f;
constexpr EnvironmentSpec kEnvironment{
    {0.18f, 0.2f, 0.24f}, {0.35f, 0.38f, 0.45f}, 0.6f, Tonemapper::Linear, 1.0f, 1.0f};

// The orbit camera: where it starts, how fast it turns and zooms, and its limits.
constexpr Vec3 kOrbitTarget{0.0f, 0.75f, 0.0f};
constexpr float kStartYaw = 0.65f;
constexpr float kStartPitch = 0.45f;
constexpr float kStartDistance = 9.0f;
constexpr float kRadiansPerPixel = 0.008f;
constexpr float kDistancePerWheelStep = 0.9f; // the distance is multiplied by this per step towards the target
constexpr float kMinDistance = 2.0f;
constexpr float kMaxDistance = 40.0f;
constexpr float kMinPitch = -0.2f;
constexpr float kMaxPitch = 1.45f;
constexpr float kCameraFovDegrees = 60.0f;
// The fly and first-person cameras, and the keys by place (USB usages, as SDL's scancodes).
constexpr float kStartFlySpeedMps = 6.0f;
constexpr float kMinFlySpeedMps = 0.5f;
constexpr float kMaxFlySpeedMps = 200.0f;
constexpr float kFlySpeedPerWheelStep = 1.25f;
constexpr float kFastMultiplier = 4.0f;
constexpr float kEyeHeightM = 1.7f;
constexpr float kMaxLookPitch = 1.5f; // about 86 degrees up or down
constexpr std::uint32_t kScancodeA = 4;
constexpr std::uint32_t kScancodeC = 6;
constexpr std::uint32_t kScancodeD = 7;
constexpr std::uint32_t kScancodeE = 8;
constexpr std::uint32_t kScancodeQ = 20;
constexpr std::uint32_t kScancodeS = 22;
constexpr std::uint32_t kScancodeW = 26;
constexpr std::uint32_t kScancodeEscape = 41;
constexpr std::uint32_t kScancodeSpace = 44;
constexpr std::uint32_t kScancodeF4 = 61;
constexpr std::uint32_t kScancodeLeftShift = 225;
constexpr std::uint32_t kScancodeRightShift = 229;
enum MoveKey : std::size_t { kForward, kBack, kLeft, kRight, kDown, kUp, kFast };
constexpr std::array<const char *, 3> kCameraModeNames = {"Orbit", "Fly", "First person"};
constexpr const char *kCameraHelp[] = {
    "Right drag: turn. Wheel: closer. Middle drag or W A S D: move the target.",
    "Hold the right button: look. W A S D Q E: move. Shift: faster. Wheel: speed.",
    "Mouse held: look. W A S D: walk. Space, C: up, down. Esc: let the mouse go.",
};
constexpr Vec3 kNoScale{1.0f, 1.0f, 1.0f}; // a camera's transform

// The debug shapes (RunicDocs › Debug drawing: the palette means the same in every system).
constexpr float kGridHalf = 6.0f;
constexpr float kGridSpacing = 1.0f;
constexpr PackedColor kGridColor = Runic::RenderData::kDebugInactive;
constexpr float kAxisLength = 1.5f;
constexpr PackedColor kAxisX = PackABGR(235, 64, 52);
constexpr PackedColor kAxisY = PackABGR(80, 220, 120);
constexpr PackedColor kAxisZ = PackABGR(90, 150, 255);
constexpr Vec3 kCapsuleBottom{-2.5f, 0.5f, 1.0f};
constexpr Vec3 kCapsuleTop{-2.5f, 1.7f, 1.0f};
constexpr float kCapsuleRadius = 0.5f;
constexpr Vec3 kSphereCenter{2.5f, 1.0f, -1.5f};
constexpr float kSphereRadius = 0.8f;
constexpr Vec3 kArcOrigin{2.0f, 0.02f, 2.0f};
constexpr float kArcInner = 0.5f;
constexpr float kArcOuter = 2.0f;
constexpr float kArcAngle = 1.6f;
constexpr float kArcHeight = 1.0f;
constexpr Vec3 kRayOrigin{0.0f, 1.8f, 0.0f};
constexpr float kRayLength = 3.0f;
constexpr float kRayTurnsPerSecond = 0.1f;
constexpr Vec3 kBoxMin{-3.5f, 0.0f, -3.5f};
constexpr Vec3 kBoxMax{-1.5f, 1.0f, -2.0f};
constexpr std::uint8_t kFillAlpha = 96; // the filled shapes show what is behind them
constexpr Vec3 kFillA{-1.0f, 0.03f, 2.5f};
constexpr Vec3 kFillB{1.0f, 0.03f, 2.5f};
constexpr Vec3 kFillC{0.0f, 0.03f, 4.2f};
constexpr Vec3 kPaneA{-1.5f, 0.0f, -0.8f};
constexpr Vec3 kPaneB{-1.5f, 1.5f, -0.8f};
constexpr Vec3 kPaneC{-0.2f, 1.5f, -2.2f};
constexpr Vec3 kPaneD{-0.2f, 0.0f, -2.2f};
constexpr Vec3 kTitlePosition{0.0f, 3.4f, 0.0f};
constexpr Vec3 kCapsuleLabel{-2.5f, 2.5f, 1.0f};
constexpr Vec3 kSphereLabel{2.5f, 2.1f, -1.5f};
constexpr Vec3 kArcLabel{3.0f, 1.3f, 3.0f};
constexpr const char *kCapsuleText = "capsule";
constexpr const char *kSphereText = "sphere";
constexpr const char *kArcText = "arc volume";
constexpr const char *kTitleText = "Runic debug drawing";

// A unit cube's faces: the normal and two axes along the face (their cross product is the normal, so the corners
// below wind clockwise seen from outside: Godot's front faces).
struct Face {
    Vec3 normal;
    Vec3 u;
    Vec3 v;
};
constexpr std::array<Face, kCubeFaces> kFaces = {{
    {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
    {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
    {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}},
    {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
    {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
    {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
}};
// The corners of a face as (u, v) signs, and its two triangles.
constexpr std::array<std::array<float, 2>, kFaceCorners> kCornerSigns = {{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
constexpr std::array<std::uint32_t, 6> kFaceTriangles = {0, 2, 1, 0, 3, 2};

struct MeshArrays {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<std::uint32_t> indices;
};

void AddFace(MeshArrays &mesh, const Face &face, Vec3 center, float halfU, float halfV, float halfN) {
    const auto first = static_cast<std::uint32_t>(mesh.positions.size());
    for (const auto &[su, sv] : kCornerSigns) {
        mesh.positions.push_back(center + face.normal * halfN + face.u * (su * halfU) + face.v * (sv * halfV));
        mesh.normals.push_back(face.normal);
    }
    for (const std::uint32_t corner : kFaceTriangles) {
        mesh.indices.push_back(first + corner);
    }
}

MeshArrays Cube() {
    MeshArrays mesh;
    for (const Face &face : kFaces) {
        AddFace(mesh, face, Runic::Math::kZero3, kCubeHalf, kCubeHalf, kCubeHalf);
    }
    return mesh;
}

MeshArrays Ground() {
    MeshArrays mesh;
    constexpr std::size_t kTopFace = 2;
    AddFace(mesh, kFaces[kTopFace], Runic::Math::kZero3, kGroundHalf, kGroundHalf, 0.0f);
    return mesh;
}

// A transform whose -Z looks from eye towards target, Y up.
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

Vec3 Direction(float yaw, float pitch) {
    return {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
}

Mat4 Translation(Vec3 offset) {
    Mat4 m(1.0f);
    m[3] = Vec4(offset, 1.0f);
    return m;
}

} // namespace

DebugSceneLayer::DebugSceneLayer(Runic::Window::WindowLayer &window, Runic::RenderData::RenderFrameExchange *frames)
    : Layer("DebugScene"), m_Window(window), m_Frames(frames) {
    ResetCamera();
}

DebugSceneLayer::~DebugSceneLayer() = default;

Runic::Core::Result<void> DebugSceneLayer::OnAttach(Runic::Application::LayerContext &context) {
    if (const auto path = context.Command().ValueOf(kScreenshotFlag); path && !path->empty()) {
        m_ScreenshotPath = std::string(*path);
    }
    Runic::Window::Window *window = m_Window.GetWindow();
    if (window == nullptr) {
        RUNIC_LOG_INFO("RUNIC: renderer: no window, nothing to draw");
        return {};
    }
    RenderDeviceSpec spec;
    spec.applicationName = kApplicationName;
    spec.window = window;
    auto device = RenderDevice::Create(spec);
    if (!device) {
        RUNIC_LOG_WARNING("RUNIC: renderer: no Vulkan device ({}); the client runs without drawing",
                          device.GetError().message);
        return {};
    }
    m_Device = std::move(device).Value();
    if (auto created = CreateScene(); !created) {
        RUNIC_LOG_ERROR("RUNIC: renderer: {}; the client runs without drawing", created.GetError().message);
        m_Scene.reset();
        m_Device.reset();
        return {};
    }
#if RUNIC_CLIENT_DEV_OVERLAY
    m_MainThread.emplace(m_Timeline, kMainThreadName);
    Runic::DevOverlay::DevOverlaySpec overlay;
    overlay.device = m_Device.get();
    overlay.screen = m_Screen;
    overlay.scene = m_Scene.get();
    overlay.timeline = &m_Timeline;
    auto layer = std::make_unique<Runic::DevOverlay::DevOverlayLayer>(overlay);
    m_Overlay = layer.get();
    context.PushOverlay(std::move(layer));
    RUNIC_LOG_INFO("RUNIC: development overlay on (F1 overlay, F2 debug shapes, F3 view mode)");
#else
    (void)context;
#endif
    return {};
}

Runic::Core::Result<void> DebugSceneLayer::CreateScene() {
    m_Screen = kMainWindowId; // RenderDevice::Create made the window's screen
    auto scene = SceneRenderer::Create(*m_Device);
    if (!scene) {
        return scene.GetError();
    }
    m_Scene = std::move(scene).Value();
    if (m_Frames == nullptr) {
        if (auto built = CreateOwnScene(); !built) {
            return built;
        }
    }
    if (m_Cooked != nullptr) {
        if (auto built = CreateCookedMeshes(); !built) {
            return built;
        }
    }

    DirectionalLightSpec sun;
    sun.energy = kSunEnergy;
    sun.shadow = true;
    sun.shadowMaxDistance = kShadowDistance;
    const Vec3 toSun = Direction(kSunYawRadians, kSunElevationRadians);
    m_Scene->CreateDirectionalLight(sun, LookFrom(toSun, Runic::Math::kZero3));
    m_Scene->SetEnvironment(kEnvironment);
    EnsureTargetSize();
    return m_Target ? Runic::Core::Result<void>{} : Runic::Core::Fail("the scene's render target");
}

Runic::Core::Result<void> DebugSceneLayer::CreateOwnScene() {
    auto shader = m_Scene->CreateMaterialShader({kMaterialPath, kMaterialCode});
    if (!shader) {
        return shader.GetError();
    }
    const MaterialId cubeMaterial = m_Scene->CreateMaterial(shader.Value());
    const MaterialId groundMaterial = m_Scene->CreateMaterial(shader.Value());
    if (auto set = m_Scene->SetMaterialParameter(cubeMaterial, kAlbedoParameter, kCubeColor); !set) {
        return set.GetError();
    }
    if (auto set = m_Scene->SetMaterialParameter(groundMaterial, kAlbedoParameter, kGroundColor); !set) {
        return set.GetError();
    }
    const MeshArrays cube = Cube();
    const MeshArrays ground = Ground();
    const MeshSurfaceData cubeSurface{cube.positions, cube.normals, {}, {}, cube.indices, cubeMaterial, {}, {}};
    const MeshSurfaceData groundSurface{ground.positions, ground.normals, {}, {},
                                        ground.indices,   groundMaterial, {}, {}};
    const MeshId cubeMesh = m_Scene->CreateMesh({&cubeSurface, 1});
    const MeshId groundMesh = m_Scene->CreateMesh({&groundSurface, 1});
    if (!cubeMesh || !groundMesh) {
        return Runic::Core::Fail("the scene's meshes could not be created");
    }
    m_Scene->CreateInstance(cubeMesh, Translation(kCubeCenter));
    m_Scene->CreateInstance(groundMesh, Mat4(1.0f));
    return {};
}

Runic::Core::Result<void> DebugSceneLayer::CreateCookedMeshes() {
    auto shader = m_Scene->CreateMaterialShader({kMaterialPath, kMaterialCode});
    if (!shader) {
        return shader.GetError();
    }
    const MaterialId material = m_Scene->CreateMaterial(shader.Value());
    if (auto set = m_Scene->SetMaterialParameter(material, kAlbedoParameter, kCookedColor); !set) {
        return set.GetError();
    }
    std::vector<MeshId> meshes;
    for (const CookedWorld::Mesh &mesh : m_Cooked->meshes) {
        const MeshSurfaceData surface{mesh.positions, mesh.normals, {}, {}, mesh.indices, material, {}, {}};
        const MeshId made = m_Scene->CreateMesh({&surface, 1});
        if (!made) {
            return Runic::Core::Fail(std::format("the cooked mesh {} could not be created", mesh.name));
        }
        meshes.push_back(made);
    }
    for (const CookedWorld::Placed &placed : m_Cooked->placed) {
        const Runic::RenderData::RenderCell cell = Runic::RenderData::CellOf(placed.position);
        const Mat4 transform = Runic::Math::ComposeTransform(Runic::RenderData::OffsetInCell(placed.position, cell),
                                                             placed.rotation, placed.scale);
        m_Scene->CreateInstance(meshes[placed.mesh], cell, transform);
    }
    RUNIC_LOG_INFO("RUNIC: cooked world: {} meshes, {} instances in their render cells", meshes.size(),
                   m_Cooked->placed.size());
    return {};
}

void DebugSceneLayer::EnsureTargetSize() {
    const Extent size{std::uint32_t(std::max(m_Device->ScreenGetWidth(m_Screen), 0)),
                      std::uint32_t(std::max(m_Device->ScreenGetHeight(m_Screen), 0))};
    if (size.width == 0 || size.height == 0 ||
        (m_Target && size.width == m_TargetSize.width && size.height == m_TargetSize.height)) {
        return;
    }
    if (m_Target) {
        m_Scene->Free(m_Target);
        m_TargetResizes++;
    }
    m_Target = m_Scene->CreateRenderTarget(size);
    m_TargetSize = size;
}

CameraSpec DebugSceneLayer::Camera() const {
    if (m_Frames != nullptr) {
        return m_FrameCamera;
    }
    CameraSpec camera;
    camera.fovDegrees = kCameraFovDegrees;
    const Vec3 eye = Eye();
    camera.transform = LookFrom(eye, eye - Direction(m_Yaw, m_Pitch));
    return camera;
}

Vec3 DebugSceneLayer::Eye() const {
    return m_CameraMode == CameraMode::Orbit ? m_OrbitTarget + Direction(m_Yaw, m_Pitch) * m_Distance : m_FlyEye;
}

void DebugSceneLayer::ResetCamera() {
    m_OrbitTarget = kOrbitTarget;
    m_Yaw = kStartYaw;
    m_Pitch = kStartPitch;
    m_Distance = kStartDistance;
    m_FlySpeed = kStartFlySpeedMps;
    m_FlyEye = Eye();
}

// The view stays where it is when the mode changes: fly and first person start at the orbit's eye, the orbit goes
// back around a target in front of the eye.
void DebugSceneLayer::SetCameraMode(CameraMode mode) {
    if (mode == m_CameraMode) {
        return;
    }
    const Vec3 eye = Eye();
    m_CameraMode = mode;
    if (mode == CameraMode::Orbit) {
        m_Pitch = Runic::Math::Clamp(m_Pitch, kMinPitch, kMaxPitch);
        m_OrbitTarget = eye - Direction(m_Yaw, m_Pitch) * m_Distance;
    } else {
        m_FlyEye = eye;
        if (mode == CameraMode::FirstPerson) {
            m_FlyEye.y = kEyeHeightM;
        }
    }
    if (Runic::Window::Window *window = m_Window.GetWindow()) {
        static_cast<void>(window->SetMouseCaptured(mode == CameraMode::FirstPerson));
    }
    m_Turning = false;
    m_Panning = false;
}

void DebugSceneLayer::MoveCamera(float seconds) {
    const auto held = [this](MoveKey key) { return m_MoveKeys[key] ? 1.0f : 0.0f; };
    const float forward = held(kForward) - held(kBack);
    const float sideways = held(kRight) - held(kLeft);
    const float rise = held(kUp) - held(kDown);
    if (forward == 0.0f && sideways == 0.0f && rise == 0.0f) {
        return;
    }
    const float speed = m_FlySpeed * (m_MoveKeys[kFast] ? kFastMultiplier : 1.0f) * seconds;
    const Vec3 look = -Direction(m_Yaw, m_Pitch);
    const Vec3 flatLook = Runic::Math::Normalize(Vec3(look.x, 0.0f, look.z));
    const Vec3 right = Runic::Math::Normalize(Runic::Math::Cross(flatLook, Runic::Math::kUp));
    switch (m_CameraMode) {
    case CameraMode::Orbit:
        m_OrbitTarget += (flatLook * forward + right * sideways) * speed;
        break;
    case CameraMode::Fly:
        m_FlyEye += (look * forward + right * sideways + Runic::Math::kUp * rise) * speed;
        break;
    case CameraMode::FirstPerson:
        m_FlyEye += (flatLook * forward + right * sideways + Runic::Math::kUp * rise) * speed;
        break;
    }
}

void DebugSceneLayer::BuildDebugGeometry(float seconds) {
    m_Debug.Clear();
    DebugDraw world(m_Debug, DebugBatch::WorldDepth);
    world.DrawGridXZ(kGridHalf, kGridSpacing, kGridColor);
    world.DrawArrow(Runic::Math::kZero3, Runic::Math::kUnitX * kAxisLength, kAxisX);
    world.DrawArrow(Runic::Math::kZero3, Runic::Math::kUnitY * kAxisLength, kAxisY);
    world.DrawArrow(Runic::Math::kZero3, Runic::Math::kUnitZ * kAxisLength, kAxisZ);
    world.DrawCapsule(kCapsuleBottom, kCapsuleTop, kCapsuleRadius, Runic::RenderData::kDebugPredicted);
    world.DrawSphere(kSphereCenter, kSphereRadius, Runic::RenderData::kDebugBeneficial);
    world.DrawArcVolume(kArcOrigin, -Runic::Math::kUnitZ, Runic::Math::kUp, kArcInner, kArcOuter, kArcAngle, kArcHeight,
                        Runic::RenderData::kDebugHarmful);
    world.DrawAABB(kBoxMin, kBoxMax, Runic::RenderData::kDebugPhysics);
    const float rayAngle = Runic::Math::kTwoPi * kRayTurnsPerSecond * seconds;
    world.DrawRay(kRayOrigin, {std::cos(rayAngle), 0.0f, std::sin(rayAngle)}, kRayLength,
                  Runic::RenderData::kDebugQuery);
    // Filled shapes with opacity: a triangle on the ground and a pane standing in front of the box.
    world.FillTriangle(kFillA, kFillB, kFillC, WithAlpha(Runic::RenderData::kDebugAuthoritative, kFillAlpha));
    const PackedColor pane = WithAlpha(Runic::RenderData::kDebugBeneficial, kFillAlpha);
    world.FillTriangle(kPaneA, kPaneB, kPaneC, pane);
    world.FillTriangle(kPaneA, kPaneC, kPaneD, pane);
    world.DrawText(kCapsuleLabel, kCapsuleText, Runic::RenderData::kDebugText);
    world.DrawText(kSphereLabel, kSphereText, Runic::RenderData::kDebugText);
    world.DrawText(kArcLabel, kArcText, Runic::RenderData::kDebugText);
    // The title: always visible (the Overlay batch) unless the layer's development UI turns that off.
    DebugDraw title(m_Debug, m_TextOnTop ? DebugBatch::Overlay : DebugBatch::WorldDepth);
    title.DrawText(kTitlePosition, kTitleText, Runic::RenderData::kDebugText);
}

void DebugSceneLayer::PresentNewestFrame() {
    const Runic::RenderData::RenderFrame *frame = m_Frames->ReadNewest();
    if (frame == nullptr) {
        return;
    }
    RUNIC_ZONE("Client.DebugScene.Present");
    m_LastPresent = m_Scene->PresentShapes(frame->shapes);
    m_ShapesCreated += m_LastPresent.created;
    m_ShapesUpdated += m_LastPresent.updated;
    ++m_FramesPresented;
    m_Scene->SetDebugGeometry(frame->debug, &m_Frames->Meshes());
    // Slice 11: the frame's physics geometry, in its own layer (EDT-3's physics geometry layer).
    m_Scene->SetPhysicsGeometry(frame->physics, &m_Frames->Meshes());
    // The frame's camera, relative to its 64-bit origin: the scene's space starts there (REN-5).
    const Runic::RenderData::Camera &view = frame->camera;
    m_FrameCamera.transform = Runic::Math::ComposeTransform(view.position, view.rotation, kNoScale);
    m_FrameCamera.fovDegrees = view.verticalFovRadians / Runic::Math::kRadiansPerDegree;
    m_FrameCamera.zNear = view.nearPlaneM;
    m_FrameCamera.zFar = view.farPlaneM;
    m_FrameCamera.origin = frame->origin;
}

void DebugSceneLayer::WriteScreenshot() {
    m_Scene->Render(m_Target, Camera());
    // texture_get_data flushes and waits for the GPU itself.
    const std::vector<std::uint8_t> rgba =
        m_Device->TextureGetData(m_Scene->GetRenderTargetTexture(m_Target), kScreenshotLayer);
    const std::size_t pixels = std::size_t(m_TargetSize.width) * m_TargetSize.height;
    if (rgba.size() < pixels * kRgbaBytes) {
        RUNIC_LOG_WARNING("RUNIC: screenshot: the target could not be read");
        return;
    }
    std::ofstream file(m_ScreenshotPath, std::ios::binary);
    file << kPpmMagic << '\n' << m_TargetSize.width << ' ' << m_TargetSize.height << '\n' << kPpmMaxValue << '\n';
    for (std::size_t i = 0; i < pixels; i++) {
        file.write(reinterpret_cast<const char *>(rgba.data() + i * kRgbaBytes), kRgbBytes);
    }
    RUNIC_LOG_INFO("RUNIC: screenshot: {} ({}x{})", m_ScreenshotPath, m_TargetSize.width, m_TargetSize.height);
}

void DebugSceneLayer::OnDetach() {
    if (m_Device && m_Target && !m_ScreenshotPath.empty()) {
        WriteScreenshot();
    }
    if (m_Device && m_Frames != nullptr) {
        RUNIC_LOG_INFO("RUNIC: presenter: {} frames presented, {} shapes held, {} made, {} updated", m_FramesPresented,
                       m_Scene->PresentedShapeCount(), m_ShapesCreated, m_ShapesUpdated);
    }
    if (m_Device) {
        RUNIC_LOG_INFO("RUNIC: renderer: {} frames drawn", m_FramesDrawn);
        if (m_Cooked != nullptr) {
            RUNIC_LOG_INFO("RUNIC: cooked world: up to {} instances visible", m_MostVisibleInstances);
        }
        const ValidationReport report = m_Device->ValidationMessages();
        if (report.errors > 0 || report.warnings > 0) {
            RUNIC_LOG_WARNING("RUNIC: renderer: validation reported {} errors and {} warnings", report.errors,
                              report.warnings);
        }
    }
    // The overlay above detached first (overlays detach before layers); then the scene, before the window layer
    // below closes the window the swapchain presents to.
    m_Overlay = nullptr;
    m_MainThread.reset();
    m_Scene.reset();
    m_Device.reset();
}

void DebugSceneLayer::OnEvent(Runic::Application::AppEvent &event) {
    using namespace Runic::Application;
    if (const auto *key = event.As<KeyEvent>(); key != nullptr) {
        const auto set = [&](MoveKey move) { m_MoveKeys[move] = key->pressed; };
        switch (key->scancode) {
        case kScancodeW:
            set(kForward);
            break;
        case kScancodeS:
            set(kBack);
            break;
        case kScancodeA:
            set(kLeft);
            break;
        case kScancodeD:
            set(kRight);
            break;
        case kScancodeQ:
        case kScancodeC:
            set(kDown);
            break;
        case kScancodeE:
        case kScancodeSpace:
            set(kUp);
            break;
        case kScancodeLeftShift:
        case kScancodeRightShift:
            set(kFast);
            break;
        case kScancodeF4:
            if (key->pressed && !key->repeat) {
                SetCameraMode(
                    static_cast<CameraMode>((static_cast<std::size_t>(m_CameraMode) + 1) % kCameraModeNames.size()));
            }
            break;
        case kScancodeEscape:
            if (key->pressed && m_CameraMode == CameraMode::FirstPerson) {
                SetCameraMode(CameraMode::Fly); // lets the mouse go, keeps the view
            }
            break;
        default:
            break;
        }
    } else if (const auto *button = event.As<MouseButtonEvent>(); button != nullptr) {
        if (button->button == MouseButton::Right) {
            m_Turning = button->pressed;
            if (m_CameraMode == CameraMode::Fly) {
                if (Runic::Window::Window *window = m_Window.GetWindow()) {
                    static_cast<void>(window->SetMouseCaptured(button->pressed));
                }
            }
        } else if (button->button == MouseButton::Middle) {
            m_Panning = button->pressed;
        }
    } else if (const auto *move = event.As<MouseMoveEvent>(); move != nullptr) {
        const bool looking = m_CameraMode == CameraMode::FirstPerson || m_Turning;
        if (looking) {
            m_Yaw -= move->deltaX * kRadiansPerPixel;
            const float pitchMin = m_CameraMode == CameraMode::Orbit ? kMinPitch : -kMaxLookPitch;
            const float pitchMax = m_CameraMode == CameraMode::Orbit ? kMaxPitch : kMaxLookPitch;
            m_Pitch = Runic::Math::Clamp(m_Pitch + move->deltaY * kRadiansPerPixel, pitchMin, pitchMax);
        } else if (m_Panning && m_CameraMode == CameraMode::Orbit) {
            // The target follows the mouse across the ground, scaled by the distance so it keeps under the cursor.
            const Vec3 look = -Direction(m_Yaw, m_Pitch);
            const Vec3 flatLook = Runic::Math::Normalize(Vec3(look.x, 0.0f, look.z));
            const Vec3 right = Runic::Math::Normalize(Runic::Math::Cross(flatLook, Runic::Math::kUp));
            const float scale = m_Distance * kRadiansPerPixel;
            m_OrbitTarget += (right * -move->deltaX + flatLook * move->deltaY) * scale;
        }
    } else if (const auto *wheel = event.As<MouseWheelEvent>(); wheel != nullptr) {
        if (m_CameraMode == CameraMode::Orbit) {
            m_Distance = Runic::Math::Clamp(m_Distance * std::pow(kDistancePerWheelStep, wheel->deltaY), kMinDistance,
                                            kMaxDistance);
        } else {
            m_FlySpeed = Runic::Math::Clamp(m_FlySpeed * std::pow(kFlySpeedPerWheelStep, wheel->deltaY),
                                            kMinFlySpeedMps, kMaxFlySpeedMps);
        }
    }
}

void DebugSceneLayer::OnUpdate(const Runic::Application::FrameTime &time) {
    if (!m_Scene) {
        return;
    }
    m_FrameStep = std::chrono::duration<double>(time.delta).count();
    if (m_Frames != nullptr) {
        return; // the frames bring their own debug geometry
    }
    RUNIC_ZONE("Client.DebugScene.Update");
    MoveCamera(std::chrono::duration<float>(time.delta).count());
    BuildDebugGeometry(std::chrono::duration<float>(time.sinceStart).count());
    m_Scene->SetDebugGeometry(m_Debug);
}

void DebugSceneLayer::OnRender() {
    if (!m_Device) {
        return;
    }
    RUNIC_ZONE("Client.DebugScene.Render");
    // Godot's RenderingServer::draw: the compositor's frame, by the step OnUpdate was given.
    m_Scene->BeginFrame(m_FrameStep);
    // A minimized window has no area: skip drawing until it has one again.
    if (auto prepared = m_Device->ScreenPrepareForDrawing(m_Screen); prepared) {
        if (m_FramesDrawn == kNoFramesDrawn) {
            // The first prepare made the swap chain: the screen's size is known from here on.
            RUNIC_LOG_INFO("RUNIC: renderer: screen {}x{}", m_Device->ScreenGetWidth(m_Screen),
                           m_Device->ScreenGetHeight(m_Screen));
        }
        EnsureTargetSize();
        if (m_Frames != nullptr) {
            PresentNewestFrame();
        }
        m_Device->DrawCommandBeginLabel(kSceneLabel, kSceneLabelColor);
        m_Scene->Render(m_Target, Camera());
        m_MostVisibleInstances = std::max(m_MostVisibleInstances, m_Scene->LastRenderStats().visibleInstances);
        const DrawListId list = m_Device->DrawListBeginForScreen(m_Screen, kBackground);
        m_Scene->BlitRenderTargetToScreen(list, m_Screen, m_Target);
#if RUNIC_CLIENT_DEV_OVERLAY
        if (m_Overlay != nullptr) {
            m_Overlay->Record(list);
        }
#endif
        m_Device->DrawListEnd();
        m_Device->DrawCommandEndLabel();
    }
    m_Scene->EndFrame(kPresentScreens);
    const std::uint64_t frames = ++m_FramesDrawn;
    if (frames % kReportEveryFrames == 0) {
        const RenderStats &stats = m_Scene->LastRenderStats();
        RUNIC_LOG_INFO("RUNIC: renderer: {} frames, screen {}x{}, {} target resizes; {} objects, {} draw calls", frames,
                       m_Device->ScreenGetWidth(m_Screen), m_Device->ScreenGetHeight(m_Screen), m_TargetResizes,
                       stats.visible.objects, stats.visible.drawCalls);
    }
}

void DebugSceneLayer::OnDevUI() {
#if RUNIC_CLIENT_DEV_OVERLAY
    // The layer's own development UI (DEV-1's OnDevUI): the camera and the title's batch.
    constexpr ImVec2 kWindowPosition{10.0f, 420.0f};
    constexpr const char *kWindowTitle = "Debug scene";
    ImGui::SetNextWindowPos(kWindowPosition, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(kWindowTitle)) {
        if (m_Frames != nullptr) {
            const RenderStats &stats = m_Scene->LastRenderStats();
            ImGui::Text("Frames from the RenderFrame: %llu", static_cast<unsigned long long>(m_FramesPresented));
            ImGui::Text("Shapes held %u; last frame: %u made, %u updated, %u freed%s", m_Scene->PresentedShapeCount(),
                        m_LastPresent.created, m_LastPresent.updated, m_LastPresent.freed,
                        m_LastPresent.applied ? "" : " (nothing changed)");
            ImGui::Text("Origin (%.2f, %.2f, %.2f); %u cell offsets", m_FrameCamera.origin.x, m_FrameCamera.origin.y,
                        m_FrameCamera.origin.z, stats.cellOffsets);
            ImGui::End();
            return;
        }
        ImGui::TextUnformatted("Camera (F4)");
        for (std::size_t i = 0; i < kCameraModeNames.size(); ++i) {
            if (ImGui::RadioButton(kCameraModeNames[i], static_cast<std::size_t>(m_CameraMode) == i)) {
                SetCameraMode(static_cast<CameraMode>(i));
            }
            if (i + 1 < kCameraModeNames.size()) {
                ImGui::SameLine();
            }
        }
        ImGui::TextDisabled("%s", kCameraHelp[static_cast<std::size_t>(m_CameraMode)]);
        const Vec3 eye = Eye();
        ImGui::Text("Eye (%.1f, %.1f, %.1f), yaw %.2f, pitch %.2f", eye.x, eye.y, eye.z, m_Yaw, m_Pitch);
        if (m_CameraMode == CameraMode::Orbit) {
            ImGui::Text("Distance %.1f m", m_Distance);
        } else {
            ImGui::Text("Speed %.1f m/s", m_FlySpeed);
        }
        ImGui::Checkbox("Title always on top", &m_TextOnTop);
        if (ImGui::Button("Reset camera")) {
            SetCameraMode(CameraMode::Orbit);
            ResetCamera();
        }
    }
    ImGui::End();
#endif
}

} // namespace RunicClient

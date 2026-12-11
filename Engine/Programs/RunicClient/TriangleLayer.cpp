#include "TriangleLayer.hpp"

#include "ClientShaders.hpp"
#include "Log.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <span>

namespace RunicClient {

using namespace Runic::Renderer;

namespace {

constexpr const char *kApplicationName = "RunicClient";
constexpr std::uint32_t kTintSet = 0;
constexpr std::uint32_t kTintBinding = 0;
constexpr std::uint32_t kPositionLocation = 0;
constexpr std::uint32_t kTriangleVertexCount = 3;
constexpr std::uint32_t kOneInstance = 1;
constexpr std::uint64_t kNoOffset = 0;
constexpr std::uint32_t kPositionOffset = 0;
constexpr std::size_t kOneItem = 1; // a span over a single value
// x, y of each corner in clip space (y points down in Vulkan).
constexpr std::array<float, 6> kCorners{0.0f, -0.6f, 0.6f, 0.6f, -0.6f, 0.6f};
constexpr std::uint32_t kCornerStride = 2 * sizeof(float);
constexpr ClearColor kBackground{0.05f, 0.06f, 0.09f, 1.0f};
constexpr LabelColor kTriangleLabelColor{0.9f, 0.6f, 0.2f, 1.0f};
constexpr const char *kTriangleLabel = "RunicClient triangle";
// The tint: each channel a sine of the time, a third of a turn apart, between kTintLow and 1.
constexpr float kTintLow = 0.25f;
constexpr float kTintSpan = 1.0f - kTintLow;
constexpr float kTintCyclesPerSecond = 0.2f;
constexpr float kTwoPi = 6.28318530718f;
constexpr float kThirdTurn = kTwoPi / 3.0f;
constexpr float kHalf = 0.5f;
constexpr float kOpaque = 1.0f;
// How often the layer reports frames, in frames.
constexpr std::uint64_t kReportEveryFrames = 600;

Runic::Math::Vec4 TintAt(float seconds) {
    const float phase = kTwoPi * kTintCyclesPerSecond * seconds;
    const auto channel = [&](float offset) { return kTintLow + kTintSpan * kHalf * (1.0f + std::sin(phase + offset)); };
    return {channel(0.0f), channel(kThirdTurn), channel(2.0f * kThirdTurn), kOpaque};
}

template <class T> std::span<const std::byte> BytesOf(const T &value) {
    return std::as_bytes(std::span<const T>(&value, kOneItem));
}

} // namespace

TriangleLayer::TriangleLayer(Runic::Window::WindowLayer &window) : Layer("Triangle"), m_Window(window) {}

TriangleLayer::~TriangleLayer() = default;

Runic::Core::Result<void> TriangleLayer::OnAttach(Runic::Application::LayerContext &) {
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
    if (auto created = CreateTriangle(); !created) {
        RUNIC_LOG_ERROR("RUNIC: renderer: {}; the client runs without drawing", created.GetError().message);
        m_Device.reset();
    }
    return {};
}

Runic::Core::Result<void> TriangleLayer::CreateTriangle() {
    auto screen = m_Device->CreateScreen(*m_Window.GetWindow());
    if (!screen) {
        return screen.GetError();
    }
    m_Screen = screen.Value();

    ShaderSpec shader;
    shader.name = "engine:client_triangle";
    shader.stages = {{ShaderStage::Vertex, kTriangleVertex}, {ShaderStage::Fragment, kTriangleFragment}};
    shader.uniformSets = {{{kTintBinding, UniformType::UniformBuffer, ShaderStages::Fragment}}};
    m_Shader = m_Device->CreateShader(shader);

    RenderPipelineSpec pipeline;
    pipeline.name = "engine:client_triangle";
    pipeline.shader = m_Shader;
    pipeline.framebufferFormat = m_Device->GetScreenInfo(m_Screen).format;
    pipeline.vertexLayout = {kCornerStride, {{kPositionLocation, DataFormat::R32G32Sfloat, kPositionOffset}}};
    m_Pipeline = m_Device->CreateRenderPipeline(pipeline);

    m_Vertices = m_Device->CreateBuffer(
        {sizeof(kCorners), BufferUsage::Vertex, "engine:client_corners", std::as_bytes(std::span(kCorners))});
    m_TintColor = TintAt(0.0f);
    m_Tint = m_Device->CreateBuffer(
        {sizeof(m_TintColor), BufferUsage::Uniform, "engine:client_tint", BytesOf(m_TintColor)});
    const Uniform tint{kTintBinding, UniformType::UniformBuffer, m_Tint, {}};
    m_TintSet = m_Device->CreateUniformSet({&tint, kOneItem}, m_Shader, kTintSet);
    if (!m_Shader || !m_Pipeline || !m_Vertices || !m_Tint || !m_TintSet) {
        return Runic::Core::Fail("the triangle's GPU objects could not be created");
    }
    return {};
}

void TriangleLayer::OnDetach() {
    if (m_Device) {
        RUNIC_LOG_INFO("RUNIC: renderer: {} frames drawn", m_Device->FramesDrawn());
        const ValidationReport report = m_Device->ValidationMessages();
        if (report.errors > 0 || report.warnings > 0) {
            RUNIC_LOG_WARNING("RUNIC: renderer: validation reported {} errors and {} warnings", report.errors,
                              report.warnings);
        }
    }
    // Before the window layer below closes the window the swapchain presents to.
    m_Device.reset();
}

void TriangleLayer::OnUpdate(const Runic::Application::FrameTime &time) {
    if (!m_Device) {
        return;
    }
    m_TintColor = TintAt(std::chrono::duration<float>(time.sinceStart).count());
    (void)m_Device->UpdateBuffer(m_Tint, kNoOffset, BytesOf(m_TintColor));
}

void TriangleLayer::OnRender() {
    if (!m_Device) {
        return;
    }
    // A minimized window has no area: skip drawing until it has one again.
    if (auto prepared = m_Device->PrepareScreen(m_Screen); prepared) {
        m_Device->BeginLabel(kTriangleLabel, kTriangleLabelColor);
        const DrawListId list = m_Device->DrawListBeginForScreen(m_Screen, kBackground);
        m_Device->DrawListBindRenderPipeline(list, m_Pipeline);
        m_Device->DrawListBindUniformSet(list, m_TintSet, kTintSet);
        m_Device->DrawListBindVertexBuffer(list, m_Vertices, kNoOffset);
        m_Device->DrawListDraw(list, kTriangleVertexCount, kOneInstance);
        m_Device->DrawListEnd();
        m_Device->EndLabel();
    }
    m_Device->SwapBuffers();
    const std::uint64_t frames = m_Device->FramesDrawn();
    if (frames % kReportEveryFrames == 0) {
        const ScreenInfo info = m_Device->GetScreenInfo(m_Screen);
        RUNIC_LOG_INFO("RUNIC: renderer: {} frames, screen {}x{}, {} resizes", frames, info.size.width,
                       info.size.height, info.resizes);
    }
}

} // namespace RunicClient

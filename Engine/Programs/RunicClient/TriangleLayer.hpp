#pragma once

// Slice 2 (Render device): RunicClient draws a triangle on the window through Runic::Renderer, every
// frame, with its tint shifting over time; a resize recreates the swapchain. With no window
// (--headless) the layer draws nothing; with no Vulkan GPU it logs why and the client runs on.

#include "Layer.hpp"
#include "RenderDevice.hpp"
#include "WindowLayer.hpp"

#include <memory>

namespace RunicClient {

class TriangleLayer final : public Runic::Application::Layer {
  public:
    explicit TriangleLayer(Runic::Window::WindowLayer &window);
    ~TriangleLayer() override;

    Runic::Core::Result<void> OnAttach(Runic::Application::LayerContext &context) override;
    void OnDetach() override;
    void OnUpdate(const Runic::Application::FrameTime &time) override;
    void OnRender() override;

  private:
    Runic::Core::Result<void> CreateTriangle();

    Runic::Window::WindowLayer &m_Window;
    std::unique_ptr<Runic::Renderer::RenderDevice> m_Device;
    Runic::Renderer::ScreenId m_Screen;
    Runic::Renderer::ShaderId m_Shader;
    Runic::Renderer::RenderPipelineId m_Pipeline;
    Runic::Renderer::BufferId m_Vertices;
    Runic::Renderer::BufferId m_Tint;
    Runic::Renderer::UniformSetId m_TintSet;
    Runic::Math::Vec4 m_TintColor{};
};

} // namespace RunicClient

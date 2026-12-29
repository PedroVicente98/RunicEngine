#pragma once
/**************************************************************************/
/*  render_forward_clustered.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp; rewritten in Runic types.
// Godot's RenderForwardClustered for the passes Stage A draws (REN-3): the directional shadows into their atlas, the
// depth prepass, the opaque pass, the alpha pass sorted back to front (REN-4) and the tonemapper into the render
// target, with the view modes Stage A has (unshaded, wireframe, overdraw; REN-4) and Godot's render info, with the
// scene shader's uniform sets (the base set, one render pass set per pass), the scene data uniform buffers
// (RenderSceneDataRD::update_ubo), the instance buffers, the directional lights' buffer
// (LightStorage::update_light_buffers) and the DFG lookup texture. The culling and the shadow cameras come from
// SceneCull (RendererSceneCull's part).

#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/TextureStorage.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

class RenderForwardClustered {
  public:
    RenderForwardClustered(RenderDevice &device, TextureStorage &textures, MaterialStorage &materials,
                           MeshStorage &meshes, SceneShaderForwardClustered &sceneShader);
    ~RenderForwardClustered();
    RenderForwardClustered(const RenderForwardClustered &) = delete;
    RenderForwardClustered &operator=(const RenderForwardClustered &) = delete;

    // The constructor's GPU state: the DFG lookup texture, the directional shadow atlas, the base
    // uniform set, the tonemapper.
    Core::Result<void> Initialize();

    // Records the frame: shadows, depth prepass, opaque pass, alpha pass, tonemap into the texture storage's render
    // target (its framebuffer, as Godot's tonemapper writes render_target_get_rd_framebuffer), in the view mode (the
    // lights are the caller's to empty for unshaded and overdraw, as Godot's render_scene does). Counts Godot's render
    // info into stats.
    void Render(const CulledScene &data, Core::Rid renderTarget, ViewMode mode, RenderStats &stats);

    // Drops the render buffers made for a render target (it is going away).
    void ForgetRenderTarget(Core::Rid renderTarget);

    // _indices_to_primitives: the primitives a surface's indices (or vertices) draw.
    static std::uint32_t IndicesToPrimitives(RSE::PrimitiveType primitive, std::uint32_t indices);

    // The defines Godot's constructor gives the scene shader's init (every variant gets them), with the project
    // settings at their defaults. Until step 6, part 4 ports the constructor whole and this renderer owns its scene
    // shader, the scene renderer passes them on.
    static std::string SceneShaderDefines();

  private:
    friend class SceneShaderForwardClustered;

    enum : std::uint32_t {
        SCENE_UNIFORM_SET = 0,
        RENDER_PASS_UNIFORM_SET = 1,
        TRANSFORMS_UNIFORM_SET = 2,
        MATERIAL_UNIFORM_SET = 3,
    };

    struct Pass;
    struct RenderBuffers;

    // _update_shader_quality_settings: the scene shader's default specialization from the project's settings.
    void UpdateShaderQualitySettings();

    RenderBuffers *BuffersFor(Core::Rid renderTarget, Extent size);
    bool UpdateLights(const CulledScene &data);
    void DrawList(const Pass &pass, const std::vector<RenderSurface> &surfaces, std::size_t first, std::size_t count,
                  SceneShaderForwardClustered::PipelineVersion version, bool reverseCull, FramebufferFormatId format,
                  bool transparent);
    // tonemap.pipelines[mode].get_render_pipeline: the tonemapper's pipeline for the target's framebuffer format.
    RenderPipelineId TonemapPipeline(FramebufferFormatId format);
    bool PreparePass(Pass &pass, const std::vector<RenderSurface> &surfaces, const SceneDataInput &scene,
                     Extent screenSize, std::uint32_t clusterSize, std::uint32_t clusterMaxElements,
                     bool useDirectionalShadowAtlas, const RenderBuffers *buffers);

    RenderDevice &m_Device;
    TextureStorage &m_Textures;
    MaterialStorage &m_Materials;
    MeshStorage &m_Meshes;
    SceneShaderForwardClustered &m_SceneShader;

    DrawListId m_CurrentList; // the list being recorded (the device has one open at a time)
    bool m_Wireframe = false; // this frame's view mode is wireframe
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::Renderer::Detail

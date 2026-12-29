#pragma once
/**************************************************************************/
/*  render_data_rd.h                                                      */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_data_rd.h; rewritten in Runic types.

// Godot's RenderDataRD: everything the RD scene renderer draws one frame from (the buffers and the scene data, the
// culled instances, lights, probes, voxel GI, decals, lightmaps and fog volumes, the environment, camera attributes
// and compositor, the atlases, the cluster, the shadows and the GI regions), and what its compositor effects are
// given. The RD scene renderer's render_scene fills it (step 6, part 4). Godot's PagedArray and LocalVector are
// std::vectors, its Ref a std::shared_ptr, its Rect2i a Math::Rect2i. Contract: ARCHITECTURE.md.

#include "Rect2i.hpp"
#include "Rid.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Storage/RenderData.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RenderSceneDataRd.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace Runic::Renderer::Detail {

class RenderDataRd : public RenderData {
  public:
    // Access methods to expose data externally
    std::shared_ptr<RenderSceneBuffers> GetRenderSceneBuffers() const override { return renderBuffers; }
    RenderSceneData *GetRenderSceneData() const override { return sceneData; }

    Core::Rid GetEnvironment() const override { return environment; }
    Core::Rid GetCameraAttributes() const override { return cameraAttributes; }

    // Members are publicly accessible within the render engine.
    std::shared_ptr<RenderSceneBuffersRd> renderBuffers;
    RenderSceneDataRd *sceneData = nullptr;

    const std::vector<RenderGeometryInstance *> *instances = nullptr;
    const std::vector<Core::Rid> *lights = nullptr;
    const std::vector<Core::Rid> *reflectionProbes = nullptr;
    const std::vector<Core::Rid> *voxelGiInstances = nullptr;
    const std::vector<Core::Rid> *decals = nullptr;
    const std::vector<Core::Rid> *lightmaps = nullptr;
    const std::vector<Core::Rid> *fogVolumes = nullptr;
    Core::Rid environment;
    Core::Rid cameraAttributes;
    Core::Rid compositor;
    Core::Rid shadowAtlas;
    Core::Rid occluderDebugTex;
    Core::Rid reflectionAtlas;
    Core::Rid reflectionProbe;
    int reflectionProbePass = 0;

    Core::Rid clusterBuffer;
    std::uint32_t clusterSize = 0;
    std::uint32_t clusterMaxElements = 0;

    std::uint32_t directionalLightCount = 0;
    bool directionalLightSoftShadows = false;

    bool lightmapBicubicFilter = false;

    float windowOutputMaxValue = 1.0f;

    RenderingServerTypes::RenderInfo *renderInfo = nullptr;

    /* Viewport data */
    bool transparentBg = false;
    Math::Rect2i renderRegion;

    /* Shadow data */
    const RendererSceneRender::RenderShadowData *renderShadows = nullptr;
    int renderShadowCount = 0;

    std::vector<int> cubeShadows;
    std::vector<int> shadows;
    std::vector<int> directionalShadows;
    std::vector<int> contactShadows;

    /* GI info */
    const RendererSceneRender::RenderSDFGIData *renderSdfgiRegions = nullptr;
    int renderSdfgiRegionCount = 0;
    const RendererSceneRender::RenderSDFGIUpdateData *sdfgiUpdateData = nullptr;

    std::uint32_t voxelGiCount = 0;
};

} // namespace Runic::Renderer::Detail

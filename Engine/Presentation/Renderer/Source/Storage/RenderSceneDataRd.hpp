#pragma once

/**************************************************************************/
/*  render_scene_data_rd.h                                                */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.h; rewritten in Runic types.

// Godot's RenderSceneDataRD: the data of one frame of a viewport (the camera and its previous frame, the views, the
// planes, the shadow and reflection atlases' pixel sizes, the time) that update_ubo loads into the uniform buffer the
// scene shader and the effects read (set 1, binding 0), with Godot's UBO layout and its flags. update_ubo reads the
// scene renderer (its shadow kernels, roughness limiter and environments), the camera attributes, the sky and the
// reflection probes: it is given the scene renderer, which holds the camera attributes, instead of Godot's singletons
// (D58), and what it reads of the sky (checkpoint 4) and the light storage (checkpoint 3) is named in place (D117). A
// Transform3D and a
// Projection are Math::Mat4s; Godot's RendererSceneRender::MAX_RENDER_VIEWS is kMaxRenderViews here; Runic
// builds Godot's single-precision math, so the REAL_T_IS_DOUBLE fields are not taken. The fields Godot leaves
// uninitialized (camera_visible_layers, the radiance sizes, the time and its step) start at zero. Contract:
// ARCHITECTURE.md.

#include "Color.hpp"
#include "Math.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Storage/RenderSceneData.hpp"

#include <cstddef>
#include <cstdint>

namespace Runic::Renderer::Detail {

class RenderingDevice;
class RendererSceneRenderRd;

// This is a container for data related to rendering a single frame of a viewport where we load this data into a UBO
// that can be used by the main scene shader but also by various effects.
class RenderSceneDataRd : public RenderSceneData {
  public:
    static constexpr std::uint32_t kMaxRenderViews = RendererSceneRender::MAX_RENDER_VIEWS;

    bool calculateMotionVectors = false;

    Math::Mat4 camTransform{1.0f};
    Math::Mat4 camProjection{1.0f};
    Math::Vec2 taaJitter{0.0f};
    float taaFrameCount = 0.0f;
    std::uint32_t cameraVisibleLayers = 0;
    bool camOrthogonal = false;
    bool flipY = false;

    // For billboards to cast correct shadows.
    Math::Mat4 mainCamTransform{1.0f};

    // For stereo rendering
    std::uint32_t viewCount = 1;
    Math::Vec3 viewEyeOffset[kMaxRenderViews] = {Math::Vec3(0.0f), Math::Vec3(0.0f)};
    Math::Mat4 viewProjection[kMaxRenderViews] = {Math::Mat4(1.0f), Math::Mat4(1.0f)};

    Math::Mat4 prevCamTransform{1.0f};
    Math::Mat4 prevCamProjection{1.0f};
    Math::Vec2 prevTaaJitter{0.0f};
    Math::Mat4 prevViewProjection[kMaxRenderViews] = {Math::Mat4(1.0f), Math::Mat4(1.0f)};

    float zNear = 0.0f;
    float zFar = 0.0f;

    float lodDistanceMultiplier = 0.0f;
    float screenMeshLodThreshold = 0.0f;

    std::uint32_t directionalLightCount = 0;
    float dualParaboloidSide = 0.0f;
    float opaquePrepassThreshold = 0.0f;
    bool materialUv2Mode = false;
    float emissiveExposureNormalization = 0.0f;
    bool shadowPass = false;

    Math::Vec2 shadowAtlasPixelSize{0.0f};
    Math::Vec2 directionalShadowPixelSize{0.0f};

    float radiancePixelSize = 0.0f;
    float radianceBorderSize = 0.0f;
    Math::Vec2 reflectionAtlasBorderSize{0.0f};

    float time = 0.0f;
    float timeStep = 0.0f;

    Math::Mat4 GetCamTransform() const override;
    Math::Mat4 GetCamProjection() const override;

    std::uint32_t GetViewCount() const override;
    Math::Vec3 GetViewEyeOffset(std::uint32_t view) const override;
    Math::Mat4 GetViewProjection(std::uint32_t view) const override;

    // Godot's create_uniform_buffer reads the device's singleton; here it is given the device.
    BufferId CreateUniformBuffer(RenderingDevice &device);
    // update_ubo: Godot's reads the scene renderer's and the device's singletons; here they are given.
    void UpdateUbo(RendererSceneRenderRd &renderSceneRender, RenderingDevice &device, BufferId uniformBuffer,
                   RSE::ViewportDebugDraw debugMode, Core::Rid env, Core::Rid reflectionProbeInstance,
                   Core::Rid cameraAttributes, bool pancakeShadows, const Math::IVec2 &screenSize,
                   const Math::Vec2 &viewportSize, const Color &defaultBgColor, float luminanceMultiplier,
                   bool opaqueRenderBuffers, bool applyAlphaMultiplier);
    BufferId GetUniformBuffer() const override;

    static constexpr std::uint32_t GetUniformBufferSizeBytes() { return sizeof(UboData); }

  private:
    friend struct RenderSceneDataRdTestAccess; // the tests read the UBO's layout

    BufferId m_UniformBuffer; // loaded into this uniform buffer (supplied externally)

    enum SceneDataFlags {
        SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT = 1 << 0,
        SCENE_DATA_FLAGS_USE_AMBIENT_CUBEMAP = 1 << 1,
        SCENE_DATA_FLAGS_USE_REFLECTION_COLOR = 1 << 2,
        SCENE_DATA_FLAGS_USE_REFLECTION_CUBEMAP = 1 << 3,
        SCENE_DATA_FLAGS_USE_ROUGHNESS_LIMITER = 1 << 4,
        SCENE_DATA_FLAGS_USE_FOG = 1 << 5,
        SCENE_DATA_FLAGS_USE_UV2_MATERIAL = 1 << 6,
        SCENE_DATA_FLAGS_USE_PANCAKE_SHADOWS = 1 << 7,
        SCENE_DATA_FLAGS_IN_SHADOW_PASS = 1 << 8, // Only used by Forward+ renderer.
        SCENE_DATA_FLAGS_MAX
    };

    static constexpr int kMatrixFloats = 16;    // a 4x4 matrix
    static constexpr int kTransformFloats = 12; // a transposed 3x4 transform
    static constexpr int kVec4Floats = 4;
    static constexpr int kKernelFloats = 128; // 32 vec4s

    // This struct is loaded into Set 1 - Binding 0, populated at start of rendering a frame, must match with shader
    // code
    struct Ubo {
        float projectionMatrix[kMatrixFloats];
        float invProjectionMatrix[kMatrixFloats];
        float invViewMatrix[kTransformFloats];
        float viewMatrix[kTransformFloats];

        float projectionMatrixView[kMaxRenderViews][kMatrixFloats];
        float invProjectionMatrixView[kMaxRenderViews][kMatrixFloats];
        float eyeOffset[kMaxRenderViews][kVec4Floats];

        float mainCamInvViewMatrix[kMatrixFloats];

        float viewportSize[2];
        float screenPixelSize[2];

        float directionalPenumbraShadowKernel[kKernelFloats]; // 32 vec4s
        float directionalSoftShadowKernel[kKernelFloats];
        float penumbraShadowKernel[kKernelFloats];
        float softShadowKernel[kKernelFloats];

        float shadowAtlasPixelSize[2];
        float directionalShadowPixelSize[2];

        float radiancePixelSize;
        float radianceBorderSize;
        float reflectionAtlasBorderSize[2];

        std::uint32_t directionalLightCount;
        float dualParaboloidSide;
        float zFar;
        float zNear;

        float roughnessLimiterAmount;
        float roughnessLimiterLimit;
        float opaquePrepassThreshold;
        std::uint32_t flags;

        float radianceInverseXform[kTransformFloats];

        float ambientLightColorEnergy[kVec4Floats];

        float reflectionColor[3];
        std::uint32_t pad;

        float ambientColorSkyMix;
        float fogDensity;
        float fogHeight;
        float fogHeightDensity;

        float fogDepthCurve;
        float fogDepthBegin;
        float fogDepthEnd;
        float fogSunScatter;

        float fogLightColor[3];
        float fogAerialPerspective;

        float time;
        float taaFrameCount; // Used to add break up samples over multiple frames. Value is an integer from 0 to
                             // taa_phase_count -1.
        float taaJitter[2];

        float emissiveExposureNormalization; // Needed to normalize emissive when using physical units.
        float iblExposureNormalization;      // Adjusts for baked exposure.
        std::uint32_t cameraVisibleLayers;
        float passAlphaMultiplier;
    };

    struct UboData {
        Ubo ubo;
        Ubo prevUbo;
    };

    static constexpr std::size_t kUboBytes = 2864; // the std140 size of the shader's SceneData block
    static_assert(sizeof(Ubo) == kUboBytes, "RenderSceneDataRd::Ubo must match the shader's SceneData block");
};

} // namespace Runic::Renderer::Detail

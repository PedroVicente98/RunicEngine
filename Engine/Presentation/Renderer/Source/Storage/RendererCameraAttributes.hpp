#pragma once
/**************************************************************************/
/*  camera_attributes_storage.h                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/camera_attributes_storage.h; rewritten in Runic types.

// Godot's RendererCameraAttributes: a camera's exposure (its multiplier and normalization), its auto exposure and its
// depth of field blur, stored as given, and the depth of field's quality, bokeh shape and jitter, which every camera
// shares. The scene renderer reads it (the exposure in update_ubo and render_scene, the rest in the effects); it comes
// with step 6, part 2, ahead of checkpoint 5 (D126). Godot's singleton (RSG::camera_attributes) is not ported (D58):
// the scene renderer is given it; Godot's static auto exposure counter is a member, so two storages count apart. The
// warnings Godot prints in debug builds when an effect needs another rendering method are in every build (D27),
// against the rendering method the storage is made with, each once per storage. Contract: ARCHITECTURE.md.

#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"

#include <cstdint>
#include <string>

namespace Runic::Renderer::Detail {

class RendererCameraAttributes {
  private:
    struct CameraAttributes {
        float exposureMultiplier = 1.0f;
        float exposureNormalization = 1.0f;
        float exposureSensitivity = 100.0f; // In ISO.

        bool useAutoExposure = false;
        float autoExposureMinSensitivity = 50.0f;
        float autoExposureMaxSensitivity = 800.0f;
        float autoExposureAdjustSpeed = 1.0f;
        float autoExposureScale = 1.0f;
        std::uint64_t autoExposureVersion = 0;

        bool dofBlurFarEnabled = false;
        float dofBlurFarDistance = 10.0f;
        float dofBlurFarTransition = 5.0f;
        bool dofBlurNearEnabled = false;
        float dofBlurNearDistance = 2.0f;
        float dofBlurNearTransition = 1.0f;
        float dofBlurAmount = 0.1f;
    };

    RSE::DOFBlurQuality m_DofBlurQuality = RSE::DOF_BLUR_QUALITY_MEDIUM;
    RSE::DOFBokehShape m_DofBlurBokehShape = RSE::DOF_BOKEH_HEXAGON;
    bool m_DofBlurUseJitter = false;
    // Godot's static auto_exposure_counter, which starts at 2.
    std::uint64_t m_AutoExposureCounter = 2;

    mutable Core::RidOwner<CameraAttributes, true> m_CameraAttributesOwner;

    // Godot's OS::get_current_rendering_method, which its debug builds read for the warnings below.
    std::string m_RenderingMethod;
    // Godot's WARN_PRINT_ONCE_ED statics, one per warning.
    bool m_DofBlurWarningShown = false;
    bool m_AutoExposureWarningShown = false;

  public:
    explicit RendererCameraAttributes(std::string renderingMethod);
    ~RendererCameraAttributes();

    CameraAttributes *GetCameraAttributes(Core::Rid rid) { return m_CameraAttributesOwner.GetOrNull(rid); }
    bool OwnsCameraAttributes(Core::Rid rid) { return m_CameraAttributesOwner.Owns(rid); }

    Core::Rid CameraAttributesAllocate();
    void CameraAttributesInitialize(Core::Rid rid);
    void CameraAttributesFree(Core::Rid rid);

    void CameraAttributesSetDofBlurQuality(RSE::DOFBlurQuality quality, bool useJitter);
    void CameraAttributesSetDofBlurBokehShape(RSE::DOFBokehShape shape);

    void CameraAttributesSetDofBlur(Core::Rid cameraAttributes, bool farEnable, float farDistance, float farTransition,
                                    bool nearEnable, float nearDistance, float nearTransition, float amount);
    bool CameraAttributesGetDofFarEnabled(Core::Rid cameraAttributes);
    float CameraAttributesGetDofFarDistance(Core::Rid cameraAttributes);
    float CameraAttributesGetDofFarTransition(Core::Rid cameraAttributes);
    bool CameraAttributesGetDofNearEnabled(Core::Rid cameraAttributes);
    float CameraAttributesGetDofNearDistance(Core::Rid cameraAttributes);
    float CameraAttributesGetDofNearTransition(Core::Rid cameraAttributes);
    float CameraAttributesGetDofBlurAmount(Core::Rid cameraAttributes);

    bool CameraAttributesUsesDof(Core::Rid cameraAttributes) {
        CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);

        return camAttributes && (camAttributes->dofBlurNearEnabled || camAttributes->dofBlurFarEnabled) &&
               camAttributes->dofBlurAmount > 0.0f;
    }

    void CameraAttributesSetExposure(Core::Rid cameraAttributes, float multiplier, float exposureNormalization);
    float CameraAttributesGetExposureNormalizationFactor(Core::Rid cameraAttributes);

    void CameraAttributesSetAutoExposure(Core::Rid cameraAttributes, bool enable, float minSensitivity,
                                         float maxSensitivity, float speed, float scale);
    float CameraAttributesGetAutoExposureMinSensitivity(Core::Rid cameraAttributes);
    float CameraAttributesGetAutoExposureMaxSensitivity(Core::Rid cameraAttributes);
    float CameraAttributesGetAutoExposureAdjustSpeed(Core::Rid cameraAttributes);
    float CameraAttributesGetAutoExposureScale(Core::Rid cameraAttributes);
    std::uint64_t CameraAttributesGetAutoExposureVersion(Core::Rid cameraAttributes);

    bool CameraAttributesUsesAutoExposure(Core::Rid cameraAttributes) {
        CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);

        return camAttributes && camAttributes->useAutoExposure;
    }

    RSE::DOFBlurQuality CameraAttributesGetDofBlurQuality() { return m_DofBlurQuality; }

    RSE::DOFBokehShape CameraAttributesGetDofBlurBokehShape() { return m_DofBlurBokehShape; }

    bool CameraAttributesGetDofBlurUseJitter() { return m_DofBlurUseJitter; }
};

} // namespace Runic::Renderer::Detail

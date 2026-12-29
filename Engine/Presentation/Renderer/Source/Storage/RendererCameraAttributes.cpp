/**************************************************************************/
/*  camera_attributes_storage.cpp                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/camera_attributes_storage.cpp; rewritten in Runic types.

// Godot's RendererCameraAttributes: the exposure, auto exposure and depth of field blur of each camera attributes, and
// the auto exposure version a camera gets when its auto exposure is turned on. Contract: RendererCameraAttributes.hpp.

#include "Storage/RendererCameraAttributes.hpp"

#include "Device/ErrorChecks.hpp"
#include "RenderDevice.hpp"

#include <string_view>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "camera attributes";

// Godot's third rendering method, which its warnings name.
constexpr std::string_view kRenderingMethodCompatibility = "gl_compatibility";

// What a getter returns for camera attributes that do not exist.
constexpr float kMissingDofValue = 0.0f;
constexpr float kMissingExposureNormalization = 1.0f;
constexpr float kMissingAutoExposureValue = 0.0f;
constexpr std::uint64_t kMissingAutoExposureVersion = 0;

} // namespace

RendererCameraAttributes::RendererCameraAttributes(std::string renderingMethod)
    : m_RenderingMethod(std::move(renderingMethod)) {}

RendererCameraAttributes::~RendererCameraAttributes() = default;

Core::Rid RendererCameraAttributes::CameraAttributesAllocate() { return m_CameraAttributesOwner.AllocateRid(); }

void RendererCameraAttributes::CameraAttributesInitialize(Core::Rid rid) {
    m_CameraAttributesOwner.InitializeRid(rid, CameraAttributes());
}

void RendererCameraAttributes::CameraAttributesFree(Core::Rid rid) { m_CameraAttributesOwner.Free(rid); }

void RendererCameraAttributes::CameraAttributesSetDofBlurQuality(RSE::DOFBlurQuality quality, bool useJitter) {
    m_DofBlurQuality = quality;
    m_DofBlurUseJitter = useJitter;
}

void RendererCameraAttributes::CameraAttributesSetDofBlurBokehShape(RSE::DOFBokehShape shape) {
    m_DofBlurBokehShape = shape;
}

void RendererCameraAttributes::CameraAttributesSetDofBlur(Core::Rid cameraAttributes, bool farEnable, float farDistance,
                                                          float farTransition, bool nearEnable, float nearDistance,
                                                          float nearTransition, float amount) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL(camAttributes);
    if (m_RenderingMethod == kRenderingMethodCompatibility && (farEnable || nearEnable) && !m_DofBlurWarningShown) {
        m_DofBlurWarningShown = true;
        RUNIC_WARN_PRINT("Depth of field blur is only available when using the Forward+ or Mobile renderer.");
    }
    camAttributes->dofBlurFarEnabled = farEnable;
    camAttributes->dofBlurFarDistance = farDistance;
    camAttributes->dofBlurFarTransition = farTransition;

    camAttributes->dofBlurNearEnabled = nearEnable;
    camAttributes->dofBlurNearDistance = nearDistance;
    camAttributes->dofBlurNearTransition = nearTransition;

    camAttributes->dofBlurAmount = amount;
}

bool RendererCameraAttributes::CameraAttributesGetDofFarEnabled(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, false);
    return camAttributes->dofBlurFarEnabled;
}

float RendererCameraAttributes::CameraAttributesGetDofFarDistance(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingDofValue);
    return camAttributes->dofBlurFarDistance;
}

float RendererCameraAttributes::CameraAttributesGetDofFarTransition(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingDofValue);
    return camAttributes->dofBlurFarTransition;
}

bool RendererCameraAttributes::CameraAttributesGetDofNearEnabled(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, false);
    return camAttributes->dofBlurNearEnabled;
}

float RendererCameraAttributes::CameraAttributesGetDofNearDistance(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingDofValue);
    return camAttributes->dofBlurNearDistance;
}

float RendererCameraAttributes::CameraAttributesGetDofNearTransition(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingDofValue);
    return camAttributes->dofBlurNearTransition;
}

float RendererCameraAttributes::CameraAttributesGetDofBlurAmount(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingDofValue);
    return camAttributes->dofBlurAmount;
}

void RendererCameraAttributes::CameraAttributesSetExposure(Core::Rid cameraAttributes, float multiplier,
                                                           float exposureNormalization) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL(camAttributes);
    camAttributes->exposureMultiplier = multiplier;
    camAttributes->exposureNormalization = exposureNormalization;
}

float RendererCameraAttributes::CameraAttributesGetExposureNormalizationFactor(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingExposureNormalization);

    return camAttributes->exposureMultiplier * camAttributes->exposureNormalization;
}

void RendererCameraAttributes::CameraAttributesSetAutoExposure(Core::Rid cameraAttributes, bool enable,
                                                               float minSensitivity, float maxSensitivity, float speed,
                                                               float scale) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL(camAttributes);
    if (!camAttributes->useAutoExposure && enable) {
        camAttributes->autoExposureVersion = ++m_AutoExposureCounter;
    }
    if ((m_RenderingMethod == kRenderingMethodCompatibility || m_RenderingMethod == kRenderingMethodMobile) && enable &&
        !m_AutoExposureWarningShown) {
        m_AutoExposureWarningShown = true;
        RUNIC_WARN_PRINT("Auto-exposure is only available when using the Forward+ renderer.");
    }
    camAttributes->useAutoExposure = enable;
    camAttributes->autoExposureMinSensitivity = minSensitivity;
    camAttributes->autoExposureMaxSensitivity = maxSensitivity;
    camAttributes->autoExposureAdjustSpeed = speed;
    camAttributes->autoExposureScale = scale;
}

float RendererCameraAttributes::CameraAttributesGetAutoExposureMinSensitivity(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingAutoExposureValue);
    return camAttributes->autoExposureMinSensitivity;
}

float RendererCameraAttributes::CameraAttributesGetAutoExposureMaxSensitivity(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingAutoExposureValue);
    return camAttributes->autoExposureMaxSensitivity;
}

float RendererCameraAttributes::CameraAttributesGetAutoExposureAdjustSpeed(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingAutoExposureValue);
    return camAttributes->autoExposureAdjustSpeed;
}

float RendererCameraAttributes::CameraAttributesGetAutoExposureScale(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingAutoExposureValue);
    return camAttributes->autoExposureScale;
}

std::uint64_t RendererCameraAttributes::CameraAttributesGetAutoExposureVersion(Core::Rid cameraAttributes) {
    CameraAttributes *camAttributes = m_CameraAttributesOwner.GetOrNull(cameraAttributes);
    RUNIC_ERR_FAIL_NULL_V(camAttributes, kMissingAutoExposureVersion);
    return camAttributes->autoExposureVersion;
}

} // namespace Runic::Renderer::Detail

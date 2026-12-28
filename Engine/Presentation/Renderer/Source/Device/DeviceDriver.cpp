/**************************************************************************/
/*  rendering_context_driver.cpp                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_driver.cpp; rewritten in Runic types.

#include "Device/DeviceDriver.hpp"

#include "Log.hpp"

namespace Runic::Renderer::Detail {

namespace {
// Godot's answers for traits a driver leaves alone ("Sensible canonical defaults").
constexpr std::uint64_t kHonorsPipelineBarriers = 1;
constexpr std::uint64_t kTextureTransferAlignment = 1;
constexpr std::uint64_t kTextureDataRowPitchStep = 1;
constexpr std::uint64_t kSecondaryViewportScissor = 1;
constexpr std::uint64_t kBufferClearsWithCopyEngine = true;
constexpr std::uint64_t kTextureClearsWithCopyEngine = true;
constexpr std::uint64_t kUseGeneralInCopyQueues = false;
constexpr std::uint64_t kBuffersRequireTransitions = false;
constexpr std::uint64_t kTexturesRequireLayoutTransitions = true;
constexpr std::uint64_t kTextureOutputsRequireClears = false;
constexpr std::uint64_t kUnknownTrait = 0;
} // namespace

/**************/
/**** MISC ****/
/**************/

std::uint64_t DeviceDriver::ApiTraitGet(ApiTrait trait) {
    // Sensible canonical defaults.
    switch (trait) {
    case ApiTrait::HonorsPipelineBarriers:
        return kHonorsPipelineBarriers;
    case ApiTrait::ShaderChangeInvalidation:
        return static_cast<std::uint64_t>(ShaderChangeInvalidation::AllBoundUniformSets);
    case ApiTrait::TextureTransferAlignment:
        return kTextureTransferAlignment;
    case ApiTrait::TextureDataRowPitchStep:
        return kTextureDataRowPitchStep;
    case ApiTrait::SecondaryViewportScissor:
        return kSecondaryViewportScissor;
    case ApiTrait::BufferClearsWithCopyEngine:
        return kBufferClearsWithCopyEngine;
    case ApiTrait::TextureClearsWithCopyEngine:
        return kTextureClearsWithCopyEngine;
    case ApiTrait::UseGeneralInCopyQueues:
        return kUseGeneralInCopyQueues;
    case ApiTrait::BuffersRequireTransitions:
        return kBuffersRequireTransitions;
    case ApiTrait::TexturesRequireLayoutTransitions:
        return kTexturesRequireLayoutTransitions;
    case ApiTrait::TextureOutputsRequireClears:
        return kTextureOutputsRequireClears;
    default:
        RUNIC_LOG_ERROR("RUNIC: device driver: unknown API trait {}.", static_cast<int>(trait));
        return kUnknownTrait;
    }
}

/******************/

void DeviceDriver::CommandBeginComputePass(DriverCommandBufferId /*commandBuffer*/) {}

void DeviceDriver::CommandEndComputePass(DriverCommandBufferId /*commandBuffer*/) {}

DeviceDriver::~DeviceDriver() {}

} // namespace Runic::Renderer::Detail

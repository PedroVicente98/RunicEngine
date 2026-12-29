/**************************************************************************/
/*  compositor_storage.cpp                                                */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/compositor_storage.cpp; rewritten in Runic types.

// Godot's RendererCompositorStorage: the effects and the compositors, and the count of enabled effects that need
// motion vectors, kept as an effect is enabled, flagged or freed. Contract: RendererCompositorStorage.hpp.

#include "Storage/RendererCompositorStorage.hpp"

#include "Device/ErrorChecks.hpp"

#include <algorithm>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "compositor storage";

bool HasFlag(std::uint32_t flags, RSE::CompositorEffectFlags flag) { return (flags & std::uint32_t(flag)) != 0; }

} // namespace

// Storage

RendererCompositorStorage::RendererCompositorStorage() = default;

RendererCompositorStorage::~RendererCompositorStorage() = default;

// Compositor effect

Core::Rid RendererCompositorStorage::CompositorEffectAllocate() { return m_CompositorEffectsOwner.AllocateRid(); }

void RendererCompositorStorage::CompositorEffectInitialize(Core::Rid rid) {
    m_CompositorEffectsOwner.InitializeRid(rid, CompositorEffect());
}

void RendererCompositorStorage::CompositorEffectFree(Core::Rid rid) {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(rid);
    RUNIC_ERR_FAIL_NULL(effect);

    // Remove this RID from any compositor that uses it.
    for (const Core::Rid &compositorRid : m_CompositorOwner.GetOwnedList()) {
        Compositor *compositor = m_CompositorOwner.GetOrNull(compositorRid);
        if (compositor) {
            // Godot's Vector::erase removes the first one.
            auto it = std::find(compositor->compositorEffects.begin(), compositor->compositorEffects.end(), rid);
            if (it != compositor->compositorEffects.end()) {
                compositor->compositorEffects.erase(it);
            }
        }
    }

    // Update motion vector count if needed.
    if (effect->isEnabled && HasFlag(effect->flags, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS)) {
        m_NumCompositorEffectsWithMotionVectors--;
    }

    m_CompositorEffectsOwner.Free(rid);
}

void RendererCompositorStorage::CompositorEffectSetCallback(Core::Rid effectRid,
                                                            RSE::CompositorEffectCallbackType callbackType,
                                                            const CompositorEffectCallback &callback) {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL(effect);

    effect->callbackType = callbackType;
    effect->callback = callback;
}

void RendererCompositorStorage::CompositorEffectSetEnabled(Core::Rid effectRid, bool enabled) {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL(effect);

    if (effect->isEnabled != enabled && HasFlag(effect->flags, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS)) {
        if (enabled) {
            m_NumCompositorEffectsWithMotionVectors++;
        } else {
            m_NumCompositorEffectsWithMotionVectors--;
        }
    }

    effect->isEnabled = enabled;
}

bool RendererCompositorStorage::CompositorEffectGetEnabled(Core::Rid effectRid) const {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL_V(effect, false);

    return effect->isEnabled;
}

RSE::CompositorEffectCallbackType
RendererCompositorStorage::CompositorEffectGetCallbackType(Core::Rid effectRid) const {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL_V(effect, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_MAX);

    return effect->callbackType;
}

CompositorEffectCallback RendererCompositorStorage::CompositorEffectGetCallback(Core::Rid effectRid) const {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL_V(effect, CompositorEffectCallback());

    return effect->callback;
}

void RendererCompositorStorage::CompositorEffectSetFlag(Core::Rid effectRid, RSE::CompositorEffectFlags flag,
                                                        bool set) {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL(effect);

    if (effect->isEnabled && flag == RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS) {
        bool wasSet = HasFlag(effect->flags, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS);

        if (wasSet != set) {
            if (set) {
                m_NumCompositorEffectsWithMotionVectors++;
            } else {
                m_NumCompositorEffectsWithMotionVectors--;
            }
        }
    }

    if (set) {
        effect->flags |= std::uint32_t(flag);
    } else {
        effect->flags &= ~std::uint32_t(flag);
    }
}

bool RendererCompositorStorage::CompositorEffectGetFlag(Core::Rid effectRid, RSE::CompositorEffectFlags flag) const {
    CompositorEffect *effect = m_CompositorEffectsOwner.GetOrNull(effectRid);
    RUNIC_ERR_FAIL_NULL_V(effect, false);

    return HasFlag(effect->flags, flag);
}

// Compositor

Core::Rid RendererCompositorStorage::CompositorAllocate() { return m_CompositorOwner.AllocateRid(); }

void RendererCompositorStorage::CompositorInitialize(Core::Rid rid) {
    m_CompositorOwner.InitializeRid(rid, Compositor());
}

void RendererCompositorStorage::CompositorFree(Core::Rid rid) { m_CompositorOwner.Free(rid); }

// compositor effects

void RendererCompositorStorage::CompositorSetCompositorEffects(Core::Rid compositorRid,
                                                               const std::vector<Core::Rid> &effects) {
    Compositor *compositor = m_CompositorOwner.GetOrNull(compositorRid);
    RUNIC_ERR_FAIL_NULL(compositor);

    compositor->compositorEffects.clear();
    for (const Core::Rid &effect : effects) {
        if (IsCompositorEffect(effect)) {
            compositor->compositorEffects.push_back(effect);
        }
    }
}

std::vector<Core::Rid> RendererCompositorStorage::CompositorGetCompositorEffects(
    Core::Rid compositorRid, RSE::CompositorEffectCallbackType callbackType, bool enabledOnly) const {
    Compositor *compositor = m_CompositorOwner.GetOrNull(compositorRid);
    RUNIC_ERR_FAIL_NULL_V(compositor, std::vector<Core::Rid>());

    if (enabledOnly || callbackType != RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_ANY) {
        std::vector<Core::Rid> effects;

        for (Core::Rid rid : compositor->compositorEffects) {
            if ((!enabledOnly || CompositorEffectGetEnabled(rid)) &&
                (callbackType == RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_ANY ||
                 CompositorEffectGetCallbackType(rid) == callbackType)) {
                effects.push_back(rid);
            }
        }

        return effects;
    } else {
        return compositor->compositorEffects;
    }
}

} // namespace Runic::Renderer::Detail

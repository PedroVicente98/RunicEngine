#pragma once
/**************************************************************************/
/*  compositor_storage.h                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/compositor_storage.h; rewritten in Runic types.

// Godot's RendererCompositorStorage: the compositor effects (whether each is enabled, when in the frame its callback
// runs, its flags) and the compositors (the effects each runs), with the count of enabled effects that need motion
// vectors, which the mesh storage reads. The scene renderer holds it (RendererSceneRender's compositor_storage) and
// forwards its calls; it comes with step 6, part 2, ahead of checkpoint 5 (D126). Godot's singleton is not ported
// (D58). Godot's Callable is a function called with the callback type and the frame's render data, as Godot calls it;
// its BitField of flags an integer; its Vector a std::vector. Contract: ARCHITECTURE.md.

#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace Runic::Renderer::Detail {

class RenderData;

// What a compositor effect's callback is called with (Godot's Callable, called with an Array of the two).
using CompositorEffectCallback = std::function<void(RSE::CompositorEffectCallbackType, const RenderData *)>;

class RendererCompositorStorage {
  private:
    int m_NumCompositorEffectsWithMotionVectors = 0;

    // Compositor effect
    struct CompositorEffect {
        bool isEnabled = true;
        // Godot declares it without a value; CompositorEffect() value-initializes it to zero, PRE_OPAQUE.
        RSE::CompositorEffectCallbackType callbackType = RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE;
        CompositorEffectCallback callback;

        std::uint32_t flags = 0; // RSE::CompositorEffectFlags
    };

    mutable Core::RidOwner<CompositorEffect, true> m_CompositorEffectsOwner;

    // Compositor
    struct Compositor {
        // Compositor effects
        std::vector<Core::Rid> compositorEffects;
    };

    mutable Core::RidOwner<Compositor, true> m_CompositorOwner;

  public:
    int GetNumCompositorEffectsWithMotionVectors() const { return m_NumCompositorEffectsWithMotionVectors; }

    RendererCompositorStorage();
    virtual ~RendererCompositorStorage();

    // Compositor effect
    Core::Rid CompositorEffectAllocate();
    void CompositorEffectInitialize(Core::Rid rid);
    void CompositorEffectFree(Core::Rid rid);

    bool IsCompositorEffect(Core::Rid effect) const { return m_CompositorEffectsOwner.Owns(effect); }

    void CompositorEffectSetEnabled(Core::Rid effectRid, bool enabled);
    bool CompositorEffectGetEnabled(Core::Rid effectRid) const;

    void CompositorEffectSetCallback(Core::Rid effectRid, RSE::CompositorEffectCallbackType callbackType,
                                     const CompositorEffectCallback &callback);
    RSE::CompositorEffectCallbackType CompositorEffectGetCallbackType(Core::Rid effectRid) const;
    CompositorEffectCallback CompositorEffectGetCallback(Core::Rid effectRid) const;

    void CompositorEffectSetFlag(Core::Rid effectRid, RSE::CompositorEffectFlags flag, bool set);
    bool CompositorEffectGetFlag(Core::Rid effectRid, RSE::CompositorEffectFlags flag) const;

    // Compositor
    Core::Rid CompositorAllocate();
    void CompositorInitialize(Core::Rid rid);
    void CompositorFree(Core::Rid rid);

    bool IsCompositor(Core::Rid compositor) const { return m_CompositorOwner.Owns(compositor); }

    void CompositorSetCompositorEffects(Core::Rid compositorRid, const std::vector<Core::Rid> &effects);
    std::vector<Core::Rid> CompositorGetCompositorEffects(
        Core::Rid compositorRid,
        RSE::CompositorEffectCallbackType callbackType = RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_ANY,
        bool enabledOnly = true) const;
};

} // namespace Runic::Renderer::Detail

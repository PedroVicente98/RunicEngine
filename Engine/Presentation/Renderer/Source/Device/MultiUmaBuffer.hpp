#pragma once
/**************************************************************************/
/*  multi_uma_buffer.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/multi_uma_buffer.h; rewritten in Runic types.

// Godot's MultiUmaBuffer: buffers written from the CPU every frame, one new buffer per upload within a frame and the
// same ones again the next frame. Godot reaches the device through its singleton; here the device is given at
// construction (no singletons, D58). Godot's DEBUG_ENABLED name and DEV_ENABLED checks are in every build (D27).

#include "Assert.hpp"
#include "Device/RenderingDevice.hpp"
#include "Log.hpp"

#include <cstdint>
#include <limits>
#include <vector>

namespace Runic::Renderer::Detail {

// Godot's UINT32_MAX in a MultiUmaBuffer: no buffer index yet, and no limit on the extra buffers.
inline constexpr std::uint32_t kMultiUmaNoIndex = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::uint32_t kMultiUmaUnlimitedExtraBuffers = std::numeric_limits<std::uint32_t>::max();
// Godot's UINT64_MAX: no frame mapped yet.
inline constexpr std::uint64_t kMultiUmaNoFrame = std::numeric_limits<std::uint64_t>::max();

class MultiUmaBufferBase {
  protected:
    RenderingDevice &m_Device;
    std::vector<Core::Rid> m_Buffers;
    std::uint32_t m_CurrIdx = kMultiUmaNoIndex;
    std::uint64_t m_LastFrameMapped = kMultiUmaNoFrame;
    const std::uint32_t m_MaxExtraBuffers;
    const char *m_DebugName;

    MultiUmaBufferBase(RenderingDevice &device, std::uint32_t maxExtraBuffers, const char *debugName)
        : m_Device(device), m_MaxExtraBuffers(maxExtraBuffers), m_DebugName(debugName) {}

    ~MultiUmaBufferBase() { RUNIC_ASSERT_MSG(m_Buffers.empty(), "Forgot to call Uninit()!"); }

  public:
    void Uninit() {
        RUNIC_LOG_DEBUG("RUNIC: render device: MultiUmaBuffer '{}' used a total of {} buffers. A large number may "
                        "indicate a waste of VRAM and can be brought down by tweaking MAX_EXTRA_BUFFERS for this "
                        "buffer.",
                        m_DebugName, m_Buffers.size());

        for (const Core::Rid buffer : m_Buffers) {
            if (buffer.IsValid()) {
                m_Device.FreeRid(buffer);
            }
        }

        m_Buffers.clear();
    }

    void ShrinkToMaxExtraBuffers() {
        RUNIC_ASSERT_MSG(m_CurrIdx == 0u,
                         "This function can only be called after reset and before being upload_and_advance again!");

        std::uint32_t elemCount = static_cast<std::uint32_t>(m_Buffers.size());

        if (elemCount > m_MaxExtraBuffers) {
            RUNIC_LOG_DEBUG("RUNIC: render device: MultiUmaBuffer '{}' peaked to {} elements and shrinking it to {}. "
                            "If you see this message often, then something is wrong with rendering or "
                            "MAX_EXTRA_BUFFERS needs to be increased.",
                            m_DebugName, elemCount, m_MaxExtraBuffers);
        }

        while (elemCount > m_MaxExtraBuffers) {
            --elemCount;
            if (m_Buffers[elemCount].IsValid()) {
                m_Device.FreeRid(m_Buffers[elemCount]);
            }
            m_Buffers.erase(m_Buffers.begin() + elemCount);
        }
    }
};

enum class MultiUmaBufferType : std::uint8_t {
    Uniform,
    Storage,
    Vertex,
};

/// Interface for making it easier to work with UMA.
///
/// # What is UMA?
///
/// It stands for Unified Memory Architecture. There are two kinds of UMA:
///	 1. HW UMA. This is the case of iGPUs (specially Android, iOS, Apple ARM-based macOS, PS4 & PS5)
///		The CPU and GPU share the same die and same memory. So regular RAM and VRAM are internally the
///		same thing. There may be some differences between them in practice due to cache synchronization
///		behaviors or the regular BW RAM may be purposely throttled (as is the case of PS4 & PS5).
///  2. "Pretended UMA". On PC Desktop GPUs with ReBAR enabled can pretend VRAM behaves like normal
///		RAM, while internally the data is moved across the PCIe Bus. This can cause differences
///		in execution time of the routines that write to GPU buffers as the region is often uncached
///		(i.e. write-combined) and PCIe latency and BW is vastly different from regular RAM.
///		Without ReBAR, the amount of UMA memory is limited to 256MB (shared by the entire system).
///
/// Since often this type of memory is uncached, it is not well-suited for downloading GPU -> CPU,
/// but rather for uploading CPU -> GPU.
///
/// # When to use UMA buffers?
///
/// UMA buffers have various caveats and improper usage might lead to visual glitches. Therefore they
/// should be used sparingly, where it makes a difference. Does all of the following check?:
///	  1. Data is uploaded from CPU to GPU every (or almost every) frame.
///   2. Data is always uploaded from scratch. Partial uploads are unsupported.
///	  3. If uploading multiple times per frame (e.g. for multiple passes). The amount of times
///      per frame is relatively stable (occasional spikes are fine if using MAX_EXTRA_BUFFERS).
///
/// # Why the caveats?
///
///	This is due to our inability to detect race conditions. If you write to an UMA buffer, submit
///	GPU commands and then write more data to it, we can't guarantee that you won't be writing to a
/// region the GPU is currently reading from. Tools like the validation layers cannot detect this
/// race condition at all, making it very hard to troubleshoot.
///
/// Therefore the safest approach is to use an interface that forces users to upload everything at once.
/// There is one exception for performance: map_raw_for_upload() will return a pointer, and it is your
/// responsibility to make sure you don't use that pointer again after submitting.
/// USE THIS API CALL SPARINGLY AND WITH CARE.
///
/// Since we forbid uploading more data after we've uploaded to it, this Interface will create
/// more buffers. This means users will need more UniformSets (i.e. uniform_set_create).
///
/// # How to use
///
/// Example code 01:
///		MultiUmaBuffer<1> uma_buffer = MultiUmaBuffer<1>("Debug name displayed if run with --verbose");
///		uma_buffer.set_uniform_size(0, max_size_bytes);
///
///		for(uint32_t i = 0u; i < num_passes; ++i) {
///			uma_buffer.prepare_for_upload(); // Creates a new buffer (if none exists already)
///											 // of max_size_bytes. Must be
///called. 			uma_buffer.upload(0, src_data, size_bytes);
///
///			if(!uniform_set[i]) {
///				RD::Uniform u;
///				u.binding = 1;
///				u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC;
///				u.append_id(uma_buffer._get(0u));
///				uniform_set[i] = rd->uniform_set_create( ... );
///			}
///		}
///
///	  // On shutdown (or if you need to call set_size again).
///	  uma_buffer.uninit();
///
/// Example code 02:
///
///		uma_buffer.prepare_for_upload();
///		RID rid = uma_buffer.get_for_upload(0u);
///		rd->buffer_update(rid, 0, sizeof(BakeParameters), &bake_parameters);
///		RD::Uniform u; // Skipping full initialization of u. See Example 01.
///		u.append_id(rid);
///
/// Example code 03:
///
///		void *dst_data = uma_buffer.map_raw_for_upload(0u);
///		memcpy(dst_data, src_data, size_bytes);
///		rd->buffer_flush(uma_buffer._get(0u));
///		RD::Uniform u; // Skipping full initialization of u. See Example 01.
///		u.append_id(rid);
///
/// # Tricks
///
///	Godot's shadow mapping code calls uma_buffer.uniform_buffers._get(-p_pass_offset) (i.e. a negative value)
/// because for various reasons its shadow mapping code was written like this:
///
///		for( uint32_t i = 0u; i < num_passes; ++i ) {
///			uma_buffer.prepare_for_upload();
///			uma_buffer.upload(0, src_data, size_bytes);
///		}
///		for( uint32_t i = 0u; i < num_passes; ++i ) {
///			RD::Uniform u;
///			u.binding = 1;
///			u.uniform_type = RD::UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC;
///			u.append_id(uma_buffer._get(-(num_passes - 1u - i)));
///			uniform_set[i] = rd->uniform_set_create( ... );
///		}
///
/// Every time prepare_for_upload() is called, uma_buffer._get(-idx) will return a different RID(*).
/// Thus with a negative value we can address previous ones. This is fine as long as the value idx
/// doesn't exceed the number of times the user called prepare_for_upload() for this frame.
///
/// (*)This RID will be returned again on the next frame after the same amount of prepare_for_upload()
/// calls; unless the number of times it was called exceeded MAX_EXTRA_BUFFERS.
///
/// # Template parameters
///
///	## NUM_BUFFERS
///
/// How many buffers we should track. e.g. instead of doing this:
///		MultiUmaBuffer<1> omni_lights = /*...*/;
///		MultiUmaBuffer<1> spot_lights = /*...*/;
///		MultiUmaBuffer<1> directional_lights = /*...*/;
///
///		omni_lights.set_uniform_size(0u, omni_size);
///		spot_lights.set_uniform_size(0u, spot_size);
///		directional_lights.set_uniform_size(0u, dir_size);
///
///		omni_lights.prepare_for_upload();
///		spot_lights.prepare_for_upload();
///		directional_lights.prepare_for_upload();
///
/// You can do this:
///
///		MultiUmaBuffer<3> lights = /*...*/;
///
///		lights.set_uniform_size(0u, omni_size);
///		lights.set_uniform_size(1u, spot_size);
///		lights.set_uniform_size(2u, dir_size);
///
///		lights.prepare_for_upload();
///
/// This approach works as long as all buffers would call prepare_for_upload() at the same time.
/// It saves some overhead.
///
/// ## MAX_EXTRA_BUFFERS
///
/// Upper limit on the number of buffers per frame.
///
/// There are times where rendering might spike for exceptional reasons, calling prepare_for_upload()
/// too many times, never to do that again. This will cause an increase in memory usage that will
/// never be reclaimed until shutdown.
///
/// MAX_EXTRA_BUFFERS can be used to handle such spikes, by deallocating the extra buffers.
/// Example:
///		MultiUmaBuffer<1, 6> buffer;
///
///		// Normal frame (assuming up to 6 passes is considered normal):
///		for(uint32_t i = 0u; i < 6u; ++i) {
///			buffer.prepare_for_upload();
///			...
///			buffer.upload(...);
///		}
///
///		// Exceptional frame:
///		for(uint32_t i = 0u; i < 24u; ++i) {
///			buffer.prepare_for_upload();
///			...
///			buffer.upload(...);
///		}
///
///	After the frame is done, those extra 18 buffers will be deleted.
/// Launching godot with --verbose will print diagnostic information.
template <std::uint32_t kNumBuffers, std::uint32_t kMaxExtraBuffers = kMultiUmaUnlimitedExtraBuffers>
class MultiUmaBuffer : public MultiUmaBufferBase {
    struct BufferInfo {
        std::uint32_t sizeBytes = 0;
        MultiUmaBufferType type = MultiUmaBufferType::Uniform;
    };
    BufferInfo m_BufferInfo[kNumBuffers];
    bool m_CanUpload[kNumBuffers] = {};

    void Push() {
        for (std::uint32_t i = 0u; i < kNumBuffers; ++i) {
            const BufferInfo &info = m_BufferInfo[i];
            Core::Rid buffer;
            switch (info.type) {
            case MultiUmaBufferType::Storage:
                buffer = m_Device.StorageBufferCreate(info.sizeBytes, {}, StorageBufferUsage::None,
                                                      BufferCreationBits::DynamicPersistent);
                break;
            case MultiUmaBufferType::Vertex:
                buffer = m_Device.VertexBufferCreate(info.sizeBytes, {}, BufferCreationBits::DynamicPersistent);
                break;
            case MultiUmaBufferType::Uniform:
            default:
                buffer = m_Device.UniformBufferCreate(info.sizeBytes, {}, BufferCreationBits::DynamicPersistent);
                break;
            }
            m_Buffers.push_back(buffer);
        }
    }

  public:
    MultiUmaBuffer(RenderingDevice &device, const char *debugName)
        : MultiUmaBufferBase(device, kMaxExtraBuffers, debugName) {}

    std::uint32_t GetCurrIdx() const { return m_CurrIdx; }

    void SetSize(std::uint32_t idx, std::uint32_t sizeBytes, MultiUmaBufferType type) {
        RUNIC_ASSERT(m_Buffers.empty());
        m_BufferInfo[idx].sizeBytes = sizeBytes;
        m_BufferInfo[idx].type = type;
        m_CurrIdx = kMultiUmaNoIndex;
        m_LastFrameMapped = kMultiUmaNoFrame;
    }

    void SetSize(std::uint32_t idx, std::uint32_t sizeBytes, bool isStorage) {
        SetSize(idx, sizeBytes, isStorage ? MultiUmaBufferType::Storage : MultiUmaBufferType::Uniform);
    }

    void SetUniformSize(std::uint32_t idx, std::uint32_t sizeBytes) {
        SetSize(idx, sizeBytes, MultiUmaBufferType::Uniform);
    }

    void SetStorageSize(std::uint32_t idx, std::uint32_t sizeBytes) {
        SetSize(idx, sizeBytes, MultiUmaBufferType::Storage);
    }

    void SetVertexSize(std::uint32_t idx, std::uint32_t sizeBytes) {
        SetSize(idx, sizeBytes, MultiUmaBufferType::Vertex);
    }

    std::uint32_t GetSize(std::uint32_t idx) const { return m_BufferInfo[idx].sizeBytes; }

    // Gets the raw buffer. Use with care.
    // If you call this function, make sure to have called PrepareForUpload() first.
    // Do not call Get() then PrepareForUpload().
    Core::Rid Get(std::uint32_t idx) { return m_Buffers[m_CurrIdx * kNumBuffers + idx]; }

    /**
     * @param append	True if you wish to append more data to existing buffer.
     * @return			False if it's possible to append. True if the internal buffer changed.
     */
    bool PrepareForMap(bool append) {
        const std::uint64_t framesDrawn = m_Device.GetFramesDrawn();

        if (m_LastFrameMapped == framesDrawn) {
            if (!append) {
                ++m_CurrIdx;
            }
        } else {
            append = false;
            m_CurrIdx = 0u;
            if (m_MaxExtraBuffers != kMultiUmaUnlimitedExtraBuffers) {
                ShrinkToMaxExtraBuffers();
            }
        }
        m_LastFrameMapped = framesDrawn;
        if (m_CurrIdx * kNumBuffers >= m_Buffers.size()) {
            Push();
        }

        if (!append) {
            for (std::size_t i = 0u; i < kNumBuffers; ++i) {
                m_CanUpload[i] = true;
            }
        }
        return !append;
    }

    void PrepareForUpload() {
        constexpr bool kNewBuffer = false;
        PrepareForMap(kNewBuffer);
    }

    void *MapRawForUpload(std::uint32_t idx) {
        RUNIC_ASSERT_MSG(m_CanUpload[idx],
                         "Forgot to prepare_for_upload first! Or called get_for_upload/upload() twice.");
        m_CanUpload[idx] = false;
        return m_Device.BufferPersistentMapAdvance(m_Buffers[m_CurrIdx * kNumBuffers + idx]);
    }

    Core::Rid GetForUpload(std::uint32_t idx) {
        RUNIC_ASSERT_MSG(m_CanUpload[idx],
                         "Forgot to prepare_for_upload first! Or called get_for_upload/upload() twice.");
        m_CanUpload[idx] = false;
        return m_Buffers[m_CurrIdx * kNumBuffers + idx];
    }

    void Upload(std::uint32_t idx, const void *srcData, std::uint32_t sizeBytes) {
        RUNIC_ASSERT_MSG(m_CanUpload[idx],
                         "Forgot to prepare_for_upload first! Or called get_for_upload/upload() twice.");
        m_CanUpload[idx] = false;
        constexpr std::uint32_t kFromStart = 0;
        constexpr bool kSkipCheck = true;
        static_cast<void>(m_Device.BufferUpdate(m_Buffers[m_CurrIdx * kNumBuffers + idx], kFromStart, sizeBytes,
                                                srcData, kSkipCheck));
    }
};

} // namespace Runic::Renderer::Detail

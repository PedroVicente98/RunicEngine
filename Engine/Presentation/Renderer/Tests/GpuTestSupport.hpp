// The device tests need a Vulkan GPU (a real one, or Mesa's lavapipe on CI). Without one they skip,
// unless RUNIC_TEST_REQUIRE_GPU is set (CI sets it): then a missing device fails. With
// RUNIC_TEST_REQUIRE_VALIDATION set, the validation layer must load (CI installs it); otherwise it
// is used when installed. Every test ends by checking the layer reported nothing.

#pragma once

#include "RenderDevice.hpp"
#include "Window.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Runic::Renderer::Testing {

inline bool EnvironmentFlag(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && std::strcmp(value, "") != 0 && std::strcmp(value, "0") != 0;
}

inline bool GpuRequired() { return EnvironmentFlag("RUNIC_TEST_REQUIRE_GPU"); }

inline RenderDeviceSpec TestDeviceSpec(Window::Window *window = nullptr) {
    RenderDeviceSpec spec;
    spec.applicationName = "engine:test_renderer";
    spec.validation = EnvironmentFlag("RUNIC_TEST_REQUIRE_VALIDATION") ? Validation::Required
                                                                       : Validation::IfAvailable;
    spec.window = window;
    return spec;
}

struct TestDevice {
    std::unique_ptr<RenderDevice> device;
    std::string error;
};

// A window on SDL's offscreen driver, whose Vulkan surface is VK_EXT_headless_surface. A device made for a window is
// Godot's main instance (D64): it presents, keeps the pipeline cache, and may not Submit or Sync.
inline Core::Result<std::unique_ptr<Window::Window>> MakeOffscreenWindow(const char *title, std::uint32_t width,
                                                                         std::uint32_t height) {
    setenv("SDL_VIDEO_DRIVER", "offscreen", 1);
    Window::WindowSpec spec;
    spec.title = title;
    spec.width = width;
    spec.height = height;
    spec.vulkan = true;
    return Window::Window::Create(spec);
}

inline TestDevice MakeTestDevice(Window::Window *window = nullptr) {
    auto created = RenderDevice::Create(TestDeviceSpec(window));
    if (!created) {
        return {nullptr, created.GetError().message};
    }
    return {std::move(created).Value(), {}};
}

// Skips the test (or fails it on CI) when the device could not be created.
#define RUNIC_REQUIRE_TEST_DEVICE(testDevice)                                                      \
    do {                                                                                           \
        if (!(testDevice).device) {                                                                \
            if (::Runic::Renderer::Testing::GpuRequired()) {                                       \
                FAIL() << "no Vulkan device: " << (testDevice).error;                              \
            }                                                                                      \
            GTEST_SKIP() << "no Vulkan device: " << (testDevice).error;                            \
        }                                                                                          \
    } while (false)

inline void ExpectValidationClean(const RenderDevice &device) {
    const ValidationReport report = device.ValidationMessages();
    EXPECT_EQ(report.errors, 0u) << report.firstMessage;
    EXPECT_EQ(report.warnings, 0u) << report.firstMessage;
}

template <class T> std::span<const std::uint8_t> Bytes(const T &value) { return BytesOfValue(value); }

// What Phase A's Flush did on a device without a window: Godot's devices without a main window (its local devices)
// submit their frame and wait for it.
inline void SubmitAndSync(RenderDevice &device) {
    device.Submit();
    device.Sync();
}

// texture_get_data (which flushes and waits for the GPU itself) as bytes.
inline std::vector<std::byte> TextureBytes(RenderDevice &device, TextureId texture, std::uint32_t layer = 0) {
    const std::vector<std::uint8_t> data = device.TextureGetData(texture, layer);
    std::vector<std::byte> bytes(data.size());
    std::memcpy(bytes.data(), data.data(), data.size());
    return bytes;
}

// buffer_get_data (which flushes and waits for the GPU itself) as bytes.
inline std::vector<std::byte> BufferBytes(RenderDevice &device, BufferId buffer, std::uint32_t offset = 0,
                                          std::uint32_t size = 0) {
    const std::vector<std::uint8_t> data = device.BufferGetData(buffer, offset, size);
    std::vector<std::byte> bytes(data.size());
    std::memcpy(bytes.data(), data.data(), data.size());
    return bytes;
}

} // namespace Runic::Renderer::Testing

// The device tests need a Vulkan GPU (a real one, or Mesa's lavapipe on CI). Without one they skip,
// unless RUNIC_TEST_REQUIRE_GPU is set (CI sets it): then a missing device fails. With
// RUNIC_TEST_REQUIRE_VALIDATION set, the validation layer must load (CI installs it); otherwise it
// is used when installed. Every test ends by checking the layer reported nothing.

#pragma once

#include "RenderDevice.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>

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

template <class T> std::span<const std::byte> Bytes(const T &value) {
    return std::as_bytes(std::span<const T>(&value, 1));
}

} // namespace Runic::Renderer::Testing

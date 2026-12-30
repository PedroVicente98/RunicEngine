#pragma once
// The reference scenes' common parts (Tests/References; RunicDocs › Godot-derived code › Godot itself is the
// reference): reading what a scene's render.gd writes, the lines every scene file shares (the environment, the light,
// the camera, a mesh's arrays), and the comparison with Godot's image: 99% of the pixels within 8/255 on every channel
// (the owner's tolerance, 2026-12-11), of the whole image and of each part a scene names.

#include "Color.hpp"
#include "Math.hpp"
#include "SceneTypes.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace Runic::Renderer::Testing {

inline constexpr double kRequiredMatch = 0.99; // the owner's tolerance: 99% of the pixels...
inline constexpr int kChannelTolerance = 8;    // ...within 8/255 on every channel
inline constexpr std::size_t kRgba = 4;
inline constexpr std::size_t kAlpha = 3; // the alpha's byte in an RGBA8 pixel

// A reference scene's folder, Tests/References/<scene>.
inline std::filesystem::path ReferenceDir(const std::string &scene) {
    return std::filesystem::path(RUNIC_RENDERER_TEST_REFERENCES_DIR) / scene;
}

inline std::string ReadText(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

inline std::vector<std::byte> ReadBytes(const std::filesystem::path &path) {
    const std::string text = ReadText(path);
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return bytes;
}

// ---- the scene file: one record per line, a keyword, then named fields ---------------------------------------------

template <class T> T Read(std::istringstream &in) {
    T value{};
    in >> value;
    return value;
}

inline Math::Vec3 ReadVec3(std::istringstream &in) {
    const float x = Read<float>(in), y = Read<float>(in), z = Read<float>(in);
    return {x, y, z};
}

// Godot's Transform3D as render.gd writes it: the basis columns, then the origin.
inline Math::Mat4 ReadTransform(std::istringstream &in) {
    Math::Mat4 m(1.0f);
    for (int column = 0; column < 4; column++) {
        m[column] = Math::Vec4(ReadVec3(in), column == 3 ? 1.0f : 0.0f);
    }
    return m;
}

inline void Expect(std::istringstream &in, const char *word) { EXPECT_EQ(Read<std::string>(in), word); }

// "environment background r g b ambient r g b ambient_energy e tonemap linear exposure e white w", after its keyword.
inline EnvironmentSpec ReadEnvironment(std::istringstream &in) {
    EnvironmentSpec environment;
    Expect(in, "background");
    environment.backgroundColor = ReadVec3(in);
    Expect(in, "ambient");
    environment.ambientColor = ReadVec3(in);
    Expect(in, "ambient_energy");
    environment.ambientEnergy = Read<float>(in);
    Expect(in, "tonemap");
    EXPECT_EQ(Read<std::string>(in), "linear");
    Expect(in, "exposure");
    environment.exposure = Read<float>(in);
    Expect(in, "white");
    environment.white = Read<float>(in);
    return environment;
}

// "light directional color r g b energy e specular s shadow orthogonal max_distance d bias b normal_bias n blur b
// transform ...", after its keyword; the light's transform goes to transform.
inline DirectionalLightSpec ReadDirectionalLight(std::istringstream &in, Math::Mat4 &transform) {
    DirectionalLightSpec light;
    Expect(in, "directional");
    Expect(in, "color");
    light.color = ReadVec3(in);
    Expect(in, "energy");
    light.energy = Read<float>(in);
    Expect(in, "specular");
    light.specular = Read<float>(in);
    Expect(in, "shadow");
    EXPECT_EQ(Read<std::string>(in), "orthogonal");
    light.shadow = true;
    Expect(in, "max_distance");
    light.shadowMaxDistance = Read<float>(in);
    Expect(in, "bias");
    light.shadowBias = Read<float>(in);
    Expect(in, "normal_bias");
    light.shadowNormalBias = Read<float>(in);
    Expect(in, "blur");
    light.shadowBlur = Read<float>(in);
    Expect(in, "transform");
    transform = ReadTransform(in);
    return light;
}

// "camera perspective fov f near n far f transform ...", after its keyword.
inline CameraSpec ReadCamera(std::istringstream &in) {
    CameraSpec camera;
    Expect(in, "perspective");
    Expect(in, "fov");
    camera.fovDegrees = Read<float>(in);
    Expect(in, "near");
    camera.zNear = Read<float>(in);
    Expect(in, "far");
    camera.zFar = Read<float>(in);
    Expect(in, "transform");
    camera.transform = ReadTransform(in);
    return camera;
}

// A mesh's arrays as render.gd writes them from Godot's surface arrays: a line each for the positions, normals,
// tangents, uvs, colors, second uvs and indices, each with its count first (the colors and second uvs when it has
// them).
struct ReferenceMesh {
    std::vector<Math::Vec3> positions, normals;
    std::vector<Math::Vec4> tangents;
    std::vector<Math::Vec2> uvs, uv2s;
    std::vector<Color> colors;
    std::vector<std::uint32_t> indices;

    MeshSurfaceData Surface(MaterialId material) const {
        return MeshSurfaceData{positions, normals, tangents, uvs, indices, material, colors, uv2s};
    }
};

// Reads one of a mesh's array lines into mesh (kind is its keyword); false for a line of another kind.
inline bool ReadMeshArray(const std::string &kind, std::istringstream &in, ReferenceMesh &mesh) {
    if (kind == "positions" || kind == "normals") {
        auto &values = kind == "positions" ? mesh.positions : mesh.normals;
        values.resize(Read<std::size_t>(in));
        for (Math::Vec3 &v : values) {
            v = ReadVec3(in);
        }
    } else if (kind == "tangents") {
        mesh.tangents.resize(Read<std::size_t>(in));
        for (Math::Vec4 &v : mesh.tangents) {
            v = Math::Vec4{ReadVec3(in), Read<float>(in)}; // braces: read in order
        }
    } else if (kind == "uvs" || kind == "uv2s") {
        auto &values = kind == "uvs" ? mesh.uvs : mesh.uv2s;
        values.resize(Read<std::size_t>(in));
        for (Math::Vec2 &v : values) {
            v = {Read<float>(in), Read<float>(in)};
        }
    } else if (kind == "colors") {
        mesh.colors.resize(Read<std::size_t>(in));
        for (Color &c : mesh.colors) {
            c = Color{Read<float>(in), Read<float>(in), Read<float>(in), Read<float>(in)}; // braces: read in order
        }
    } else if (kind == "indices") {
        mesh.indices.resize(Read<std::size_t>(in));
        for (std::uint32_t &i : mesh.indices) {
            i = Read<std::uint32_t>(in);
        }
    } else {
        return false;
    }
    return true;
}

// ---- the comparison with Godot's image -----------------------------------------------------------------------------

// The share of pixels within the tolerance, and the largest difference on any channel.
inline double MatchShare(const std::vector<std::byte> &image, const std::vector<std::byte> &reference,
                         int &largestDifference) {
    std::size_t matching = 0;
    largestDifference = 0;
    const std::size_t pixels = reference.size() / kRgba;
    for (std::size_t p = 0; p < pixels; p++) {
        int difference = 0;
        for (std::size_t c = 0; c < kRgba; c++) {
            difference = std::max(difference, std::abs(std::to_integer<int>(image[p * kRgba + c]) -
                                                       std::to_integer<int>(reference[p * kRgba + c])));
        }
        largestDifference = std::max(largestDifference, difference);
        matching += difference <= kChannelTolerance ? 1 : 0;
    }
    return static_cast<double>(matching) / static_cast<double>(pixels);
}

// A part of the image a scene compares on its own as well (a cell of render.gd's grid): the pixels from (x0, y0) up to
// (x1, y1), x1 and y1 not included.
struct ImageRegion {
    std::string name;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// The share of a region's pixels within the tolerance (the region clipped to the image), and its largest difference.
inline double RegionMatchShare(const std::vector<std::byte> &image, const std::vector<std::byte> &reference,
                               Extent size, const ImageRegion &region, int &largestDifference) {
    const int x0 = std::max(region.x0, 0), y0 = std::max(region.y0, 0);
    const int x1 = std::min(region.x1, static_cast<int>(size.width));
    const int y1 = std::min(region.y1, static_cast<int>(size.height));
    std::size_t matching = 0, pixels = 0;
    largestDifference = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            const std::size_t p = static_cast<std::size_t>(y) * size.width + static_cast<std::size_t>(x);
            int difference = 0;
            for (std::size_t c = 0; c < kRgba; c++) {
                difference = std::max(difference, std::abs(std::to_integer<int>(image[p * kRgba + c]) -
                                                           std::to_integer<int>(reference[p * kRgba + c])));
            }
            largestDifference = std::max(largestDifference, difference);
            matching += difference <= kChannelTolerance ? 1 : 0;
            pixels++;
        }
    }
    return pixels == 0 ? 1.0 : static_cast<double>(matching) / static_cast<double>(pixels);
}

// The target's pixels as Godot's capture reads them: texture_2d_get converts the image of a viewport that is not
// transparent to its RGB8 format, dropping the alpha its color buffer holds (the opaque pass clears it to 0 behind the
// scene, as Godot's does), and render.gd converts the image back to RGBA8, with an opaque alpha.
inline std::vector<std::byte> AsGodotsViewportImage(std::vector<std::byte> pixels) {
    for (std::size_t p = 0; p < pixels.size() / kRgba; p++) {
        pixels[p * kRgba + kAlpha] = std::byte{0xFF};
    }
    return pixels;
}

// Writes an image beside the test binary as a PPM, so that a failure can be looked at.
inline void SaveForInspection(const std::vector<std::byte> &image, Extent size, const std::string &fileName) {
    std::ofstream file(fileName, std::ios::binary);
    file << "P6\n" << size.width << " " << size.height << "\n255\n";
    for (std::size_t p = 0; p < image.size() / kRgba; p++) {
        file.write(reinterpret_cast<const char *>(&image[p * kRgba]), 3);
    }
}

// Compares a scene's image (as Godot's capture reads it) with the scene's reference.rgba, the whole image and each of
// regions: records the share within the tolerance, the largest difference and the smallest region's share (the
// measurement, REN-14 on), prints them, saves the image as <scene>_runic.ppm when anything misses the tolerance, and
// expects the tolerance of the image and of each region.
inline void ExpectMatchesGodot(const std::string &scene, const std::vector<std::byte> &image, Extent size,
                               std::span<const ImageRegion> regions = {}) {
    const std::vector<std::byte> reference = ReadBytes(ReferenceDir(scene) / "reference.rgba");
    ASSERT_EQ(image.size(), reference.size());
    int largest = 0;
    const double share = MatchShare(image, reference, largest);
    ::testing::Test::RecordProperty("share_within_tolerance", std::to_string(share));
    ::testing::Test::RecordProperty("largest_difference", largest);
    std::printf("RUNIC: %s against Godot's image: %.3f%% of the pixels within %d/255, largest %d/255\n", scene.c_str(),
                share * 100.0, kChannelTolerance, largest);
    std::vector<std::string> missed;
    double smallest = 1.0;
    std::string smallestName;
    for (const ImageRegion &region : regions) {
        int regionLargest = 0;
        const double regionShare = RegionMatchShare(image, reference, size, region, regionLargest);
        if (regionShare < smallest || smallestName.empty()) {
            smallest = regionShare;
            smallestName = region.name;
        }
        if (regionShare < kRequiredMatch) {
            missed.push_back(region.name + " " + std::to_string(regionShare * 100.0) + "% (largest " +
                             std::to_string(regionLargest) + "/255)");
        }
    }
    if (!regions.empty()) {
        ::testing::Test::RecordProperty("smallest_region_share", std::to_string(smallest));
        std::printf("RUNIC: %s's %zu regions: the smallest share %.3f%% (%s)\n", scene.c_str(), regions.size(),
                    smallest * 100.0, smallestName.c_str());
    }
    const std::string inspection = scene + "_runic.ppm";
    if (share < kRequiredMatch || !missed.empty()) {
        SaveForInspection(image, size, inspection);
    }
    EXPECT_GE(share, kRequiredMatch) << "largest difference " << largest << "/255; the image is in " << inspection;
    for (const std::string &region : missed) {
        ADD_FAILURE() << "region " << region << " misses the tolerance; the image is in " << inspection;
    }
}

} // namespace Runic::Renderer::Testing

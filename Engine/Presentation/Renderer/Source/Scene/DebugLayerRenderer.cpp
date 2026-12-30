/**************************************************************************/
/*  material.cpp                                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/material.cpp, scene/resources/immediate_mesh.cpp; rewritten in Runic types.
// The debug layer (REN-4): see DebugLayerRenderer.hpp. The material code is what BaseMaterial3D::_update_shader writes
// for the gizmo and label materials (get_material_for_2d_params); the rest is the Runic side of the upload.

#include "Scene/DebugLayerRenderer.hpp"

#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneCull.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <set>
#include <span>
#include <string_view>
#include <utility>

namespace {

constexpr std::size_t kFontGlyphCount = 128; // U+0000 to U+007F
constexpr std::size_t kFontGlyphRows = 8;

} // namespace

// font8x8's basic latin glyphs (Source/Scene/DebugFont.c): a byte a row, the lowest bit the leftmost pixel.
extern "C" char font8x8_basic[kFontGlyphCount][kFontGlyphRows];

namespace Runic::Renderer::Detail {

namespace {

using ::Runic::RenderData::DebugBatch;
using ::Runic::RenderData::DebugPrimitive;
using ::Runic::RenderData::PackedColor;

constexpr std::array<const char *, 2> kShapeShaderPaths = {"engine:debug_shapes.gdshader",
                                                           "engine:debug_shapes_overlay.gdshader"};
constexpr std::array<const char *, 2> kTextShaderPaths = {"engine:debug_text.gdshader",
                                                          "engine:debug_text_overlay.gdshader"};
constexpr std::string_view kFontUniform = "texture_albedo";

// The render modes of a gizmo material (TRANSPARENCY_ALPHA, SHADING_MODE_UNSHADED, CULL_DISABLED), and the overlay
// batch's FLAG_DISABLE_DEPTH_TEST.
constexpr std::string_view kRenderModes = "blend_mix, depth_draw_opaque, cull_disabled, unshaded";
constexpr std::array<std::string_view, 2> kDepthTestModes = {"", ", depth_test_disabled"};

// FLAG_SRGB_VERTEX_COLOR and FLAG_ALBEDO_FROM_VERTEX_COLOR; the text's albedo texture (filtered as the 8×8 font
// needs: nearest, no repeat).
constexpr std::string_view kShapeShaderFormat = R"(shader_type spatial;
render_mode {};

void vertex() {{
	// Vertex Color is sRGB: Enabled
	if (!OUTPUT_IS_SRGB) {{
		COLOR.rgb = mix(
				pow((COLOR.rgb + vec3(0.055)) * (1.0 / (1.0 + 0.055)), vec3(2.4)),
				COLOR.rgb * (1.0 / 12.92),
				lessThan(COLOR.rgb, vec3(0.04045)));
	}}
}}

void fragment() {{
	vec4 albedo_tex = vec4(1.0);
	// Vertex Color Use as Albedo: Enabled
	albedo_tex *= COLOR;
	ALBEDO = albedo_tex.rgb;
	ALPHA = albedo_tex.a;
}}
)";
constexpr std::string_view kTextShaderFormat = R"(shader_type spatial;
render_mode {};
uniform sampler2D texture_albedo : source_color, filter_nearest, repeat_disable;

void vertex() {{
	// Vertex Color is sRGB: Enabled
	if (!OUTPUT_IS_SRGB) {{
		COLOR.rgb = mix(
				pow((COLOR.rgb + vec3(0.055)) * (1.0 / (1.0 + 0.055)), vec3(2.4)),
				COLOR.rgb * (1.0 / 12.92),
				lessThan(COLOR.rgb, vec3(0.04045)));
	}}
}}

void fragment() {{
	vec4 albedo_tex = texture(texture_albedo, UV);
	// Vertex Color Use as Albedo: Enabled
	albedo_tex *= COLOR;
	ALBEDO = albedo_tex.rgb;
	ALPHA = albedo_tex.a;
}}
)";

// The overlay batch draws after the world batch (a higher render priority, as an on-top gizmo's).
constexpr std::array<int, 2> kBatchPriorities = {0, 1};
// A stream's mesh is in the frame's space: its geometry instance is placed at the origin.
const Math::Mat4 kStreamTransform{1.0f};

// The font atlas: 16 × 8 glyphs of 8 × 8 texels, white with the glyph in alpha.
constexpr std::uint32_t kGlyphTexels = 8;
constexpr std::uint32_t kAtlasColumns = 16;
constexpr std::uint32_t kAtlasRows = kFontGlyphCount / kAtlasColumns;
constexpr std::size_t kRgbaBytes = 4;
constexpr std::uint8_t kOpaqueByte = 0xFF;
constexpr std::uint8_t kClearByte = 0x00;
constexpr std::size_t kAlphaChannel = 3;
constexpr bool kFontMipmaps = false;
constexpr char kUnknownGlyph = '?';
// A glyph's height on screen in pixels, whatever its distance (a fixed-size label).
constexpr float kGlyphPixels = 16.0f;
constexpr float kHalfSpan = 0.5f;              // half the vertical fov, and half a label (centered on its position)
constexpr std::uint32_t kVerticesPerGlyph = 6; // two triangles

constexpr bool kWithUvs = true;
constexpr bool kWithoutUvs = false;

// A stream's surface, as ImmediateMesh::surface_end packs one with colors (and the text's uvs), without normals.
constexpr std::uint64_t kStreamFormat =
    RSE::ARRAY_FORMAT_VERTEX | RSE::ARRAY_FORMAT_COLOR | RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION;
constexpr std::uint64_t kTextFormat = kStreamFormat | RSE::ARRAY_FORMAT_TEX_UV;
constexpr std::uint32_t kStreamSurface = 0; // a stream's mesh has one surface
constexpr int kRegionStart = 0;             // a region update rewrites the surface's buffers from their start

std::size_t BatchIndex(DebugBatch batch) { return static_cast<std::size_t>(batch); }

RSE::PrimitiveType PrimitiveOf(std::size_t primitive) {
    return primitive == static_cast<std::size_t>(DebugPrimitive::Lines) ? RSE::PRIMITIVE_LINES
                                                                        : RSE::PRIMITIVE_TRIANGLES;
}

// ImmediateMesh::surface_end for Core's vertices: the positions as three floats each; per vertex, its color as RGBA8
// (Core's packed 0xAABBGGRR is those bytes in memory), then its uv as two floats when there are uvs.
SurfaceData PackSurface(std::span<const Math::Vec3> positions, std::span<const PackedColor> colors,
                        std::span<const Math::Vec2> uvs, RSE::PrimitiveType primitive) {
    const bool usesUvs = !uvs.empty();
    SurfaceData sd;
    sd.primitive = primitive;
    sd.format = usesUvs ? kTextFormat : kStreamFormat;
    sd.vertexData.resize(positions.size() * sizeof(Math::Vec3));
    std::memcpy(sd.vertexData.data(), positions.data(), sd.vertexData.size());
    const std::size_t attributeStride = sizeof(PackedColor) + (usesUvs ? sizeof(Math::Vec2) : 0);
    sd.attributeData.resize(positions.size() * attributeStride);
    for (std::size_t i = 0; i < positions.size(); i++) {
        std::memcpy(&sd.attributeData[i * attributeStride], &colors[i], sizeof(PackedColor));
        if (usesUvs) {
            std::memcpy(&sd.attributeData[i * attributeStride + sizeof(PackedColor)], &uvs[i], sizeof(Math::Vec2));
        }
        if (i == 0) {
            sd.aabb = Math::AABB{positions[i], kSmallVec3}; // Must have a bit of size.
        } else {
            sd.aabb = sd.aabb.Expanded(positions[i]);
        }
    }
    sd.vertexCount = std::uint32_t(positions.size());
    return sd;
}

} // namespace

DebugLayerRenderer::DebugLayerRenderer(RenderForwardClustered &forward, MaterialStorage &materials,
                                       TextureStorage &textures, MeshStorage &meshes)
    : m_Forward(forward), m_Materials(materials), m_Textures(textures), m_Meshes(meshes) {}

DebugLayerRenderer::~DebugLayerRenderer() {
    // The geometry instances go before the meshes they draw.
    for (auto &batch : m_GpuStreams) {
        for (GpuStream &stream : batch) {
            FreeGeometry(stream.geometry);
        }
    }
    for (GpuStream &stream : m_GpuText) {
        FreeGeometry(stream.geometry);
    }
    FreeMeshInstanceGeometries();
    for (auto &batch : m_GpuStreams) {
        for (GpuStream &stream : batch) {
            FreeMesh(stream.mesh);
        }
    }
    for (GpuStream &stream : m_GpuText) {
        FreeMesh(stream.mesh);
    }
    for (auto &[id, cached] : m_CachedMeshes) {
        FreeMesh(cached.mesh);
    }
    for (const auto *rids : {&m_TextMaterials, &m_ShapeMaterials}) {
        for (const Core::Rid material : *rids) {
            if (material.IsValid()) {
                m_Materials.MaterialFree(material);
            }
        }
    }
    for (const auto *rids : {&m_TextShaders, &m_ShapeShaders}) {
        for (const Core::Rid shader : *rids) {
            if (shader.IsValid()) {
                m_Materials.ShaderFree(shader);
            }
        }
    }
    if (m_Font) {
        m_Textures.Free(Core::Rid::FromUint64(m_Font.value));
    }
}

void DebugLayerRenderer::FreeMesh(Core::Rid &mesh) {
    if (mesh.IsValid()) {
        m_Meshes.MeshFree(mesh);
        mesh = Core::Rid();
    }
}

void DebugLayerRenderer::FreeGeometry(RenderGeometryInstance *&geometry) {
    if (geometry != nullptr) {
        m_Forward.GeometryInstanceFree(geometry);
        geometry = nullptr;
    }
}

void DebugLayerRenderer::FreeMeshInstanceGeometries() {
    for (MeshInstanceGeometry &slot : m_MeshInstanceGeometries) {
        FreeGeometry(slot.geometry);
    }
    m_MeshInstanceGeometries.clear();
}

Core::Result<void> DebugLayerRenderer::Initialize() {
    // The font atlas from font8x8's table.
    const Extent atlas{kAtlasColumns * kGlyphTexels, kAtlasRows * kGlyphTexels};
    std::vector<std::uint8_t> pixels(std::size_t(atlas.width) * atlas.height * kRgbaBytes, kOpaqueByte);
    for (std::size_t glyph = 0; glyph < kFontGlyphCount; glyph++) {
        const std::uint32_t column = std::uint32_t(glyph) % kAtlasColumns;
        const std::uint32_t row = std::uint32_t(glyph) / kAtlasColumns;
        for (std::uint32_t y = 0; y < kGlyphTexels; y++) {
            const auto bits = static_cast<unsigned char>(font8x8_basic[glyph][y]);
            for (std::uint32_t x = 0; x < kGlyphTexels; x++) {
                const std::size_t texel = std::size_t(row * kGlyphTexels + y) * atlas.width + column * kGlyphTexels + x;
                pixels[texel * kRgbaBytes + kAlphaChannel] = ((bits >> x) & 1u) != 0 ? kOpaqueByte : kClearByte;
            }
        }
    }
    Core::Result<Core::Image> font =
        Core::Image::FromData(atlas.width, atlas.height, kFontMipmaps, Core::ImageFormat::Rgba8, std::move(pixels));
    if (!font) {
        return Core::Fail("the debug font image: " + font.GetError().message);
    }
    // As Godot's RenderingServer makes a 2D texture (texture_2d_create): allocate, then initialize.
    const Core::Rid fontTexture = m_Textures.TextureAllocate();
    m_Textures.Texture2dInitialize(fontTexture, font.Value());
    if (!m_Textures.TextureGetRdTexture(fontTexture)) {
        return Core::Fail("the debug font texture");
    }
    m_Font = Texture2DId{fontTexture.GetId()};

    for (std::size_t batch = 0; batch < kBatchCount; batch++) {
        const std::string modes = std::string(kRenderModes) + std::string(kDepthTestModes[batch]);
        Core::Result<Core::Rid> shapes =
            CreateShader(kShapeShaderPaths[batch], std::vformat(kShapeShaderFormat, std::make_format_args(modes)));
        if (!shapes) {
            return Core::Fail("the debug shapes material: " + shapes.GetError().message);
        }
        m_ShapeShaders[batch] = shapes.Value();
        Core::Result<Core::Rid> text =
            CreateShader(kTextShaderPaths[batch], std::vformat(kTextShaderFormat, std::make_format_args(modes)));
        if (!text) {
            return Core::Fail("the debug text material: " + text.GetError().message);
        }
        m_TextShaders[batch] = text.Value();
        m_ShapeMaterials[batch] = CreateMaterial(m_ShapeShaders[batch]);
        m_TextMaterials[batch] = CreateMaterial(m_TextShaders[batch]);
        m_Materials.MaterialSetRenderPriority(m_ShapeMaterials[batch], kBatchPriorities[batch]);
        m_Materials.MaterialSetRenderPriority(m_TextMaterials[batch], kBatchPriorities[batch]);
        // Their uniform sets are made with the queued materials' update, before the frame draws.
        m_Materials.MaterialSetParam(m_TextMaterials[batch], std::string(kFontUniform), ShaderValue(m_Font));
    }
    return {};
}

// As StandardMaterial3D's shader is made (RenderingServer::shader_create, then shader_set_code), with a path the
// diagnostics name.
Core::Result<Core::Rid> DebugLayerRenderer::CreateShader(const std::string &path, const std::string &code) {
    const Core::Rid shader = m_Materials.ShaderAllocate();
    m_Materials.ShaderInitialize(shader);
    m_Materials.ShaderSetPathHint(shader, path);
    m_Materials.ShaderSetCode(shader, code);
    const auto *data = static_cast<const SceneShaderForwardClustered::ShaderData *>(m_Materials.ShaderGetData(shader));
    if (data == nullptr || !data->IsValid()) {
        std::string message = data != nullptr ? std::format("{}:{}: {}", data->diagnostic.file, data->diagnostic.line,
                                                            data->diagnostic.message)
                                              : path;
        m_Materials.ShaderFree(shader);
        return Core::Fail(std::move(message));
    }
    return shader;
}

Core::Rid DebugLayerRenderer::CreateMaterial(Core::Rid shader) {
    const Core::Rid material = m_Materials.MaterialAllocate();
    m_Materials.MaterialInitialize(material);
    m_Materials.MaterialSetShader(material, shader);
    return material;
}

void DebugLayerRenderer::Set(const ::Runic::RenderData::DebugGeometry &geometry,
                             const ::Runic::RenderData::DebugMeshLibrary *library) {
    for (std::size_t batch = 0; batch < kBatchCount; batch++) {
        for (std::size_t primitive = 0; primitive < kPrimitiveCount; primitive++) {
            Stream &stream = m_Streams[batch][primitive];
            const auto positions = geometry.Positions(DebugBatch(batch), DebugPrimitive(primitive));
            const auto colors = geometry.Colors(DebugBatch(batch), DebugPrimitive(primitive));
            stream.positions.assign(positions.begin(), positions.end());
            stream.colors.assign(colors.begin(), colors.end());
        }
    }
    m_Texts.clear();
    for (const ::Runic::RenderData::DebugText &text : geometry.Texts()) {
        m_Texts.push_back({text.position, text.color, text.batch, std::string(geometry.TextOf(text))});
    }
    const auto instances = geometry.MeshInstances();
    m_MeshInstances.assign(instances.begin(), instances.end());
    if (library == nullptr) {
        m_LibraryChanged = !m_LibraryMeshes.empty();
        m_LibraryMeshes.clear();
        m_LibraryRevision = 0;
    } else if (library->Revision() != m_LibraryRevision || m_LibraryMeshes.empty()) {
        m_LibraryRevision = library->Snapshot(m_LibraryMeshes);
        m_LibraryChanged = true;
    }
}

bool DebugLayerRenderer::Upload(GpuStream &gpu, const Stream &stream, bool withUvs, RSE::PrimitiveType primitive) {
    if (stream.colors.size() != stream.positions.size() || (withUvs && stream.uvs.size() != stream.positions.size())) {
        return false;
    }
    const SurfaceData sd =
        PackSurface(stream.positions, stream.colors,
                    withUvs ? std::span<const Math::Vec2>(stream.uvs) : std::span<const Math::Vec2>(), primitive);
    if (gpu.mesh.IsNull()) {
        gpu.mesh = m_Meshes.MeshAllocate();
        m_Meshes.MeshInitialize(gpu.mesh);
    }
    if (gpu.vertexCount == sd.vertexCount) {
        // As many vertices as the surface has: its buffers are rewritten in place.
        m_Meshes.MeshSurfaceUpdateVertexRegion(gpu.mesh, kStreamSurface, kRegionStart, sd.vertexData);
        m_Meshes.MeshSurfaceUpdateAttributeRegion(gpu.mesh, kStreamSurface, kRegionStart, sd.attributeData);
        return true;
    }
    // ImmediateMesh's clear_surfaces, then surface_end's mesh_add_surface.
    m_Meshes.MeshClear(gpu.mesh);
    gpu.vertexCount = 0;
    m_Meshes.MeshAddSurface(gpu.mesh, sd);
    if (m_Meshes.MeshGetSurfaceCount(gpu.mesh) == 0) {
        return false;
    }
    gpu.vertexCount = sd.vertexCount;
    return true;
}

void DebugLayerRenderer::BuildText(const CameraSpec &camera, Extent target) {
    for (Stream &stream : m_TextStreams) {
        stream = {};
    }
    const Math::Vec3 origin(camera.transform[3]);
    const Math::Vec3 right = Math::Normalize(Math::Vec3(camera.transform[0]));
    const Math::Vec3 up = Math::Normalize(Math::Vec3(camera.transform[1]));
    const Math::Vec3 forward = -Math::Normalize(Math::Vec3(camera.transform[2]));
    // The view's height at a distance of one metre (Camera3D keeps the height: fov is vertical).
    const float viewHeightPerDistance = 2.0f * std::tan(camera.fovDegrees * Math::kRadiansPerDegree * kHalfSpan);
    for (const Text &text : m_Texts) {
        const float distance = Math::Dot(text.position - origin, forward);
        if (distance <= camera.zNear || text.text.empty()) {
            continue; // behind the camera
        }
        // A fixed-size label: the world size of kGlyphPixels screen pixels at this distance.
        const float glyph = kGlyphPixels * distance * viewHeightPerDistance / float(target.height);
        const float width = glyph * float(text.text.size());
        const Math::Vec3 topLeft = text.position - right * (width * kHalfSpan) + up * (glyph * kHalfSpan);
        Stream &stream = m_TextStreams[BatchIndex(text.batch)];
        for (std::size_t i = 0; i < text.text.size(); i++) {
            const unsigned char c = static_cast<unsigned char>(text.text[i]);
            const std::uint32_t code = c < kFontGlyphCount ? c : static_cast<unsigned char>(kUnknownGlyph);
            const std::uint32_t column = code % kAtlasColumns;
            const std::uint32_t row = code / kAtlasColumns;
            const float u0 = float(column) / float(kAtlasColumns);
            const float v0 = float(row) / float(kAtlasRows);
            const float u1 = u0 + 1.0f / float(kAtlasColumns);
            const float v1 = v0 + 1.0f / float(kAtlasRows);
            const Math::Vec3 tl = topLeft + right * (glyph * float(i));
            const Math::Vec3 tr = tl + right * glyph;
            const Math::Vec3 bl = tl - up * glyph;
            const Math::Vec3 br = tr - up * glyph;
            stream.positions.insert(stream.positions.end(), {tl, bl, tr, tr, bl, br});
            stream.uvs.insert(stream.uvs.end(), {Math::Vec2(u0, v0), Math::Vec2(u0, v1), Math::Vec2(u1, v0),
                                                 Math::Vec2(u1, v0), Math::Vec2(u0, v1), Math::Vec2(u1, v1)});
            stream.colors.insert(stream.colors.end(), kVerticesPerGlyph, text.color);
        }
    }
}

void DebugLayerRenderer::UpdateCachedMeshes() {
    if (!m_LibraryChanged) {
        return;
    }
    m_LibraryChanged = false;
    // The mesh instances' geometry instances go before the meshes the change frees; the frame makes them again.
    FreeMeshInstanceGeometries();
    std::set<Core::DebugMeshId> present;
    for (const auto &entry : m_LibraryMeshes) {
        present.insert(entry.id);
        CachedMesh &cached = m_CachedMeshes[entry.id];
        if (cached.revision == entry.revision && entry.revision != 0) {
            continue;
        }
        FreeMesh(cached.mesh);
        cached = {};
        cached.revision = entry.revision;
        const std::array<std::pair<const std::vector<Math::Vec3> *, const std::vector<PackedColor> *>, kPrimitiveCount>
            arrays = {{{&entry.mesh->linePositions, &entry.mesh->lineColors},
                       {&entry.mesh->trianglePositions, &entry.mesh->triangleColors}}};
        for (std::size_t primitive = 0; primitive < kPrimitiveCount; primitive++) {
            const auto &[positions, colors] = arrays[primitive];
            if (positions->empty() || colors->size() != positions->size()) {
                continue;
            }
            if (cached.mesh.IsNull()) {
                cached.mesh = m_Meshes.MeshAllocate();
                m_Meshes.MeshInitialize(cached.mesh);
            }
            const auto surface = std::uint32_t(m_Meshes.MeshGetSurfaceCount(cached.mesh));
            m_Meshes.MeshAddSurface(cached.mesh, PackSurface(*positions, *colors, {}, PrimitiveOf(primitive)));
            cached.surfaceIndex[primitive] = surface;
            cached.present[primitive] = std::uint32_t(m_Meshes.MeshGetSurfaceCount(cached.mesh)) > surface;
        }
    }
    for (auto it = m_CachedMeshes.begin(); it != m_CachedMeshes.end();) {
        if (present.contains(it->first)) {
            ++it;
            continue;
        }
        FreeMesh(it->second.mesh);
        it = m_CachedMeshes.erase(it);
    }
}

RenderGeometryInstance *DebugLayerRenderer::StreamGeometry(GpuStream &gpu, Core::Rid material) {
    const Math::AABB aabb = m_Meshes.MeshGetAabb(gpu.mesh);
    if (gpu.geometry == nullptr) {
        gpu.geometry = m_Forward.GeometryInstanceCreate(gpu.mesh);
        if (gpu.geometry == nullptr) {
            return nullptr;
        }
        gpu.aabb = aabb;
        SceneCull::SetupGeometryInstance(*gpu.geometry, material, kStreamTransform, aabb);
    } else if (gpu.aabb != aabb) {
        gpu.aabb = aabb;
        gpu.geometry->SetTransform(kStreamTransform, aabb, aabb);
    }
    return gpu.geometry;
}

void DebugLayerRenderer::CountSurface(Core::Rid mesh, std::uint32_t surface, RenderStats &stats) const {
    void *meshSurface = m_Meshes.MeshGetSurface(mesh, surface);
    stats.debug.objects++;
    stats.debug.drawCalls++;
    stats.debug.primitives += RenderForwardClustered::IndicesToPrimitives(
        m_Meshes.MeshSurfaceGetPrimitive(meshSurface), m_Meshes.MeshSurfaceGetVerticesDrawnCount(meshSurface));
    stats.debugVertices += m_Meshes.MeshSurfaceGetVertexCount(meshSurface);
}

void DebugLayerRenderer::AppendInstances(const CameraSpec &camera, Extent target,
                                         std::vector<RenderGeometryInstance *> &instances, RenderStats &stats) {
    BuildText(camera, target);
    for (std::size_t batch = 0; batch < kBatchCount; batch++) {
        for (std::size_t primitive = 0; primitive < kPrimitiveCount; primitive++) {
            const Stream &stream = m_Streams[batch][primitive];
            GpuStream &gpu = m_GpuStreams[batch][primitive];
            if (stream.positions.empty() || !Upload(gpu, stream, kWithoutUvs, PrimitiveOf(primitive))) {
                continue;
            }
            if (RenderGeometryInstance *geometry = StreamGeometry(gpu, m_ShapeMaterials[batch])) {
                instances.push_back(geometry);
                CountSurface(gpu.mesh, kStreamSurface, stats);
            }
        }
        const Stream &text = m_TextStreams[batch];
        GpuStream &gpuText = m_GpuText[batch];
        if (!text.positions.empty() && Upload(gpuText, text, kWithUvs, RSE::PRIMITIVE_TRIANGLES)) {
            if (RenderGeometryInstance *geometry = StreamGeometry(gpuText, m_TextMaterials[batch])) {
                instances.push_back(geometry);
                CountSurface(gpuText.mesh, kStreamSurface, stats);
            }
        }
    }

    UpdateCachedMeshes();
    std::size_t used = 0;
    for (const auto &instance : m_MeshInstances) {
        const auto found = m_CachedMeshes.find(instance.mesh);
        if (found == m_CachedMeshes.end() || found->second.mesh.IsNull()) {
            continue;
        }
        const CachedMesh &cached = found->second;
        Math::Mat4 transform(Math::ToMat3(instance.rotation));
        transform[3] = Math::Vec4(instance.position, 1.0f);
        const Core::Rid material = m_ShapeMaterials[BatchIndex(instance.batch)];
        const Math::AABB aabb = m_Meshes.MeshGetAabb(cached.mesh);
        if (used == m_MeshInstanceGeometries.size()) {
            m_MeshInstanceGeometries.emplace_back();
        }
        MeshInstanceGeometry &slot = m_MeshInstanceGeometries[used];
        if (slot.geometry != nullptr && slot.mesh != cached.mesh) {
            FreeGeometry(slot.geometry);
        }
        if (slot.geometry == nullptr) {
            slot.geometry = m_Forward.GeometryInstanceCreate(cached.mesh);
            if (slot.geometry == nullptr) {
                continue;
            }
            slot.mesh = cached.mesh;
            slot.material = material;
            slot.transform = transform;
            SceneCull::SetupGeometryInstance(*slot.geometry, material, transform, aabb);
        } else {
            if (slot.material != material) {
                slot.material = material;
                slot.geometry->SetMaterialOverride(material);
            }
            if (slot.transform != transform) {
                slot.transform = transform;
                slot.geometry->SetTransform(transform, aabb, SceneCull::TransformedAabb(transform, aabb));
            }
        }
        used++;
        instances.push_back(slot.geometry);
        for (std::size_t primitive = 0; primitive < kPrimitiveCount; primitive++) {
            if (cached.present[primitive]) {
                CountSurface(cached.mesh, cached.surfaceIndex[primitive], stats);
            }
        }
    }
    // The slots no mesh instance used this frame: their geometry instances go.
    for (std::size_t i = used; i < m_MeshInstanceGeometries.size(); i++) {
        FreeGeometry(m_MeshInstanceGeometries[i].geometry);
    }
    m_MeshInstanceGeometries.resize(used);
}

} // namespace Runic::Renderer::Detail

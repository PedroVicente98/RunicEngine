/**************************************************************************/
/*  shader_rd.cpp                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/shader_rd.cpp; rewritten in Runic types.
#include "Shaders/ShaderRd.hpp"

#include "Assert.hpp"
#include "CryptoCore.hpp"
#include "Device/ErrorChecks.hpp"
#include "Device/RenderingDevice.hpp"
#include "EngineVersion.hpp"
#include "Log.hpp"
#include "Shaders/ShaderStrings.hpp"
#include "WorkerPool.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>

#define ENABLE_SHADER_CACHE 1

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "shader rd";

// What setup and setup_raytracing hash with the stages' code (Godot's labels; the version is Runic's: D81).
constexpr std::string_view kVersionNumberLabel = "[GodotVersionNumber]";
constexpr std::string_view kVersionHashLabel = "[GodotVersionHash]";
constexpr std::string_view kVertexLabel = "[Vertex]";
constexpr std::string_view kFragmentLabel = "[Fragment]";
constexpr std::string_view kComputeLabel = "[Compute]";
constexpr std::string_view kRaygenLabel = "[Raygen]";
constexpr std::string_view kAnyHitLabel = "[AnyHit]";
constexpr std::string_view kClosestHitLabel = "[ClosestHit]";
constexpr std::string_view kMissLabel = "[Miss]";
constexpr std::string_view kIntersectionLabel = "[Intersection]";
constexpr std::string_view kDebugInfoLabel = "[DebugInfo]";
constexpr std::string_view kDebugInfoOn = "1";
constexpr std::string_view kDebugInfoOff = "0";

// What _version_get_sha1 hashes.
constexpr std::string_view kUniformsLabel = "[uniforms]";
constexpr std::string_view kVertexGlobalsLabel = "[vertex_globals]";
constexpr std::string_view kFragmentGlobalsLabel = "[fragment_globals]";
constexpr std::string_view kComputeGlobalsLabel = "[compute_globals]";
constexpr std::string_view kRaygenGlobalsLabel = "[raygen_globals]";
constexpr std::string_view kAnyHitGlobalsLabel = "[any_hit_globals]";
constexpr std::string_view kClosestHitGlobalsLabel = "[closest_hit_globals]";
constexpr std::string_view kMissGlobalsLabel = "[miss_globals]";
constexpr std::string_view kIntersectionGlobalsLabel = "[intersection_globals]";
constexpr std::string_view kCodeLabelFormat = "[code:{}]";
constexpr std::string_view kCustomDefinesLabelFormat = "[custom_defines:{}]";

// What _initialize_cache hashes for a group.
constexpr std::string_view kBaseHashLabel = "[base_hash]";
constexpr std::string_view kGeneralDefinesLabel = "[general_defines]";
constexpr std::string_view kGroupIdLabel = "[group_id]";
constexpr std::string_view kVariantDefinesLabelFormat = "[variant_defines:{}]";
constexpr std::string_view kDynamicBufferLabel = "[dynamic_buffer]";

// The cache file: its header, its version, then each variant's size and bytes.
const char *const kShaderFileHeader = "GDSC";
constexpr std::size_t kShaderFileHeaderSize = 4;
constexpr std::uint32_t kCacheFileVersion = 4;
constexpr std::string_view kCacheFileExtension = ".cache";
constexpr std::string_view kApiNameSeparator = ".";

// The compute defines the constructor picks by vendor.
constexpr std::string_view kNvidiaVendorName = "NVIDIA";
constexpr std::string_view kComputeDefines32Threads =
    "\n#define NATIVE_LOCAL_GROUP_SIZE 32\n#define NATIVE_LOCAL_SIZE_2D_X 8\n#define NATIVE_LOCAL_SIZE_2D_Y 4\n";
constexpr std::string_view kComputeDefines64Threads =
    "\n#define NATIVE_LOCAL_GROUP_SIZE 64\n#define NATIVE_LOCAL_SIZE_2D_X 8\n#define NATIVE_LOCAL_SIZE_2D_Y 8\n";

// What _compile_variant names a shader: its ShaderRD's name, then the variant.
constexpr std::string_view kVariantNameFormat = "{}:{}";

// The native source code's stage names.
constexpr std::string_view kVertexStageName = "vertex";
constexpr std::string_view kFragmentStageName = "fragment";
constexpr std::string_view kComputeStageName = "compute";
constexpr std::string_view kRaygenStageName = "raygen";
constexpr std::string_view kAnyHitStageName = "any_hit";
constexpr std::string_view kClosestHitStageName = "closest_hit";
constexpr std::string_view kMissStageName = "miss";
constexpr std::string_view kIntersectionStageName = "intersection";

// The group a ShaderRD initialized without groups has, always enabled.
constexpr int kOnlyGroup = 0;
constexpr bool kGroupEnabled = true;
constexpr bool kVariantEnabled = true;

// Godot's WorkerThreadPool::GroupID 0: no task.
constexpr std::uint32_t kNoElement = 0;

// FileAccess::get_32: four bytes, little-endian (FileAccess's default); what is missing at the end reads as zero.
std::uint32_t Get32(std::ifstream &file) {
    constexpr int kByteBits = 8;
    std::uint8_t bytes[sizeof(std::uint32_t)] = {};
    file.read(reinterpret_cast<char *>(bytes), sizeof(bytes));
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < sizeof(bytes); i++) {
        value |= std::uint32_t(bytes[i]) << (i * kByteBits);
    }
    return value;
}

// FileAccess::get_buffer: the bytes read.
std::uint64_t GetBuffer(std::ifstream &file, std::uint8_t *data, std::uint64_t length) {
    file.read(reinterpret_cast<char *>(data), static_cast<std::streamsize>(length));
    return static_cast<std::uint64_t>(file.gcount());
}

// FileAccess::open(READ): the file, or none when it cannot be opened.
std::unique_ptr<std::ifstream> OpenForRead(const std::string &path) {
    auto file = std::make_unique<std::ifstream>(path, std::ios::binary);
    if (!file->is_open()) {
        return nullptr;
    }
    return file;
}

// DirAccess's change_dir then make_dir: the folder exists, or it was made.
bool ChangeOrMakeDir(const std::filesystem::path &path) {
    std::error_code error;
    if (std::filesystem::is_directory(path, error)) {
        return true;
    }
    return std::filesystem::create_directory(path, error);
}

} // namespace

struct ShaderRd::GroupTask {
    ShaderRd *shader = nullptr;
    void (ShaderRd::*method)(std::uint32_t, CompileData) = nullptr;
    CompileData data;
    std::uint32_t elements = kNoElement;
    std::atomic<std::uint32_t> index{kNoElement};
    Core::JobGroup group;
};

void ShaderRd::RunGroupTask(void *user, std::uint32_t) {
    GroupTask &task = *static_cast<GroupTask *>(user);
    std::uint32_t workIndex = 0;
    while ((workIndex = task.index.fetch_add(1, std::memory_order_relaxed)) < task.elements) {
        (task.shader->*task.method)(workIndex, task.data);
    }
}

std::shared_ptr<ShaderRd::GroupTask> ShaderRd::AddTemplateGroupTask(void (ShaderRd::*method)(std::uint32_t,
                                                                                             CompileData),
                                                                    CompileData data, std::uint32_t elements) {
    auto task = std::make_shared<GroupTask>();
    task->shader = this;
    task->method = method;
    task->data = data;
    task->elements = elements;
    if (m_WorkerPool == nullptr) {
        RunGroupTask(task.get(), Core::kDrivingWorker); // no pool: every element on the calling thread
        return task;
    }
    if (elements == kNoElement) {
        return task; // Godot's group of zero elements is complete at once
    }
    const std::uint32_t tasks = std::max(Core::kSingleWorker, m_WorkerPool->WorkerCount());
    for (std::uint32_t i = 0; i < tasks; i++) {
        m_WorkerPool->Submit(Core::Job{&ShaderRd::RunGroupTask, task.get()}, task->group);
    }
    return task;
}

void ShaderRd::WaitForGroupTaskCompletion(GroupTask &task) {
    if (m_WorkerPool != nullptr) {
        m_WorkerPool->Wait(task.group);
    }
}

void ShaderRd::AddStage(const char *code, StageType stageType) { m_StageTemplates.AddStage(code, stageType); }

void ShaderRd::Setup(const char *vertexCode, const char *fragmentCode, const char *computeCode, const char *name) {
    m_Name = name;

    if (computeCode) {
        AddStage(computeCode, STAGE_TYPE_COMPUTE);
        m_PipelineType = PipelineType::Compute;
    } else {
        m_PipelineType = PipelineType::Rasterization;
        if (vertexCode) {
            AddStage(vertexCode, STAGE_TYPE_VERTEX);
        }
        if (fragmentCode) {
            AddStage(fragmentCode, STAGE_TYPE_FRAGMENT);
        }
    }

    std::string tohash;
    tohash += kVersionNumberLabel;
    tohash += Core::EngineVersionNumber();
    tohash += kVersionHashLabel;
    tohash += Core::EngineVersionHash();
    tohash += kVertexLabel;
    tohash += vertexCode ? vertexCode : "";
    tohash += kFragmentLabel;
    tohash += fragmentCode ? fragmentCode : "";
    tohash += kComputeLabel;
    tohash += computeCode ? computeCode : "";
    tohash += kDebugInfoLabel;
    tohash += m_Device.GetRenderingDevice().GetSpec().generateSpirvDebugInfo ? kDebugInfoOn : kDebugInfoOff;

    m_BaseSha256 = Core::Sha256Text(tohash);
}

void ShaderRd::SetupRaytracing(const char *raygenCode, const char *anyHitCode, const char *closestHitCode,
                               const char *missCode, const char *intersectionCode, const char *name) {
    m_Name = name;

    m_PipelineType = PipelineType::Raytracing;
    if (raygenCode) {
        AddStage(raygenCode, STAGE_TYPE_RAYGEN);
    }
    if (anyHitCode) {
        AddStage(anyHitCode, STAGE_TYPE_ANY_HIT);
    }
    if (closestHitCode) {
        AddStage(closestHitCode, STAGE_TYPE_CLOSEST_HIT);
    }
    if (missCode) {
        AddStage(missCode, STAGE_TYPE_MISS);
    }
    if (intersectionCode) {
        AddStage(intersectionCode, STAGE_TYPE_INTERSECTION);
    }

    std::string tohash;
    tohash += kVersionNumberLabel;
    tohash += Core::EngineVersionNumber();
    tohash += kVersionHashLabel;
    tohash += Core::EngineVersionHash();
    tohash += kRaygenLabel;
    tohash += raygenCode ? raygenCode : "";
    tohash += kAnyHitLabel;
    tohash += anyHitCode ? anyHitCode : "";
    tohash += kClosestHitLabel;
    tohash += closestHitCode ? closestHitCode : "";
    tohash += kMissLabel;
    tohash += missCode ? missCode : "";
    tohash += kIntersectionLabel;
    tohash += intersectionCode ? intersectionCode : "";
    tohash += kDebugInfoLabel;
    tohash += m_Device.GetRenderingDevice().GetSpec().generateSpirvDebugInfo ? kDebugInfoOn : kDebugInfoOff;

    m_BaseSha256 = Core::Sha256Text(tohash);
}

Core::Rid ShaderRd::VersionCreate(bool embedded) {
    // initialize() was never called
    RUNIC_ERR_FAIL_COND_V(m_GroupToVariantMap.empty(), Core::Rid());

    Version version;
    version.dirty = true;
    version.valid = false;
    version.initializeNeeded = true;
    version.embedded = embedded;
    version.variants.clear();
    version.variantData.clear();

    version.mutex = new std::recursive_mutex;
    const Core::Rid rid = m_VersionOwner.MakeRid(version);
    {
        std::lock_guard lock(m_VersionsMutex);
        m_VersionMutexes.insert({rid, version.mutex});
    }

    if (embedded) {
        std::lock_guard lock(s_ShaderVersionsEmbeddedSetMutex);
        s_ShaderVersionsEmbeddedSet.insert({this, rid});
    }

    return rid;
}

void ShaderRd::InitializeVersion(Version *version) {
    ClearVersion(version);

    version->valid = false;
    version->dirty = false;

    version->variants.assign(m_VariantDefines.size(), ShaderId());
    version->variantData.resize(m_VariantDefines.size());
    version->groupCompilationTasks.assign(m_GroupEnabled.size(), nullptr);
    version->groupLoadedFromCache.assign(m_GroupEnabled.size(), false);
}

void ShaderRd::ClearVersion(Version *version) {
    CompileEnsureFinished(version);

    // Clear versions if they exist.
    if (!version->variants.empty()) {
        for (std::size_t i = 0; i < m_VariantDefines.size(); i++) {
            if (version->variants[i].IsValid()) {
                m_Device.FreeRid(version->variants[i]);
            }
        }

        version->variants.clear();
        version->variantData.clear();
    }
}

void ShaderRd::BuildVariantCode(std::string &builder, std::uint32_t variant, const Version *version,
                                const ShaderTemplate::StageTemplate &stageTemplate) const {
    const VariantDefines defines{m_GeneralDefines, m_VariantDefines[variant].text,
                                 m_Device.GetRenderingDevice().GetSpec().renderingDriver};
    m_StageTemplates.BuildVariantCode(builder, defines, *version, stageTemplate);
}

std::vector<std::string> ShaderRd::BuildVariantStageSources(std::uint32_t variant, CompileData data) {
    if (!m_VariantsEnabled[variant]) {
        return std::vector<std::string>(); // Variant is disabled, return.
    }

    const VariantDefines defines{m_GeneralDefines, m_VariantDefines[variant].text,
                                 m_Device.GetRenderingDevice().GetSpec().renderingDriver};
    return m_StageTemplates.BuildStageSources(m_PipelineType, defines, *data.version);
}

void ShaderRd::CompileVariant(std::uint32_t variant, CompileData data) {
    const std::uint32_t variantId = static_cast<std::uint32_t>(m_GroupToVariantMap.at(data.group)[variant]);
    if (!m_VariantsEnabled[variantId]) {
        return; // Variant is disabled, return.
    }

    const std::vector<std::string> variantStageSources = BuildVariantStageSources(variantId, data);
    const std::vector<ShaderStageSpirvData> variantStages =
        CompileStages(m_Device, variantStageSources, m_DynamicBuffers);
    RUNIC_ERR_FAIL_COND(variantStages.empty());

    const std::vector<std::uint8_t> shaderData =
        m_Device.ShaderCompileBinaryFromSpirv(variantStages, std::format(kVariantNameFormat, m_Name, variantId));
    RUNIC_ERR_FAIL_COND(shaderData.empty());

    {
        data.version->variants[variantId] = m_Device.ShaderCreateFromBytecodeWithSamplers(
            shaderData, data.version->variants[variantId], m_ImmutableSamplers);
        data.version->variantData[variantId] = shaderData;
    }
}

std::vector<std::string> ShaderRd::VersionBuildVariantStageSources(Core::Rid versionId, int variant) {
    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL_V(version, std::vector<std::string>());

    if (version->dirty) {
        InitializeVersion(version);
    }

    CompileData compileData;
    compileData.version = version;
    compileData.group = static_cast<int>(m_VariantToGroup[variant]);
    return BuildVariantStageSources(static_cast<std::uint32_t>(variant), compileData);
}

ShaderNativeSourceCode ShaderRd::VersionGetNativeSourceCode(Core::Rid versionId) {
    Version *version = m_VersionOwner.GetOrNull(versionId);
    ShaderNativeSourceCode sourceCode;
    RUNIC_ERR_FAIL_NULL_V(version, sourceCode);

    std::lock_guard lock(*version->mutex);

    sourceCode.versions.resize(m_VariantDefines.size());

    const auto addStage = [&](std::size_t i, StageType stageType, std::string_view stageName) {
        std::string builder;
        BuildVariantCode(builder, static_cast<std::uint32_t>(i), version, m_StageTemplates.GetStageTemplate(stageType));

        ShaderNativeSourceCode::Version::Stage stage;
        stage.name = stageName;
        stage.code = builder;

        sourceCode.versions[i].stages.push_back(stage);
    };

    for (std::size_t i = 0; i < sourceCode.versions.size(); i++) {
        if (m_PipelineType == PipelineType::Rasterization) {
            // Vertex stage.
            addStage(i, STAGE_TYPE_VERTEX, kVertexStageName);
        }

        if (m_PipelineType == PipelineType::Rasterization) {
            // Fragment stage.
            addStage(i, STAGE_TYPE_FRAGMENT, kFragmentStageName);
        }

        if (m_PipelineType == PipelineType::Compute) {
            // Compute stage.
            addStage(i, STAGE_TYPE_COMPUTE, kComputeStageName);
        }

        if (m_PipelineType == PipelineType::Raytracing) {
            // Raygen stage.
            addStage(i, STAGE_TYPE_RAYGEN, kRaygenStageName);
        }
        if (m_PipelineType == PipelineType::Raytracing) {
            // Any hit stage.
            addStage(i, STAGE_TYPE_ANY_HIT, kAnyHitStageName);
        }
        if (m_PipelineType == PipelineType::Raytracing) {
            // Closest hit stage.
            addStage(i, STAGE_TYPE_CLOSEST_HIT, kClosestHitStageName);
        }
        if (m_PipelineType == PipelineType::Raytracing) {
            // Miss stage.
            addStage(i, STAGE_TYPE_MISS, kMissStageName);
        }
        if (m_PipelineType == PipelineType::Raytracing) {
            // Intersection stage.
            addStage(i, STAGE_TYPE_INTERSECTION, kIntersectionStageName);
        }
    }

    return sourceCode;
}

std::string ShaderRd::VersionGetCacheFileRelativePath(Core::Rid versionId, int group, const std::string &apiName) {
    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL_V(version, std::string());

    return GetCacheFileRelativePath(version, group, apiName);
}

std::string ShaderRd::VersionGetSha1(Version *version) const {
    std::string hashBuild;

    hashBuild += kUniformsLabel;
    hashBuild += version->uniforms;
    hashBuild += kVertexGlobalsLabel;
    hashBuild += version->vertexGlobals;
    hashBuild += kFragmentGlobalsLabel;
    hashBuild += version->fragmentGlobals;
    hashBuild += kComputeGlobalsLabel;
    hashBuild += version->computeGlobals;
    hashBuild += kRaygenGlobalsLabel;
    hashBuild += version->raygenGlobals;
    hashBuild += kAnyHitGlobalsLabel;
    hashBuild += version->anyHitGlobals;
    hashBuild += kClosestHitGlobalsLabel;
    hashBuild += version->closestHitGlobals;
    hashBuild += kMissGlobalsLabel;
    hashBuild += version->missGlobals;
    hashBuild += kIntersectionGlobalsLabel;
    hashBuild += version->intersectionGlobals;

    // Godot sorts the section names (StringName::AlphCompare); the map keeps them sorted.
    for (const auto &[name, code] : version->codeSections) {
        hashBuild += std::format(kCodeLabelFormat, name);
        hashBuild += code;
    }
    for (std::size_t i = 0; i < version->customDefines.size(); i++) {
        hashBuild += std::format(kCustomDefinesLabelFormat, i);
        hashBuild += version->customDefines[i];
    }

    return Core::Sha1Text(hashBuild);
}

std::string ShaderRd::GetCacheFileRelativePath(Version *version, int group, const std::string &apiName) {
    const std::string sha1 = VersionGetSha1(version);
    return PathJoin(PathJoin(m_Name, m_GroupSha256[group]), sha1) + std::string(kApiNameSeparator) + apiName +
           std::string(kCacheFileExtension);
}

std::string ShaderRd::GetCacheFilePath(Version *version, int group, const std::string &apiName, bool userDir) {
    const std::string &shaderCacheDir = userDir ? s_ShaderCacheUserDir : s_ShaderCacheResDir;
    const std::string relativePath = GetCacheFileRelativePath(version, group, apiName);
    return PathJoin(shaderCacheDir, relativePath);
}

void ShaderRd::LoadVariantFromCache(std::uint32_t variant, CompileData data) {
    const std::uint32_t variantId = static_cast<std::uint32_t>(m_GroupToVariantMap.at(data.group)[variant]);
    if (!m_VariantsEnabled[variantId]) {
        data.version->variants[variantId] = ShaderId();
        return; // Variant is disabled, return.
    }

    const ShaderId shader = m_Device.ShaderCreateFromBytecodeWithSamplers(
        data.version->variantData[variantId], data.version->variants[variantId], m_ImmutableSamplers);

    if (!shader.IsValid()) {
        std::atomic_ref<std::uint8_t>(data.version->groupLoadedFromCache[data.group])
            .store(false, std::memory_order_relaxed);
        CompileVariant(variant, data);
    } else {
        data.version->variants[variantId] = shader;
    }
}

bool ShaderRd::LoadFromCache(Version *version, int group) {
    const std::string apiSafeName = ToLower(ValidateFilename(m_Device.GetDeviceApiName()));
    std::unique_ptr<std::ifstream> f;
    if (m_ShaderCacheUserDirValid) {
        f = OpenForRead(GetCacheFilePath(version, group, apiSafeName, true));
    }

    if (f == nullptr && m_ShaderCacheResDirValid) {
        f = OpenForRead(GetCacheFilePath(version, group, apiSafeName, false));
    }

    if (f == nullptr) {
        const std::string sha1 = VersionGetSha1(version);
        RUNIC_LOG_DEBUG("RUNIC: {}: Shader cache miss for {}", kErrorArea,
                        PathJoin(PathJoin(m_Name, m_GroupSha256[group]), sha1));
        return false;
    }

    char header[kShaderFileHeaderSize + 1] = {};
    GetBuffer(*f, reinterpret_cast<std::uint8_t *>(header), kShaderFileHeaderSize);
    RUNIC_ERR_FAIL_COND_V(std::string_view(header) != kShaderFileHeader, false);

    const std::uint32_t fileVersion = Get32(*f);
    if (fileVersion != kCacheFileVersion) {
        return false; // wrong version
    }

    const std::uint32_t variantCount = Get32(*f);

    RUNIC_ERR_FAIL_COND_V(variantCount != static_cast<std::uint32_t>(m_GroupToVariantMap.at(group).size()),
                          false); // should not happen but check

    for (std::uint32_t i = 0; i < variantCount; i++) {
        const int variantId = m_GroupToVariantMap.at(group)[i];
        const std::uint32_t variantSize = Get32(*f);
        if (!m_VariantsEnabled[variantId]) {
            f->seekg(variantSize, std::ios::cur);
            continue;
        }
        if (variantSize == 0) {
            // A new variant has been requested, failing the entire load will generate it
            RUNIC_LOG_DEBUG("RUNIC: {}: Shader cache miss for {} due to missing variant {}", kErrorArea,
                            PathJoin(PathJoin(m_Name, m_GroupSha256[group]), VersionGetSha1(version)), variantId);
            return false;
        }
        std::vector<std::uint8_t> variantBytes;
        variantBytes.resize(variantSize);

        const std::uint64_t br = GetBuffer(*f, variantBytes.data(), variantSize);

        RUNIC_ERR_FAIL_COND_V(br != variantSize, false);

        version->variantData[variantId] = variantBytes;
    }

    CompileData compileData;
    compileData.version = version;
    compileData.group = group;

    // Set before spawning the group task. If a cached shader fails to load, this will be set to `false`, allowing the
    // recompiled shader to be resaved to the cache.
    version->groupLoadedFromCache[group] = true;

    version->groupCompilationTasks[group] =
        AddTemplateGroupTask(&ShaderRd::LoadVariantFromCache, compileData, variantCount);

    return true;
}

void ShaderRd::SaveToCache(Version *version, int group) {
    RUNIC_ERR_FAIL_COND(!m_ShaderCacheUserDirValid);
    const std::string apiSafeName = ToLower(ValidateFilename(m_Device.GetDeviceApiName()));
    const std::string path = GetCacheFilePath(version, group, apiSafeName, true);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    RUNIC_ERR_FAIL_COND(!f.is_open());

    const std::vector<std::uint8_t> shaderCacheBytes =
        ShaderRd::SaveShaderCacheBytes(m_GroupToVariantMap.at(group), version->variantData);
    f.write(reinterpret_cast<const char *>(shaderCacheBytes.data()),
            static_cast<std::streamsize>(shaderCacheBytes.size()));
}

void ShaderRd::AllocatePlaceholders(Version *version, int group) {
    RUNIC_ERR_FAIL_COND(version->variants.empty());

    for (const int variantId : m_GroupToVariantMap.at(group)) {
        const ShaderId shader = m_Device.ShaderCreatePlaceholder();
        {
            version->variants[variantId] = shader;
        }
    }
}

// Try to compile all variants for a given group.
// Will skip variants that are disabled.
void ShaderRd::CompileVersionStart(Version *version, int group) {
    if (!m_GroupEnabled[group]) {
        return;
    }

    version->dirty = false;

#if ENABLE_SHADER_CACHE
    if (m_ShaderCacheUserDirValid || m_ShaderCacheResDirValid) {
        if (LoadFromCache(version, group)) {
            return;
        }
    }
#endif

    CompileData compileData;
    compileData.version = version;
    compileData.group = group;

    version->groupCompilationTasks[group] = AddTemplateGroupTask(
        &ShaderRd::CompileVariant, compileData, static_cast<std::uint32_t>(m_GroupToVariantMap.at(group).size()));
    version->groupLoadedFromCache[group] = false;
}

void ShaderRd::CompileVersionEnd(Version *version, int group) {
    if (version->groupCompilationTasks.size() <= static_cast<std::size_t>(group) ||
        version->groupCompilationTasks[group] == nullptr) {
        return;
    }
    const std::shared_ptr<GroupTask> groupTask = version->groupCompilationTasks[group];
    WaitForGroupTaskCompletion(*groupTask);
    version->groupCompilationTasks[group] = nullptr;

    bool allValid = true;

    for (const int variantId : m_GroupToVariantMap.at(group)) {
        if (!m_VariantsEnabled[variantId]) {
            continue; // Disabled.
        }
        if (version->variants.at(variantId).IsNull()) {
            allValid = false;
            break;
        }
    }

    if (!allValid) {
        // Clear versions if they exist.
        for (std::size_t i = 0; i < m_VariantDefines.size(); i++) {
            if (!m_VariantsEnabled[i] || !m_GroupEnabled[m_VariantDefines[i].group]) {
                continue; // Disabled.
            }
            if (!version->variants[i].IsNull()) {
                m_Device.FreeRid(version->variants[i]);
            }
        }

        version->variants.clear();
        version->variantData.clear();
        return;
    }
#if ENABLE_SHADER_CACHE
    else if (m_ShaderCacheUserDirValid && !version->groupLoadedFromCache[group]) {
        SaveToCache(version, group);
    }
#endif

    version->valid = true;
}

void ShaderRd::CompileEnsureFinished(Version *version) {
    // Wait for compilation of existing groups if necessary.
    for (std::size_t i = 0; i < m_GroupEnabled.size(); i++) {
        CompileVersionEnd(version, static_cast<int>(i));
    }
}

void ShaderRd::VersionSet(Version *version, const std::unordered_map<std::string, std::string> &code,
                          const std::vector<std::string> &customDefines) {
    version->codeSections.clear();
    for (const auto &[key, value] : code) {
        version->codeSections[ToUpper(key)] = value;
    }

    version->customDefines.clear();
    for (const std::string &customDefine : customDefines) {
        version->customDefines.push_back(customDefine);
    }

    version->dirty = true;
    if (version->initializeNeeded) {
        InitializeVersion(version);
        for (std::size_t i = 0; i < m_GroupEnabled.size(); i++) {
            if (!m_GroupEnabled[i]) {
                AllocatePlaceholders(version, static_cast<int>(i));
                continue;
            }
            CompileVersionStart(version, static_cast<int>(i));
        }
        version->initializeNeeded = false;
    }
}

void ShaderRd::VersionSetCode(Core::Rid versionId, const std::unordered_map<std::string, std::string> &code,
                              const std::string &uniforms, const std::string &vertexGlobals,
                              const std::string &fragmentGlobals, const std::vector<std::string> &customDefines) {
    RUNIC_ERR_FAIL_COND(m_PipelineType != PipelineType::Rasterization);

    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL(version);

    std::lock_guard lock(*version->mutex);

    CompileEnsureFinished(version);

    version->vertexGlobals = vertexGlobals;
    version->fragmentGlobals = fragmentGlobals;
    version->uniforms = uniforms;

    VersionSet(version, code, customDefines);
}

void ShaderRd::VersionSetComputeCode(Core::Rid versionId, const std::unordered_map<std::string, std::string> &code,
                                     const std::string &uniforms, const std::string &computeGlobals,
                                     const std::vector<std::string> &customDefines) {
    RUNIC_ERR_FAIL_COND(m_PipelineType != PipelineType::Compute);

    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL(version);

    std::lock_guard lock(*version->mutex);

    CompileEnsureFinished(version);

    version->computeGlobals = computeGlobals;
    version->uniforms = uniforms;

    VersionSet(version, code, customDefines);
}

// Godot's own takes neither the version's lock nor waits for its compiles, as the two others do (P34): kept.
void ShaderRd::VersionSetRaytracingCode(Core::Rid versionId, const std::unordered_map<std::string, std::string> &code,
                                        const std::string &uniforms, const std::string &raygenGlobals,
                                        const std::string &anyHitGlobals, const std::string &closestHitGlobals,
                                        const std::string &missGlobals, const std::string &intersectionGlobals,
                                        const std::vector<std::string> &customDefines) {
    RUNIC_ERR_FAIL_COND(m_PipelineType != PipelineType::Raytracing);

    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL(version);

    version->raygenGlobals = raygenGlobals;
    version->anyHitGlobals = anyHitGlobals;
    version->closestHitGlobals = closestHitGlobals;
    version->missGlobals = missGlobals;
    version->intersectionGlobals = intersectionGlobals;
    version->uniforms = uniforms;

    VersionSet(version, code, customDefines);
}

ShaderId ShaderRd::VersionGetShader(Core::Rid versionId, int variant) {
    RUNIC_ERR_FAIL_INDEX_V(variant, m_VariantDefines.size(), ShaderId());
    RUNIC_ERR_FAIL_COND_V(!m_VariantsEnabled[variant], ShaderId());

    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL_V(version, ShaderId());

    std::lock_guard lock(*version->mutex);

    if (version->dirty) {
        InitializeVersion(version);
        for (std::size_t i = 0; i < m_GroupEnabled.size(); i++) {
            if (!m_GroupEnabled[i]) {
                AllocatePlaceholders(version, static_cast<int>(i));
                continue;
            }
            CompileVersionStart(version, static_cast<int>(i));
        }
    }

    const std::uint32_t group = m_VariantToGroup[variant];
    if (version->groupCompilationTasks[group] != nullptr) {
        CompileVersionEnd(version, static_cast<int>(group));
    }

    if (!version->valid) {
        return ShaderId();
    }

    return version->variants[variant];
}

bool ShaderRd::VersionIsValid(Core::Rid versionId) {
    Version *version = m_VersionOwner.GetOrNull(versionId);
    RUNIC_ERR_FAIL_NULL_V(version, false);

    std::lock_guard lock(*version->mutex);

    if (version->dirty) {
        InitializeVersion(version);
        for (std::size_t i = 0; i < m_GroupEnabled.size(); i++) {
            if (!m_GroupEnabled[i]) {
                AllocatePlaceholders(version, static_cast<int>(i));
                continue;
            }
            CompileVersionStart(version, static_cast<int>(i));
        }
    }

    CompileEnsureFinished(version);

    return version->valid;
}

bool ShaderRd::VersionFree(Core::Rid versionId) {
    if (m_VersionOwner.Owns(versionId)) {
        {
            std::lock_guard lock(m_VersionsMutex);
            m_VersionMutexes.erase(versionId);
        }

        Version *version = m_VersionOwner.GetOrNull(versionId);
        if (version->embedded) {
            std::lock_guard lock(s_ShaderVersionsEmbeddedSetMutex);
            s_ShaderVersionsEmbeddedSet.erase({this, versionId});
        }

        // Godot reads version->mutex after freeing the version (its pool keeps the memory); the pointer is read first
        // here, which unlocks and deletes the same mutex.
        std::recursive_mutex *mutex = version->mutex;
        mutex->lock();
        ClearVersion(version);
        m_VersionOwner.Free(versionId);
        mutex->unlock();
        delete mutex;
    } else {
        return false;
    }

    return true;
}

void ShaderRd::SetVariantEnabled(int variant, bool enabled) {
    RUNIC_ERR_FAIL_COND(m_VersionOwner.GetRidCount() > 0); // versions exist
    RUNIC_ERR_FAIL_INDEX(variant, m_VariantsEnabled.size());
    m_VariantsEnabled[variant] = enabled;
}

bool ShaderRd::IsVariantEnabled(int variant) const {
    RUNIC_ERR_FAIL_INDEX_V(variant, m_VariantsEnabled.size(), false);
    return m_VariantsEnabled[variant];
}

std::int64_t ShaderRd::GetVariantCount() const { return static_cast<std::int64_t>(m_VariantsEnabled.size()); }

int ShaderRd::GetVariantToGroup(int variant) const { return static_cast<int>(m_VariantToGroup[variant]); }

void ShaderRd::EnableGroup(int group) {
    RUNIC_ERR_FAIL_INDEX(group, m_GroupEnabled.size());

    if (m_GroupEnabled[group]) {
        // Group already enabled, do nothing.
        return;
    }

    m_GroupEnabled[group] = true;

    // Compile all versions again to include the new group.
    for (const Core::Rid &versionRid : m_VersionOwner.GetOwnedList()) {
        Version *version = m_VersionOwner.GetOrNull(versionRid);
        version->mutex->lock();
        CompileVersionStart(version, group);
        version->mutex->unlock();
    }
}

bool ShaderRd::IsGroupEnabled(int group) const { return m_GroupEnabled[group]; }

std::int64_t ShaderRd::GetGroupCount() const { return static_cast<std::int64_t>(m_GroupEnabled.size()); }

const std::vector<int> &ShaderRd::GetGroupToVariants(int group) const { return m_GroupToVariantMap.at(group); }

const std::string &ShaderRd::GetName() const { return m_Name; }

const std::vector<std::uint64_t> &ShaderRd::GetDynamicBuffers() const { return m_DynamicBuffers; }

bool ShaderRd::s_ShaderCacheCleanupOnStart = false;

ShaderRd::ShaderRd(RenderDevice &device) : m_Device(device), m_WorkerPool(device.GetRenderingDevice().GetWorkerPool()) {
    // Do not feel forced to use this, in most cases it makes little to no difference.
    bool use32Threads = false;
    if (m_Device.GetDeviceVendorName() == kNvidiaVendorName) {
        use32Threads = true;
    }
    std::string_view baseComputeDefineText;
    if (use32Threads) {
        baseComputeDefineText = kComputeDefines32Threads;
    } else {
        baseComputeDefineText = kComputeDefines64Threads;
    }

    m_BaseComputeDefines = baseComputeDefineText;
}

void ShaderRd::Initialize(const std::vector<std::string> &variantDefines, const std::string &generalDefines,
                          const std::vector<PipelineImmutableSampler> &immutableSamplers,
                          const std::vector<std::uint64_t> &dynamicBuffers) {
    RUNIC_ERR_FAIL_COND(!m_VariantDefines.empty());
    RUNIC_ERR_FAIL_COND(variantDefines.empty());

    m_GeneralDefines = generalDefines;
    m_ImmutableSamplers = immutableSamplers;
    m_DynamicBuffers = dynamicBuffers;

    // When initialized this way, there is just one group and its always enabled.
    m_GroupToVariantMap.insert({kOnlyGroup, std::vector<int>{}});
    m_GroupEnabled.push_back(kGroupEnabled);

    for (std::size_t i = 0; i < variantDefines.size(); i++) {
        m_VariantDefines.push_back(VariantDefine(kOnlyGroup, variantDefines[i], kVariantEnabled));
        m_VariantsEnabled.push_back(kVariantEnabled);
        m_VariantToGroup.push_back(kOnlyGroup);
        m_GroupToVariantMap[kOnlyGroup].push_back(static_cast<int>(i));
    }

    if (!s_ShaderCacheUserDir.empty() || !s_ShaderCacheResDir.empty()) {
        m_GroupSha256.resize(1);
        InitializeCache();
    }
}

void ShaderRd::InitializeCache() {
    m_ShaderCacheUserDirValid = !s_ShaderCacheUserDir.empty();
    m_ShaderCacheResDirValid = !s_ShaderCacheResDir.empty();
    if (!m_ShaderCacheUserDirValid) {
        return;
    }

    for (const auto &[groupId, variants] : m_GroupToVariantMap) {
        std::string hashBuild;

        hashBuild += kBaseHashLabel;
        hashBuild += m_BaseSha256;
        hashBuild += kGeneralDefinesLabel;
        hashBuild += m_GeneralDefines;
        hashBuild += kGroupIdLabel;
        hashBuild += std::to_string(groupId);
        for (const int variant : variants) {
            hashBuild += std::format(kVariantDefinesLabelFormat, variant);
            hashBuild += m_VariantDefines[variant].text;
        }

        for (const std::uint64_t dynBuffer : m_DynamicBuffers) {
            hashBuild += kDynamicBufferLabel;
            hashBuild += std::to_string(dynBuffer);
        }

        m_GroupSha256[groupId] = Core::Sha256Text(hashBuild);

        if (!s_ShaderCacheUserDir.empty()) {
            // Validate if it's possible to write to all the directories required by in the user directory.
            const std::filesystem::path userDir(s_ShaderCacheUserDir);
            std::error_code error;
            if (!std::filesystem::is_directory(userDir, error)) {
                m_ShaderCacheUserDirValid = false;
                RUNIC_ERR_FAIL_MSG(std::format("Unable to open shader cache directory at {}.", s_ShaderCacheUserDir));
            }

            if (!ChangeOrMakeDir(userDir / m_Name)) {
                m_ShaderCacheUserDirValid = false;
                RUNIC_ERR_FAIL_MSG(
                    std::format("Unable to create shader cache directory {} at {}.", m_Name, s_ShaderCacheUserDir));
            }

            if (!ChangeOrMakeDir(userDir / m_Name / m_GroupSha256[groupId])) {
                m_ShaderCacheUserDirValid = false;
                RUNIC_ERR_FAIL_MSG(std::format("Unable to create shader cache directory {}/{} at {}.", m_Name,
                                               m_GroupSha256[groupId], s_ShaderCacheUserDir));
            }
        }

        RUNIC_LOG_DEBUG("RUNIC: {}: Shader '{}' (group {}) SHA256: {}", kErrorArea, m_Name, groupId,
                        m_GroupSha256[groupId]);
    }
}

// Same as above, but allows specifying shader compilation groups.
void ShaderRd::Initialize(const std::vector<VariantDefine> &variantDefines, const std::string &generalDefines,
                          const std::vector<PipelineImmutableSampler> &immutableSamplers,
                          const std::vector<std::uint64_t> &dynamicBuffers) {
    RUNIC_ERR_FAIL_COND(!m_VariantDefines.empty());
    RUNIC_ERR_FAIL_COND(variantDefines.empty());

    m_GeneralDefines = generalDefines;
    m_ImmutableSamplers = immutableSamplers;
    m_DynamicBuffers = dynamicBuffers;

    int maxGroupId = 0;

    for (std::size_t i = 0; i < variantDefines.size(); i++) {
        // Fill variant array.
        m_VariantDefines.push_back(variantDefines[i]);
        m_VariantsEnabled.push_back(kVariantEnabled);
        m_VariantToGroup.push_back(static_cast<std::uint32_t>(variantDefines[i].group));

        // Map variant array index to group id, so we can iterate over groups later.
        if (!m_GroupToVariantMap.contains(variantDefines[i].group)) {
            m_GroupToVariantMap.insert({variantDefines[i].group, std::vector<int>{}});
        }
        m_GroupToVariantMap[variantDefines[i].group].push_back(static_cast<int>(i));

        // Track max size.
        if (variantDefines[i].group > maxGroupId) {
            maxGroupId = variantDefines[i].group;
        }
    }

    // Set all to groups to false, then enable those that should be default.
    m_GroupEnabled.assign(maxGroupId + 1, false);
    for (const VariantDefine &variantDefine : variantDefines) {
        if (variantDefine.defaultEnabled) {
            m_GroupEnabled[variantDefine.group] = true;
        }
    }

    if (!s_ShaderCacheUserDir.empty()) {
        m_GroupSha256.resize(maxGroupId + 1);
        InitializeCache();
    }
}

void ShaderRd::ShadersEmbeddedSetLock() { s_ShaderVersionsEmbeddedSetMutex.lock(); }

const ShaderRd::ShaderVersionPairSet &ShaderRd::ShadersEmbeddedSetGet() { return s_ShaderVersionsEmbeddedSet; }

void ShaderRd::ShadersEmbeddedSetUnlock() { s_ShaderVersionsEmbeddedSetMutex.unlock(); }

void ShaderRd::SetShaderCacheUserDir(const std::string &dir) { s_ShaderCacheUserDir = dir; }

const std::string &ShaderRd::GetShaderCacheUserDir() { return s_ShaderCacheUserDir; }

void ShaderRd::SetShaderCacheResDir(const std::string &dir) { s_ShaderCacheResDir = dir; }

const std::string &ShaderRd::GetShaderCacheResDir() { return s_ShaderCacheResDir; }

void ShaderRd::SetShaderCacheSaveCompressed(bool enable) { s_ShaderCacheSaveCompressed = enable; }

void ShaderRd::SetShaderCacheSaveCompressedZstd(bool enable) { s_ShaderCacheSaveCompressedZstd = enable; }

void ShaderRd::SetShaderCacheSaveDebug(bool enable) { s_ShaderCacheSaveDebug = enable; }

std::vector<ShaderStageSpirvData> ShaderRd::CompileStages(RenderDevice &device,
                                                          const std::vector<std::string> &stageSources,
                                                          const std::vector<std::uint64_t> &dynamicBuffers) {
    ShaderStageSpirvData stage;
    std::vector<ShaderStageSpirvData> stages;
    std::string error;
    ShaderStage compilationFailedStage = ShaderStage(kShaderStageCount);
    bool compilationFailed = false;
    for (std::size_t i = 0; i < stageSources.size() && !compilationFailed; i++) {
        if (stageSources[i].empty()) {
            continue;
        }

        stage.spirv =
            device.ShaderCompileSpirvFromSource(ShaderStage(i), stageSources[i], ShaderLanguage::Glsl, &error);
        stage.dynamicBuffers = dynamicBuffers;
        stage.shaderStage = ShaderStage(i);
        if (!stage.spirv.empty()) {
            stages.push_back(stage);

        } else {
            compilationFailedStage = ShaderStage(i);
            compilationFailed = true;
        }
    }

    if (compilationFailed) {
        constexpr std::string_view kComputeName = "Compute ";
        constexpr std::string_view kVertexName = "Vertex";
        constexpr std::string_view kFragmentName = "Fragment";
        RUNIC_ERR_PRINT(
            std::format("Error compiling {} shader.", compilationFailedStage == ShaderStage::Compute  ? kComputeName
                                                      : compilationFailedStage == ShaderStage::Vertex ? kVertexName
                                                                                                      : kFragmentName));
        RUNIC_ERR_PRINT(error);

        RUNIC_ERR_PRINT("code:\n" + GetWithCodeLines(stageSources[static_cast<std::size_t>(compilationFailedStage)]));

        return std::vector<ShaderStageSpirvData>();
    } else {
        return stages;
    }
}

std::vector<std::uint8_t> ShaderRd::SaveShaderCacheBytes(const std::vector<int> &variants,
                                                         const std::vector<std::vector<std::uint8_t>> &variantData) {
    const std::uint32_t variantCount = static_cast<std::uint32_t>(variants.size());
    std::vector<std::uint8_t> bytes;
    std::int64_t totalSize = 0;
    totalSize += kShaderFileHeaderSize + sizeof(std::uint32_t) * 2;
    for (std::uint32_t i = 0; i < variantCount; i++) {
        totalSize += sizeof(std::uint32_t) + variantData[variants[i]].size();
    }

    bytes.resize(totalSize);

    std::uint8_t *bytesPtr = bytes.data();
    std::memcpy(bytesPtr, kShaderFileHeader, kShaderFileHeaderSize);
    bytesPtr += kShaderFileHeaderSize;

    std::memcpy(bytesPtr, &kCacheFileVersion, sizeof(std::uint32_t));
    bytesPtr += sizeof(std::uint32_t);

    std::memcpy(bytesPtr, &variantCount, sizeof(std::uint32_t));
    bytesPtr += sizeof(std::uint32_t);

    for (std::uint32_t i = 0; i < variantCount; i++) {
        const int variantId = variants[i];
        const std::uint32_t variantSize = static_cast<std::uint32_t>(variantData[variantId].size());
        std::memcpy(bytesPtr, &variantSize, sizeof(std::uint32_t));
        bytesPtr += sizeof(std::uint32_t);

        if (variantSize != 0) {
            std::memcpy(bytesPtr, variantData[variantId].data(), variantData[variantId].size());
        }
        bytesPtr += variantData[variantId].size();
    }

    RUNIC_ASSERT((bytes.data() + bytes.size()) == bytesPtr);
    return bytes;
}

std::string ShaderRd::s_ShaderCacheUserDir;
std::string ShaderRd::s_ShaderCacheResDir;
bool ShaderRd::s_ShaderCacheSaveCompressed = true;
bool ShaderRd::s_ShaderCacheSaveCompressedZstd = true;
bool ShaderRd::s_ShaderCacheSaveDebug = true;

ShaderRd::~ShaderRd() {
    const std::vector<Core::Rid> remaining = m_VersionOwner.GetOwnedList();
    if (!remaining.empty()) {
        RUNIC_ERR_PRINT(std::format("{} shaders of type {} were never freed", remaining.size(), m_Name));
        for (const Core::Rid &versionRid : remaining) {
            VersionFree(versionRid);
        }
    }
}

GeneratedShaderRd::GeneratedShaderRd(RenderDevice &device, const RdShaderCode &code) : ShaderRd(device) {
    const auto stage = [&](StageType stageType) {
        return code.stages[stageType] ? code.stages[stageType]->c_str() : nullptr;
    };
    if (code.raytracing) {
        SetupRaytracing(stage(STAGE_TYPE_RAYGEN), stage(STAGE_TYPE_ANY_HIT), stage(STAGE_TYPE_CLOSEST_HIT),
                        stage(STAGE_TYPE_MISS), stage(STAGE_TYPE_INTERSECTION), code.className.c_str());
    } else {
        Setup(stage(STAGE_TYPE_VERTEX), stage(STAGE_TYPE_FRAGMENT), stage(STAGE_TYPE_COMPUTE), code.className.c_str());
    }
}

} // namespace Runic::Renderer::Detail

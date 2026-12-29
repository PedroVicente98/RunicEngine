#pragma once

/**************************************************************************/
/*  shader_rd.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/shader_rd.h, servers/rendering/rendering_server_types.h (ShaderNativeSourceCode); rewritten in Runic types.

// Godot's ShaderRD whole (REN-6 checkpoint 1, step 4): a GLSL template's variants (each a define, in groups that
// compile together and that a program enables when it needs them) and its versions (the code a material or an effect
// puts into the template's markers). A version compiles every variant of its enabled groups on the device's worker
// pool (Godot's WorkerThreadPool; none: on the calling thread), into shaders it owns; a disabled group gets
// placeholders a later enable_group fills. With a cache folder set, each group's binaries are kept on disk in
// Godot's files (GDSC, version 4), named by the SHA-256 of the template and the group and the SHA-1 of the version's
// code (Core's CryptoCore, D79). The template half that needs no device is Shaders/ShaderTemplate.hpp, which the bake
// tool shares.
//
// In Runic types: RD::get_singleton() is the device the constructor takes; Godot's OS and Engine values come from its
// spec (D58); WorkerThreadPool's group tasks are jobs of Core's WorkerPool, one per worker, each taking the next
// variant as Godot's do; FileAccess and DirAccess are the standard library's files. Godot's statics stay statics:
// the cache folders and settings every ShaderRD reads, and the set of embedded versions (one process, as Godot's).
// Godot's _decompress_code is not taken: the Renderer embeds its .glsl files uncompressed (D82).

#include "RenderDevice.hpp"
#include "RidOwner.hpp"
#include "Shaders/ShaderTemplate.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Runic::Core {
class WorkerPool;
}

namespace Runic::Renderer::Detail {

// Godot's RenderingServerTypes::ShaderNativeSourceCode: each variant's stages as GLSL text.
struct ShaderNativeSourceCode {
    struct Version {
        struct Stage {
            std::string name;
            std::string code;
        };
        std::vector<Stage> stages;
    };
    std::vector<Version> versions;
};

class ShaderRd {
  public:
    struct VariantDefine {
        int group = 0;
        std::string text;
        bool defaultEnabled = true;
        VariantDefine() {}
        VariantDefine(int group, const std::string &text, bool defaultEnabled)
            : group(group), text(text), defaultEnabled(defaultEnabled) {}
    };

    using ShaderVersionPair = std::pair<ShaderRd *, Core::Rid>;
    using ShaderVersionPairSet = std::set<ShaderVersionPair>;

  private:
    // versions
    std::string m_GeneralDefines;
    std::vector<VariantDefine> m_VariantDefines;
    std::vector<bool> m_VariantsEnabled;
    std::vector<std::uint32_t> m_VariantToGroup;
    std::map<int, std::vector<int>> m_GroupToVariantMap;
    std::vector<bool> m_GroupEnabled;

    std::vector<PipelineImmutableSampler> m_ImmutableSamplers;
    std::vector<std::uint64_t> m_DynamicBuffers;

    // A group's compile or cache load running on the worker pool (Godot's WorkerThreadPool::GroupID).
    struct GroupTask;

    // The code fields _build_variant_code reads are ShaderTemplate's VersionCode.
    struct Version : VersionCode {
        std::recursive_mutex *mutex = nullptr;
        std::vector<std::shared_ptr<GroupTask>> groupCompilationTasks; // none: Godot's 0
        // Written by the cache load's jobs (through std::atomic_ref: several may write at once).
        std::vector<std::uint8_t> groupLoadedFromCache;

        std::vector<std::vector<std::uint8_t>> variantData;
        std::vector<ShaderId> variants;

        bool valid = false;
        bool dirty = false;
        bool initializeNeeded = false;
        bool embedded = false;
    };

    struct CompileData {
        Version *version = nullptr;
        int group = 0;
    };

    // Vector will have the size of SHADER_STAGE_MAX and unused stages will have empty strings.
    void CompileVariant(std::uint32_t variant, CompileData data);

    void InitializeVersion(Version *version);
    void ClearVersion(Version *version);
    void CompileVersionStart(Version *version, int group);
    void CompileVersionEnd(Version *version, int group);
    void CompileEnsureFinished(Version *version);
    void AllocatePlaceholders(Version *version, int group);

    Core::RidOwner<Version, true> m_VersionOwner;
    std::recursive_mutex m_VersionsMutex;
    std::unordered_map<Core::Rid, std::recursive_mutex *> m_VersionMutexes;

    PipelineType m_PipelineType = PipelineType::Rasterization;

    std::string m_Name;

    std::string m_BaseComputeDefines;

    std::string m_BaseSha256;
    std::vector<std::string> m_GroupSha256;

    static inline ShaderVersionPairSet s_ShaderVersionsEmbeddedSet;
    static inline std::recursive_mutex s_ShaderVersionsEmbeddedSetMutex;

    static std::string s_ShaderCacheUserDir;
    static std::string s_ShaderCacheResDir;
    static bool s_ShaderCacheCleanupOnStart;
    static bool s_ShaderCacheSaveCompressed;
    static bool s_ShaderCacheSaveCompressedZstd;
    static bool s_ShaderCacheSaveDebug;
    bool m_ShaderCacheUserDirValid = false;
    bool m_ShaderCacheResDirValid = false;

    // Godot's stage_templates[STAGE_TYPE_MAX], with _add_stage and _build_variant_code (Shaders/ShaderTemplate.hpp).
    ShaderTemplate m_StageTemplates;

    void BuildVariantCode(std::string &builder, std::uint32_t variant, const Version *version,
                          const ShaderTemplate::StageTemplate &stageTemplate) const;
    std::vector<std::string> BuildVariantStageSources(std::uint32_t variant, CompileData data);

    void AddStage(const char *code, StageType stageType);

    std::string VersionGetSha1(Version *version) const;
    std::string GetCacheFileRelativePath(Version *version, int group, const std::string &apiName);
    std::string GetCacheFilePath(Version *version, int group, const std::string &apiName, bool userDir);
    void LoadVariantFromCache(std::uint32_t variant, CompileData data);
    bool LoadFromCache(Version *version, int group);
    void SaveToCache(Version *version, int group);
    void InitializeCache();
    void VersionSet(Version *version, const std::unordered_map<std::string, std::string> &code,
                    const std::vector<std::string> &customDefines);

    // Godot's WorkerThreadPool::add_template_group_task (as many jobs as the pool has workers, each running method on
    // the next element until none is left) and wait_for_group_task_completion, on the device's pool.
    std::shared_ptr<GroupTask> AddTemplateGroupTask(void (ShaderRd::*method)(std::uint32_t, CompileData),
                                                    CompileData data, std::uint32_t elements);
    void WaitForGroupTaskCompletion(GroupTask &task);
    static void RunGroupTask(void *user, std::uint32_t worker);

    RenderDevice &m_Device;
    Core::WorkerPool *m_WorkerPool = nullptr;

  protected:
    // Godot's RD::get_singleton() is device, which must outlive this.
    explicit ShaderRd(RenderDevice &device);
    void Setup(const char *vertexCode, const char *fragmentCode, const char *computeCode, const char *name);
    void SetupRaytracing(const char *raygenCode, const char *anyHitCode, const char *closestHitCode,
                         const char *missCode, const char *intersectionCode, const char *name);

  public:
    ShaderRd(const ShaderRd &) = delete;
    ShaderRd &operator=(const ShaderRd &) = delete;

    Core::Rid VersionCreate(bool embedded = true);

    void VersionSetCode(Core::Rid version, const std::unordered_map<std::string, std::string> &code,
                        const std::string &uniforms, const std::string &vertexGlobals,
                        const std::string &fragmentGlobals, const std::vector<std::string> &customDefines);
    void VersionSetComputeCode(Core::Rid version, const std::unordered_map<std::string, std::string> &code,
                               const std::string &uniforms, const std::string &computeGlobals,
                               const std::vector<std::string> &customDefines);
    void VersionSetRaytracingCode(Core::Rid version, const std::unordered_map<std::string, std::string> &code,
                                  const std::string &uniforms, const std::string &raygenGlobals,
                                  const std::string &anyHitGlobals, const std::string &closestHitGlobals,
                                  const std::string &missGlobals, const std::string &intersectionGlobals,
                                  const std::vector<std::string> &customDefines);

    ShaderId VersionGetShader(Core::Rid version, int variant);

    bool VersionIsValid(Core::Rid version);

    bool VersionFree(Core::Rid version);

    // Enable/disable variants for things that you know won't be used at engine initialization time .
    void SetVariantEnabled(int variant, bool enabled);
    bool IsVariantEnabled(int variant) const;
    std::int64_t GetVariantCount() const;
    int GetVariantToGroup(int variant) const;

    // Enable/disable groups for things that might be enabled at run time.
    void EnableGroup(int group);
    bool IsGroupEnabled(int group) const;
    std::int64_t GetGroupCount() const;
    const std::vector<int> &GetGroupToVariants(int group) const;

    const std::string &GetName() const;

    const std::vector<std::uint64_t> &GetDynamicBuffers() const;

    static void ShadersEmbeddedSetLock();
    static const ShaderVersionPairSet &ShadersEmbeddedSetGet();
    static void ShadersEmbeddedSetUnlock();

    static void SetShaderCacheUserDir(const std::string &dir);
    static const std::string &GetShaderCacheUserDir();
    static void SetShaderCacheResDir(const std::string &dir);
    static const std::string &GetShaderCacheResDir();
    static void SetShaderCacheSaveCompressed(bool enable);
    static void SetShaderCacheSaveCompressedZstd(bool enable);
    static void SetShaderCacheSaveDebug(bool enable);

    // Godot's static compile_stages, on device.
    static std::vector<ShaderStageSpirvData> CompileStages(RenderDevice &device,
                                                           const std::vector<std::string> &stageSources,
                                                           const std::vector<std::uint64_t> &dynamicBuffers);
    static std::vector<std::uint8_t> SaveShaderCacheBytes(const std::vector<int> &variants,
                                                          const std::vector<std::vector<std::uint8_t>> &variantData);

    std::vector<std::string> VersionBuildVariantStageSources(Core::Rid version, int variant);
    ShaderNativeSourceCode VersionGetNativeSourceCode(Core::Rid version);
    std::string VersionGetCacheFileRelativePath(Core::Rid version, int group, const std::string &apiName);

    struct DynamicBuffer {
        static std::uint64_t Encode(std::uint32_t setId, std::uint32_t binding) {
            constexpr std::uint64_t kSetShift = 32;
            return std::uint64_t(setId) << kSetShift | std::uint64_t(binding);
        }
    };

    // Dynamic Buffers specifies Which buffers will be persistent/dynamic when used.
    // See DynamicBuffer::encode. We need this argument because SPIR-V does not distinguish between a
    // uniform buffer and a dynamic uniform buffer. At shader level they're the same thing, but the PSO
    // is created slightly differently and they're bound differently.
    // On D3D12 the Root Layout is also different.
    void Initialize(const std::vector<std::string> &variantDefines, const std::string &generalDefines = {},
                    const std::vector<PipelineImmutableSampler> &immutableSamplers = {},
                    const std::vector<std::uint64_t> &dynamicBuffers = {});
    void Initialize(const std::vector<VariantDefine> &variantDefines, const std::string &generalDefines = {},
                    const std::vector<PipelineImmutableSampler> &immutableSamplers = {},
                    const std::vector<std::uint64_t> &dynamicBuffers = {});

    virtual ~ShaderRd();
};

// What glsl_builders.py generates for a .glsl file: a ShaderRD whose constructor calls setup or setup_raytracing with
// the file's code, under the class name build_rd_header gives it (the cache's folder). Runic builds the code from the
// file when the program runs (Shaders/ShaderTemplate.hpp's BuildRdShaderCode).
class GeneratedShaderRd : public ShaderRd {
  public:
    GeneratedShaderRd(RenderDevice &device, const RdShaderCode &code);
};

} // namespace Runic::Renderer::Detail

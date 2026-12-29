#pragma once

/**************************************************************************/
/*  pipeline_hash_map_rd.h                                                */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/pipeline_hash_map_rd.h; rewritten in Runic types.
// Godot's PipelineHashMapRD whole (REN-6 checkpoint 1, step 6, part 1; checkpoint 7's file, brought forward with the
// scene shader built on it, D121): one shader's pipelines by their key's hash, each made once by the creation object's
// creation function, ahead of time in the background or when it is first asked for, with a count of compilations per
// source. Godot's WorkerThreadPool tasks are jobs of the device's worker pool (Core's WorkerPool, as ShaderRD's);
// without a pool a compilation runs on the calling thread. A task owns its job group, so a finished task is waited for
// before it is freed (Godot drops the task id; P68).

#include "Assert.hpp"
#include "Device/RenderingDevice.hpp"
#include "Log.hpp"
#include "RenderingServerEnums.hpp"
#include "WorkerPool.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

// Godot's PRINT_PIPELINE_COMPILATION_KEYS: prints each pipeline compiled with its key's hash and source.
inline constexpr bool kPrintPipelineCompilationKeys = false;

template <typename Key, typename CreationClass, typename CreationFunction> class PipelineHashMapRd {
  private:
    // Godot's WorkerThreadPool task: the creation function on one key, run as one job.
    struct CompilationTask {
        CreationClass *creationObject = nullptr;
        CreationFunction creationFunction = nullptr;
        Key key;
        Core::JobGroup group;
    };

    static void RunCompilationTask(void *user, Core::WorkerIndex) {
        CompilationTask *task = static_cast<CompilationTask *>(user);
        (task->creationObject->*task->creationFunction)(task->key);
    }

    RenderingDevice &m_Device;
    CreationClass *m_CreationObject = nullptr;
    CreationFunction m_CreationFunction = nullptr;
    std::recursive_mutex *m_CompilationsMutex = nullptr;
    std::uint32_t *m_Compilations = nullptr;
    std::map<std::uint32_t, RenderPipelineId> m_HashMap;
    std::vector<std::pair<std::uint32_t, RenderPipelineId>> m_CompiledQueue;
    std::recursive_mutex m_CompiledQueueMutex;
    std::set<std::uint32_t> m_CompilationSet;
    std::unordered_map<std::uint32_t, std::shared_ptr<CompilationTask>> m_CompilationTasks;
    std::recursive_mutex m_LocalMutex;

    // Godot's wait_for_task_completion.
    void WaitForTask(CompilationTask &task) {
        if (Core::WorkerPool *pool = m_Device.GetWorkerPool(); pool != nullptr) {
            pool->Wait(task.group);
        }
    }

    bool AddNewPipelinesToMap() {
        thread_local std::vector<std::uint32_t> hashesAdded;
        hashesAdded.clear();

        {
            std::lock_guard lock(m_CompiledQueueMutex);
            for (const std::pair<std::uint32_t, RenderPipelineId> &pair : m_CompiledQueue) {
                m_HashMap[pair.first] = pair.second;
                hashesAdded.push_back(pair.first);
            }

            m_CompiledQueue.clear();
        }

        // Runic: the tasks taken out of the map are waited for (their pipelines are made, so they are returning) and
        // freed with their job groups; Godot drops their task ids, which its pool keeps until the engine exits (P68).
        thread_local std::vector<std::shared_ptr<CompilationTask>> tasksFinished;
        tasksFinished.clear();
        {
            std::lock_guard localLock(m_LocalMutex);
            for (std::uint32_t hash : hashesAdded) {
                const auto taskIt = m_CompilationTasks.find(hash);
                if (taskIt != m_CompilationTasks.end()) {
                    tasksFinished.push_back(std::move(taskIt->second));
                    m_CompilationTasks.erase(taskIt);
                }
            }
        }
        for (const std::shared_ptr<CompilationTask> &task : tasksFinished) {
            WaitForTask(*task);
        }
        tasksFinished.clear();

        return !hashesAdded.empty();
    }

    void WaitForAllPipelines() {
        thread_local std::vector<std::shared_ptr<CompilationTask>> tasksToWait;
        tasksToWait.clear();
        {
            std::lock_guard localLock(m_LocalMutex);
            for (const auto &[hash, task] : m_CompilationTasks) {
                tasksToWait.push_back(task);
            }
        }

        for (const std::shared_ptr<CompilationTask> &task : tasksToWait) {
            WaitForTask(*task);
        }
        tasksToWait.clear();
    }

  public:
    void AddCompiledPipeline(std::uint32_t hash, RenderPipelineId pipeline) {
        m_CompiledQueueMutex.lock();
        m_CompiledQueue.push_back({hash, pipeline});
        m_CompiledQueueMutex.unlock();
    }

    // Start compilation of a pipeline ahead of time in the background. Returns true if the compilation was started,
    // false if it wasn't required. Source is only used for collecting statistics.
    void CompilePipeline(const Key &key, std::uint32_t keyHash, RSE::PipelineSource source, bool highPriority) {
        RUNIC_ASSERT((m_CreationObject != nullptr) && (m_CreationFunction != nullptr) &&
                     "Creation object and function was not set before attempting to compile a pipeline.");

        std::lock_guard localLock(m_LocalMutex);
        if (m_CompilationSet.contains(keyHash)) {
            // Check if the pipeline was already submitted.
            return;
        }

        // Record the pipeline as submitted, a task can't be started for it again.
        m_CompilationSet.insert(keyHash);

        if (m_CompilationsMutex != nullptr) {
            std::lock_guard compilationsLock(*m_CompilationsMutex);
            m_Compilations[source]++;
        }

        if constexpr (kPrintPipelineCompilationKeys) {
            std::string_view sourceName = "UNKNOWN";
            switch (source) {
            case RSE::PIPELINE_SOURCE_CANVAS:
                sourceName = "CANVAS";
                break;
            case RSE::PIPELINE_SOURCE_MESH:
                sourceName = "MESH";
                break;
            case RSE::PIPELINE_SOURCE_SURFACE:
                sourceName = "SURFACE";
                break;
            case RSE::PIPELINE_SOURCE_DRAW:
                sourceName = "DRAW";
                break;
            case RSE::PIPELINE_SOURCE_SPECIALIZATION:
                sourceName = "SPECIALIZATION";
                break;
            default:
                break;
            }

            RUNIC_LOG_INFO("HASH: {} SOURCE: {}", keyHash, sourceName);
        }

        // Queue a background compilation task. Core's pool has no priorities: a high priority task (one the caller
        // waits for) is queued as any other, and the wait runs queued jobs meanwhile.
        static_cast<void>(highPriority);
        auto task = std::make_shared<CompilationTask>();
        task->creationObject = m_CreationObject;
        task->creationFunction = m_CreationFunction;
        task->key = key;
        Core::WorkerPool *pool = m_Device.GetWorkerPool();
        if (pool != nullptr) {
            pool->Submit(Core::Job{&PipelineHashMapRd::RunCompilationTask, task.get()}, task->group);
        } else {
            RunCompilationTask(task.get(), Core::kDrivingWorker);
        }
        m_CompilationTasks.insert_or_assign(keyHash, std::move(task));
    }

    void WaitForPipeline(std::uint32_t keyHash) {
        std::shared_ptr<CompilationTask> taskToWait;

        {
            std::lock_guard localLock(m_LocalMutex);
            if (!m_CompilationSet.contains(keyHash)) {
                // The pipeline was never submitted, we can't wait for it.
                return;
            }

            const auto taskIt = m_CompilationTasks.find(keyHash);
            if (taskIt != m_CompilationTasks.end()) {
                // Wait for and remove the compilation task if it exists.
                taskToWait = std::move(taskIt->second);
                m_CompilationTasks.erase(taskIt);
            }
        }

        if (taskToWait != nullptr) {
            WaitForTask(*taskToWait);
        }
    }

    // Retrieve a pipeline. It'll return an empty pipeline if it's not available yet, but it'll be guaranteed to
    // succeed if 'wait for compilation' is true and stall as necessary. Source is just an optional number to aid
    // debugging.
    RenderPipelineId GetPipeline(const Key &key, std::uint32_t keyHash, bool waitForCompilation,
                                 RSE::PipelineSource source) {
        auto e = m_HashMap.find(keyHash);

        if (e == m_HashMap.end()) {
            // Check if there's any new pipelines that need to be added and try again. This method triggers a mutex
            // lock.
            if (AddNewPipelinesToMap()) {
                e = m_HashMap.find(keyHash);
            }
        }

        if (e == m_HashMap.end()) {
            // Request compilation. The method will ignore the request if it's already being compiled.
            CompilePipeline(key, keyHash, source, waitForCompilation);

            if (waitForCompilation) {
                WaitForPipeline(keyHash);
                AddNewPipelinesToMap();

                e = m_HashMap.find(keyHash);
                if (e != m_HashMap.end()) {
                    return e->second;
                } else {
                    // Pipeline could not be compiled due to an internal error. Store an empty RID so compilation is
                    // not attempted again.
                    m_HashMap[keyHash] = RenderPipelineId();
                    return RenderPipelineId();
                }
            } else {
                return RenderPipelineId();
            }
        } else {
            return e->second;
        }
    }

    // Delete all cached pipelines. Can stall if background compilation is in progress.
    void ClearPipelines() {
        WaitForAllPipelines();
        AddNewPipelinesToMap();

        for (const auto &[hash, pipeline] : m_HashMap) {
            m_Device.FreeRid(pipeline);
        }

        m_HashMap.clear();
        m_CompilationSet.clear();
    }

    // Set the external pipeline compilations array to increase the counters on every time a pipeline is compiled.
    void SetCompilations(std::uint32_t *compilations, std::recursive_mutex *compilationsMutex) {
        m_Compilations = compilations;
        m_CompilationsMutex = compilationsMutex;
    }

    void SetCreationObjectAndFunction(CreationClass *creationObject, CreationFunction creationFunction) {
        m_CreationObject = creationObject;
        m_CreationFunction = creationFunction;
    }

    explicit PipelineHashMapRd(RenderingDevice &device) : m_Device(device) {}
    PipelineHashMapRd(const PipelineHashMapRd &) = delete;
    PipelineHashMapRd &operator=(const PipelineHashMapRd &) = delete;

    ~PipelineHashMapRd() { ClearPipelines(); }
};

} // namespace Runic::Renderer::Detail

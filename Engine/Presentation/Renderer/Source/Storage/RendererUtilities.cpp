/**************************************************************************/
/*  utilities.cpp                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/utilities.cpp; rewritten in Runic types.

#include "Storage/RendererUtilities.hpp"

#include "Device/ErrorChecks.hpp"

#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "renderer utilities";

} // namespace

void Dependency::ChangedNotify(DependencyChangedNotification notification) {
    for (const auto &[tracker, version] : m_Instances) {
        if (tracker->changedCallback) {
            tracker->changedCallback(notification, tracker);
        }
    }
}

void Dependency::DeletedNotify(const Core::Rid &rid) {
    for (const auto &[tracker, version] : m_Instances) {
        if (tracker->deletedCallback) {
            tracker->deletedCallback(rid, tracker);
        }
    }
    for (const auto &[tracker, version] : m_Instances) {
        tracker->m_Dependencies.erase(this);
    }
    m_Instances.clear();
}

Dependency::~Dependency() {
    // Godot's DEBUG_ENABLED check, in every build (D27).
    if (m_Instances.size()) {
        RUNIC_WARN_PRINT("Leaked instance dependency: Bug - did not call instance_notify_deleted when freeing.");
        for (const auto &[tracker, version] : m_Instances) {
            tracker->m_Dependencies.erase(this);
        }
    }
}

// Godot writes it in the header; its ERR_CONTINUE needs the file's error area.
void DependencyTracker::UpdateEnd() { // call after updating dependencies
    std::vector<std::pair<Dependency *, DependencyTracker *>> toCleanUp;

    for (Dependency *e : m_Dependencies) {
        Dependency *dep = e;
        const auto f = dep->m_Instances.find(this);
        RUNIC_ERR_CONTINUE(f == dep->m_Instances.end());
        if (f->second != m_InstanceVersion) {
            std::pair<Dependency *, DependencyTracker *> p;
            p.first = dep;
            p.second = f->first;
            toCleanUp.push_back(p);
        }
    }

    // Godot pops its List from the front: the same order.
    for (const std::pair<Dependency *, DependencyTracker *> &p : toCleanUp) {
        p.first->m_Instances.erase(p.second);
        m_Dependencies.erase(p.first);
    }
}

} // namespace Runic::Renderer::Detail

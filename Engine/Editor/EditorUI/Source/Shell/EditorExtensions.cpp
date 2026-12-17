// Editor extensions (EditorExtensions.hpp): a list filled before main and read when the editor's shell is made.

#include "EditorExtensions.hpp"

#include "EditorUILayer.hpp"
#include "Log.hpp"

#include <vector>

namespace Runic::EditorUI {

namespace {

// A function's static, so it exists before any other translation unit's static initializer uses it.
std::vector<EditorExtension> &Registered() {
    static std::vector<EditorExtension> extensions;
    return extensions;
}

} // namespace

bool RegisterEditorExtension(EditorExtension extension) {
    Registered().push_back(extension);
    return true;
}

std::span<const EditorExtension> EditorExtensions() { return Registered(); }

std::size_t AddEditorExtensions(EditorUILayer &shell) {
    std::size_t ran = 0;
    for (const EditorExtension &extension : Registered()) {
        if (extension.add == nullptr) {
            continue;
        }
        const std::size_t before = shell.Panels().Count();
        extension.add(shell);
        RUNIC_LOG_INFO("RUNIC: editor: extension {} added {} panel(s)", extension.name,
                       shell.Panels().Count() - before);
        ++ran;
    }
    return ran;
}

} // namespace Runic::EditorUI

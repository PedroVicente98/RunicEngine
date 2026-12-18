// Selectable text (EditorWidgets.hpp): ImGui's read-only text fields drawn without a frame, so they read as text and
// still take the mouse's selection and Ctrl+C; a right click offers "Copy all".

#include "EditorWidgets.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <cfloat>
#include <format>
#include <string>

namespace Runic::EditorUI {

namespace {

constexpr const char *kCopyAllItem = "Copy all";
constexpr const char *kContextPopupSuffix = "##copy_menu";
constexpr const char *kValueIdPrefix = "##value_";
constexpr float kNoPadding = 0.0f;
constexpr float kFillWidth = -FLT_MIN; // ImGui's "to the right edge"
constexpr float kAllRoomLeft = 0.0f;
const ImVec4 kNoFrame{0.0f, 0.0f, 0.0f, 0.0f};

// ImGui reads the text from a buffer it may not write while the field is read-only.
char *Buffer(std::string &text) { return text.data(); }

void CopyMenu(const std::string &id, std::string_view text) {
    const std::string popup = id + kContextPopupSuffix;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        ImGui::OpenPopup(popup.c_str());
    }
    if (ImGui::BeginPopup(popup.c_str())) {
        if (ImGui::MenuItem(kCopyAllItem)) {
            CopyToClipboard(text);
        }
        ImGui::EndPopup();
    }
}

} // namespace

void SelectableText(std::string_view id, std::string_view text) {
    std::string label = "##" + std::string(id);
    std::string copy(text);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, kNoFrame);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kNoPadding, kNoPadding));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, kNoPadding);
    ImGui::SetNextItemWidth(kFillWidth);
    ImGui::InputText(label.c_str(), Buffer(copy), copy.size() + 1, ImGuiInputTextFlags_ReadOnly);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    CopyMenu(label, text);
}

void SelectableValue(std::string_view label, std::string_view value) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%.*s", static_cast<int>(label.size()), label.data());
    ImGui::SameLine();
    SelectableText(kValueIdPrefix + std::string(label), value);
}

void SelectableTextBlock(std::string_view id, std::string_view text, float heightPx, bool followEnd) {
    std::string label = "##" + std::string(id);
    std::string copy(text);
    const ImVec2 size(kFillWidth, heightPx > kAllRoomLeft ? heightPx : ImGui::GetContentRegionAvail().y);
    ImGui::InputTextMultiline(label.c_str(), Buffer(copy), copy.size() + 1, size, ImGuiInputTextFlags_ReadOnly);
    CopyMenu(label, text);
    // While the user is not selecting in it, the area shows its last line. ImGui 1.92's multiline field scrolls in a
    // child window it names "<parent>/<label>_<field id>" (BeginChildEx).
    if (followEnd && !ImGui::IsItemActive()) {
        const ImGuiWindow *parent = ImGui::GetCurrentWindowRead();
        const std::string child = std::format("{}/{}_{:08X}", parent->Name, label, ImGui::GetItemID());
        if (ImGuiWindow *area = ImGui::FindWindowByName(child.c_str())) {
            ImGui::SetScrollY(area, area->ScrollMax.y);
        }
    }
}

void CopyToClipboard(std::string_view text) { ImGui::SetClipboardText(std::string(text).c_str()); }

void KeepNextWindowInside() {
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), viewport->WorkSize);
}

} // namespace Runic::EditorUI

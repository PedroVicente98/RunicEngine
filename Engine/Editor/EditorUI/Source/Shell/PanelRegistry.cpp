// The panel API (EditorPanel.hpp).

#include "EditorPanel.hpp"

#include "EditorIcons.hpp"

#include <format>

namespace Runic::EditorUI {

namespace {

constexpr char kNamespaceSeparator = ':';
constexpr std::string_view kImGuiIdSeparator = "###";
constexpr char kTitleGap = ' ';
// UTF-8: how many bytes a codepoint takes, and the marks of its lead and continuation bytes.
constexpr char32_t kOneByteLimit = 0x80;
constexpr char32_t kTwoByteLimit = 0x800;
constexpr char32_t kThreeByteLimit = 0x10000;
constexpr unsigned kTwoByteLead = 0xC0;
constexpr unsigned kThreeByteLead = 0xE0;
constexpr unsigned kFourByteLead = 0xF0;
constexpr unsigned kContinuation = 0x80;
constexpr unsigned kSixBits = 0x3F;
constexpr int kSixBitShift = 6;

// "namespace:name", each part of lowercase letters, digits and underscores.
bool IsPanelId(std::string_view id) {
    const std::size_t colon = id.find(kNamespaceSeparator);
    if (colon == std::string_view::npos || colon == 0 || colon + 1 == id.size()) {
        return false;
    }
    for (std::size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || i == colon;
        if (!allowed) {
            return false;
        }
    }
    return true;
}

void AppendUtf8(std::string &out, char32_t codepoint) {
    const auto byte = [&](unsigned value) { out.push_back(static_cast<char>(value)); };
    if (codepoint < kOneByteLimit) {
        byte(static_cast<unsigned>(codepoint));
    } else if (codepoint < kTwoByteLimit) {
        byte(kTwoByteLead | static_cast<unsigned>(codepoint >> kSixBitShift));
        byte(kContinuation | (static_cast<unsigned>(codepoint) & kSixBits));
    } else if (codepoint < kThreeByteLimit) {
        byte(kThreeByteLead | static_cast<unsigned>(codepoint >> (2 * kSixBitShift)));
        byte(kContinuation | (static_cast<unsigned>(codepoint >> kSixBitShift) & kSixBits));
        byte(kContinuation | (static_cast<unsigned>(codepoint) & kSixBits));
    } else {
        byte(kFourByteLead | static_cast<unsigned>(codepoint >> (3 * kSixBitShift)));
        byte(kContinuation | (static_cast<unsigned>(codepoint >> (2 * kSixBitShift)) & kSixBits));
        byte(kContinuation | (static_cast<unsigned>(codepoint >> kSixBitShift) & kSixBits));
        byte(kContinuation | (static_cast<unsigned>(codepoint) & kSixBits));
    }
}

} // namespace

std::string IconText(char32_t icon) {
    std::string text;
    AppendUtf8(text, icon);
    return text;
}

Core::Result<void> PanelRegistry::Add(std::unique_ptr<Panel> panel) {
    const PanelSpec &spec = panel->Spec();
    if (!IsPanelId(spec.id)) {
        return Core::Fail(std::format("panel '{}': an ID is namespace:name in lowercase", spec.id));
    }
    if (Find(spec.id) != nullptr) {
        return Core::Fail(std::format("panel '{}' is already added", spec.id));
    }
    const bool open = spec.openAtStart;
    m_Panels.push_back({std::move(panel), open});
    return {};
}

std::size_t PanelRegistry::Count() const noexcept { return m_Panels.size(); }

Panel *PanelRegistry::Find(std::string_view id) const noexcept {
    for (const Entry &entry : m_Panels) {
        if (entry.panel->Spec().id == id) {
            return entry.panel.get();
        }
    }
    return nullptr;
}

Panel &PanelRegistry::At(std::size_t index) const noexcept { return *m_Panels[index].panel; }

bool PanelRegistry::IsOpen(std::string_view id) const noexcept {
    for (const Entry &entry : m_Panels) {
        if (entry.panel->Spec().id == id) {
            return entry.open;
        }
    }
    return false;
}

void PanelRegistry::SetOpen(std::string_view id, bool open) noexcept {
    for (Entry &entry : m_Panels) {
        if (entry.panel->Spec().id == id) {
            entry.open = open;
        }
    }
}

std::string PanelRegistry::WindowName(const PanelSpec &spec) {
    std::string name;
    if (spec.icon != 0) {
        AppendUtf8(name, spec.icon);
        name.push_back(kTitleGap);
    }
    name += spec.title;
    name += kImGuiIdSeparator;
    name += spec.id;
    return name;
}

} // namespace Runic::EditorUI

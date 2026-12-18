// The Physics Panel (PhysicsPanel.hpp): the Physics Panel's model drawn with ImGui.

#include "PhysicsPanel.hpp"

#include <format>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include "EditorIcons.hpp"
#include "EditorWidgets.hpp"

namespace Runic::Inspector {

namespace {

constexpr const char *kNoPhysicsText = "The local world runs no physics.";
constexpr const char *kSummaryFormat = "{} bodies ({} awake), {} shapes, {} characters, step {}";
constexpr const char *kServerViewLabel = "See what the server sees";
constexpr const char *kOverVisualsLabel = "Over the visuals";
constexpr const char *kFacesLabel = "Faces";
constexpr const char *kPickLabel = "Pick a body in the viewport";
constexpr const char *kClickSelectsLabel = "Select with a click in the viewport";
constexpr const char *kShapeIdSuffix = "_shape";
constexpr const char *kSelectedLabelId = "selected_body";
constexpr const char *kPickingText = "Click a body in the viewport...";
constexpr const char *kBodiesHeader = "Bodies near the camera";
constexpr const char *kSelectedHeader = "Selected body";
constexpr const char *kNothingSelected = "Nothing selected: pick one in the list or the viewport.";
constexpr const char *kBodiesTable = "##engine_physics_bodies";
constexpr const char *kPropertiesTable = "##engine_physics_properties";
constexpr const char *kBodyColumn = "Body";
constexpr const char *kShapeColumn = "Shape";
constexpr const char *kMotionColumn = "Motion";
constexpr const char *kPropertyColumn = "Property";
constexpr const char *kValueColumn = "Value";
constexpr int kBodyColumns = 3;
constexpr int kPropertyColumns = 2;
// The list's height, in rows: the rest of the panel shows the selection.
constexpr float kListRows = 10.0f;
constexpr ImGuiTableFlags kTableFlags =
    ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable;

} // namespace

PhysicsPanel::PhysicsPanel(PhysicsPanelModel &model, ViewCenter center) : m_Model(model), m_Center(std::move(center)) {
    m_Spec.id = std::string(kPhysicsPanelId);
    m_Spec.title = std::string(kPhysicsPanelTitle);
    m_Spec.icon = EditorUI::kIconBox;
    m_Spec.menu = std::string(kPhysicsPanelMenu);
    m_Spec.slot = EditorUI::DockSlot::Right;
}

void PhysicsPanel::FinishPick(Physics::BodyHandle body) noexcept {
    m_Model.Select(body);
    m_Picking = false;
}

void PhysicsPanel::Draw() {
    const PhysicsSummary summary = m_Model.Summary();
    if (!summary.enabled) {
        m_Listed = 0;
        ImGui::TextUnformatted(kNoPhysicsText);
        return;
    }
    ImGui::TextUnformatted(std::format(kSummaryFormat, summary.bodies, summary.activeBodies, summary.shapes,
                                       summary.characters, summary.steps)
                               .c_str());
    ImGui::Checkbox(kServerViewLabel, &m_ServerViewOn);
    ImGui::BeginDisabled(!m_ServerViewOn);
    ImGui::SameLine();
    ImGui::Checkbox(kOverVisualsLabel, &m_ServerView.overVisuals);
    ImGui::SameLine();
    ImGui::Checkbox(kFacesLabel, &m_ServerView.faces);
    ImGui::EndDisabled();
    ImGui::Checkbox(kClickSelectsLabel, &m_ClickSelects);
    if (!m_ClickSelects) {
        ImGui::SameLine();
        if (m_Picking) {
            ImGui::TextUnformatted(kPickingText);
        } else if (ImGui::Button(kPickLabel)) {
            StartPick();
        }
    }

    const Physics::BodyHandle selected = m_Model.Selected();
    const std::vector<Physics::BodyHandle> bodies = m_Model.Bodies(m_Center ? m_Center() : Core::WorldPosition{});
    m_Listed = bodies.size();
    ImGui::SeparatorText(kBodiesHeader);
    const ImVec2 listSize(0.0f, ImGui::GetTextLineHeightWithSpacing() * kListRows);
    if (ImGui::BeginTable(kBodiesTable, kBodyColumns, kTableFlags, listSize)) {
        ImGui::TableSetupColumn(kBodyColumn);
        ImGui::TableSetupColumn(kShapeColumn);
        ImGui::TableSetupColumn(kMotionColumn);
        ImGui::TableHeadersRow();
        for (const Physics::BodyHandle body : bodies) {
            const InspectedBody inspected = m_Model.Inspect(body);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(inspected.label.c_str(), body == selected, ImGuiSelectableFlags_SpanAllColumns)) {
                m_Model.Select(body);
            }
            ImGui::TableNextColumn();
            EditorUI::SelectableText(inspected.label + kShapeIdSuffix, inspected.shape);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(inspected.motion.c_str());
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText(kSelectedHeader);
    const Physics::BodyHandle shown = m_Model.Selected();
    if (!shown.IsValid()) {
        ImGui::TextUnformatted(kNothingSelected);
        return;
    }
    const InspectedBody inspected = m_Model.Inspect(shown);
    EditorUI::SelectableText(kSelectedLabelId, inspected.label);
    if (ImGui::BeginTable(kPropertiesTable, kPropertyColumns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn(kPropertyColumn);
        ImGui::TableSetupColumn(kValueColumn);
        for (const InspectedProperty &property : inspected.properties) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(property.name.c_str());
            ImGui::TableNextColumn();
            EditorUI::SelectableText(property.name, property.value); // copied with Ctrl+C or the right-click menu
        }
        ImGui::EndTable();
    }
}

} // namespace Runic::Inspector

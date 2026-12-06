#pragma once

#include <filesystem>
#include <initializer_list>
#include <string>

#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "ThirdParty/ImGui/Code/imgui.h"

namespace EditorUI {

    // Draws a Unity-style asset drop slot displaying the current asset name, with optional Browse and Clear buttons.
    // - Returns true when an asset drop is delivered and written to outDroppedPath.
    // - outBrowseClicked: if non-null, always reset to false at start; draws browseLabel button and sets true on click.
    // - outClearClicked:  if non-null, always reset to false at start; draws "Clear" button when currentPathOrName is non-empty.
    // - ignoreKinds:      asset kinds excluded from rejection tooltips (e.g. LuaScript handled by parent Inspector window).
    inline bool DrawAssetSlot(
        const char* id,
        const std::string& currentPathOrName,
        const char* emptyLabel,
        Editor::DragDrop::AssetKind expectedKind,
        std::string& outDroppedPath,
        const char* browseLabel = nullptr,
        bool* outBrowseClicked = nullptr,
        bool* outClearClicked = nullptr,
        std::initializer_list<Editor::DragDrop::AssetKind> ignoreKinds = {}) {
        if (outBrowseClicked) {
            *outBrowseClicked = false;
        }
        if (outClearClicked) {
            *outClearClicked = false;
        }

        ImGui::PushID(id ? id : "AssetSlot");

        const bool isEmpty = currentPathOrName.empty();
        std::string displayText;
        if (isEmpty) {
            displayText = (emptyLabel && emptyLabel[0] != '\0') ? emptyLabel : "(None)";
        } else {
            const std::filesystem::path assetPath = Editor::FileOperations::PathFromUtf8(currentPathOrName);
            displayText = Editor::FileOperations::PathToUtf8(assetPath.filename());
            if (displayText.empty()) {
                displayText = currentPathOrName;
            }
        }

        const bool showBrowse = (outBrowseClicked != nullptr);
        const char* browseText = (browseLabel && browseLabel[0] != '\0') ? browseLabel : "Browse";
        const bool showClear = (outClearClicked != nullptr && !isEmpty);

        const ImGuiStyle& style = ImGui::GetStyle();
        float trailingWidth = 0.0f;
        if (showBrowse) {
            trailingWidth += style.ItemSpacing.x + ImGui::CalcTextSize(browseText).x + style.FramePadding.x * 2.0f;
        }
        if (showClear) {
            trailingWidth += style.ItemSpacing.x + ImGui::CalcTextSize("Clear").x + style.FramePadding.x * 2.0f;
        }

        float slotWidth = ImGui::GetContentRegionAvail().x - trailingWidth;
        if (slotWidth < 80.0f) {
            slotWidth = 80.0f;
        }

        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Button, style.Colors[ImGuiCol_FrameBg]);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, style.Colors[ImGuiCol_FrameBgHovered]);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, style.Colors[ImGuiCol_FrameBgActive]);
        if (isEmpty) {
            ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
        }

        const std::string buttonLabel = displayText + "###Slot";
        ImGui::Button(buttonLabel.c_str(), ImVec2(slotWidth, 0.0f));

        if (isEmpty) {
            ImGui::PopStyleColor();
        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();

        const bool dropped = Editor::DragDrop::AcceptAssetDrop(expectedKind, outDroppedPath, ignoreKinds);

        if (!isEmpty && !ImGui::GetDragDropPayload() && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", currentPathOrName.c_str());
        }

        if (showBrowse) {
            ImGui::SameLine();
            if (ImGui::Button(browseText)) {
                *outBrowseClicked = true;
            }
        }

        if (showClear) {
            ImGui::SameLine();
            if (ImGui::Button("Clear")) {
                *outClearClicked = true;
            }
        }

        ImGui::PopID();
        return dropped;
    }

} // namespace EditorUI

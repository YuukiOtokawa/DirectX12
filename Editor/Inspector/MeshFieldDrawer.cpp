#include "InspectorRegistry.h"

#include "Engine/Source/Component/Polygon/MeshField.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "ThirdParty/ImGui/Code/imgui.h"

static void DrawMeshField(EngineCore::General::Component &component) {
    auto &meshField =
        static_cast<EngineCore::General::MeshField &>(component);

    auto markSceneDirty = []() {
        if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
            sceneMgr->MarkDirty();
        }
    };

    static const EngineCore::General::MeshField* s_EditingTarget = nullptr;
    static int s_EditVertices[2] = { 10, 10 };
    static bool s_IsEditing = false;

    if (s_EditingTarget != &meshField || !s_IsEditing) {
        s_EditingTarget = &meshField;
        s_EditVertices[0] = meshField.GetNumVertexX();
        s_EditVertices[1] = meshField.GetNumVertexY();
    }

    if (ImGui::InputInt2("Vertices", s_EditVertices)) {
        s_IsEditing = true;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        s_IsEditing = false;
        if (s_EditVertices[0] >= 2 && s_EditVertices[1] >= 2 &&
            (s_EditVertices[0] != meshField.GetNumVertexX() ||
             s_EditVertices[1] != meshField.GetNumVertexY())) {
            meshField.CreateMesh(s_EditVertices[0], s_EditVertices[1]);
            markSceneDirty();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Edit and press Enter or unfocus to rebuild mesh");
    }

    ImGui::Separator();
    ImGui::Text("Chunks (Drawn / Total): %d / %d",
                meshField.GetLastDrawnChunks(),
                meshField.GetTotalChunks());

    bool enableCulling = meshField.IsFrustumCullingEnabled();
    if (ImGui::Checkbox("Frustum Culling", &enableCulling)) {
        meshField.SetFrustumCullingEnabled(enableCulling);
    }

    float minY = 0.0f;
    float maxY = 0.0f;
    if (meshField.GetChunkHeightBoundsSummary(minY, maxY)) {
        ImGui::Text("Height Bounds (%s, FieldShader: %s): [%.1f, %.1f]",
                    meshField.HasBakedHeightBounds() ? "Baked" : "Fallback",
                    meshField.GetLastUsesFieldShader() ? "Yes" : "No",
                    minY,
                    maxY);
    }

    float lodDistanceScale = meshField.GetLodDistanceScale();
    if (ImGui::DragFloat("LOD Distance Scale", &lodDistanceScale, 0.05f, 0.1f, 20.0f, "%.2f")) {
        meshField.SetLodDistanceScale(lodDistanceScale);
        markSceneDirty();
    }

    const char* forcedLodLabels[] = { "Auto", "LOD 0", "LOD 1", "LOD 2", "LOD 3" };
    int forcedLodIndex = meshField.GetForcedLod() + 1;
    if (ImGui::Combo("Force LOD", &forcedLodIndex, forcedLodLabels, IM_ARRAYSIZE(forcedLodLabels))) {
        meshField.SetForcedLod(forcedLodIndex - 1);
    }

    ImGui::Separator();
    ImGui::Text("Terrain Generation");

    EngineCore::General::FieldTerrainParams terrainParams = meshField.GetTerrainParams();
    bool terrainChanged = false;
    if (ImGui::InputInt("Seed", &terrainParams.seed)) {
        terrainChanged = true;
    }
    if (ImGui::DragFloat("Noise Scale", &terrainParams.noiseScale, 0.0001f, 0.00005f, 0.1f, "%.5f")) {
        terrainChanged = true;
    }
    if (ImGui::DragFloat("Height Scale", &terrainParams.heightScale, 10.0f, 0.0f, 10000.0f, "%.1f")) {
        terrainChanged = true;
    }
    if (ImGui::SliderInt("Octaves", &terrainParams.octaves, 1, 15)) {
        terrainChanged = true;
    }
    if (ImGui::Checkbox("Invert Height (Mountain)", &terrainParams.invertHeight)) {
        terrainChanged = true;
    }
    if (terrainChanged) {
        meshField.SetTerrainParams(terrainParams);
        markSceneDirty();
    }

    if (ImGui::Button("Randomize Seed")) {
        meshField.RandomizeTerrainSeed();
        markSceneDirty();
    }
    ImGui::SameLine();
    if (ImGui::Button("Regenerate")) {
        meshField.RegenerateTerrain();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Force GPU rebake of height/normal map with current parameters");
    }
}
REGISTER_INSPECTOR(MeshField, DrawMeshField)

#include "InspectorRegistry.h"

#include "Editor/Utility/FilePicker.h"
#include "Engine/Source/Component/Polygon/MeshField.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "ThirdParty/ImGui/Code/imgui.h"

static void DrawMeshField(EngineCore::General::Component &component) {
    auto &meshField =
        static_cast<EngineCore::General::MeshField &>(component);

    static int NumVertices[2] = {10, 10};
    if (ImGui::InputInt2("Vertices", NumVertices)) {
        meshField.CreateMesh(NumVertices[0], NumVertices[1]);
        if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
            sceneMgr->MarkDirty();
        }
    }
}
REGISTER_INSPECTOR(MeshField, DrawMeshField)

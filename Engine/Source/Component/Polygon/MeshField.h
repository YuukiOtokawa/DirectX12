#pragma once
#include "MeshFilter.h"

namespace EngineCore::General {
    class ENGINE_API MeshField : public MeshFilter {
        REGISTER_COMPONENT(MeshField)
    public:
        MeshField();
        void CreateMesh(int NumVertexX, int NumVertexY);

    };

}

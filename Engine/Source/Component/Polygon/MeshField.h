#pragma once
#include "MeshFilter.h"

namespace EngineCore::General {
    class ENGINE_API MeshField : public MeshFilter {
        REGISTER_COMPONENT(MeshField)
        int m_NumVertexX = 10;
        int m_NumVertexY = 10;
    public:
        MeshField();
        void CreateMesh(int NumVertexX, int NumVertexY);
        int GetNumVertexX() const { return m_NumVertexX; }
        int GetNumVertexY() const { return m_NumVertexY; }
    };

}

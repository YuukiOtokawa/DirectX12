#include "MeshField.h"

using namespace EngineCore::General;

MeshField::MeshField() : MeshFilter() {
    CreateMesh(10, 10);
}

void MeshField::CreateMesh(int NumVertexX, int NumVertexY) {
    if (NumVertexX < 2 || NumVertexY < 2) {
        return;
    }

    m_NumVertexX = NumVertexX;
    m_NumVertexY = NumVertexY;

    std::vector<EngineCore::Render::Types::VERTEX> vertices;
    std::vector<unsigned int> indices;

    for (int y = 0; y < NumVertexY; ++y) {
        for (int x = 0; x < NumVertexX; ++x) {
            EngineCore::Render::Types::VERTEX vertex;
            vertex.Position = { static_cast<float>(x), 0.0f, static_cast<float>(y) };
            vertex.Normal = { 0.0f, 0.0f, -1.0f };
            vertex.TexCoord = {
                static_cast<float>(x) / (NumVertexX - 1),
                static_cast<float>(y) / (NumVertexY - 1)
            };
            vertices.push_back(vertex);
        }
    }

    for (int y = 0; y < NumVertexY - 1; ++y) {
        for (int x = 0; x < NumVertexX - 1; ++x) {
            unsigned int topLeft = y * NumVertexX + x;
            unsigned int topRight = topLeft + 1;
            unsigned int bottomLeft = (y + 1) * NumVertexX + x;
            unsigned int bottomRight = bottomLeft + 1;

            indices.push_back(topLeft);
            indices.push_back(bottomLeft);
            indices.push_back(topRight);

            indices.push_back(topRight);
            indices.push_back(bottomLeft);
            indices.push_back(bottomRight);
        }
    }

    SetPrimitiveTopology(EngineCore::Render::PrimitiveTopology::TriangleList);
    SetVertexData("MeshField", vertices, indices);
    if (auto* vertexData = GetVertexData()) {
        vertexData->SetPrimitiveTopology(EngineCore::Render::PrimitiveTopology::TriangleList);
    }
}

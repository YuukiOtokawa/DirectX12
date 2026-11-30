#pragma once
#include "MeshFilter.h"

namespace EngineCore::General {
class ENGINE_API MeshWater : public MeshFilter {
    REGISTER_COMPONENT(MeshWater)
  public:
    MeshWater();
    void CreateMesh(int NumVertexX, int NumVertexY);
};

} // namespace EngineCore::General

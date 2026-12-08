#pragma once

#include <DirectXMath.h>
#include <array>
#include <cmath>

namespace EngineCore::Utility {

struct Frustum {
    // 6 planes: Left, Right, Bottom, Top, Near, Far.
    // Plane equation: nx * x + ny * y + nz * z + d >= 0 is inside the frustum.
    std::array<DirectX::XMFLOAT4, 6> Planes{};

    static Frustum ExtractFromViewProjection(const DirectX::XMMATRIX& viewProj) {
        Frustum frustum;
        // DirectXMath uses row-vector multiplication (v_clip = v_world * VP), so
        // clip components correspond to columns of VP, i.e., rows of transpose(VP).
        const DirectX::XMMATRIX m = DirectX::XMMatrixTranspose(viewProj);

        const DirectX::XMVECTOR r0 = m.r[0];
        const DirectX::XMVECTOR r1 = m.r[1];
        const DirectX::XMVECTOR r2 = m.r[2];
        const DirectX::XMVECTOR r3 = m.r[3];

        // Gribb-Hartmann extraction for DirectX NDC Z in [0, 1]
        const DirectX::XMVECTOR rawPlanes[6] = {
            DirectX::XMVectorAdd(r3, r0),      // Left:   w + x >= 0
            DirectX::XMVectorSubtract(r3, r0), // Right:  w - x >= 0
            DirectX::XMVectorAdd(r3, r1),      // Bottom: w + y >= 0
            DirectX::XMVectorSubtract(r3, r1), // Top:    w - y >= 0
            r2,                                // Near:   z >= 0
            DirectX::XMVectorSubtract(r3, r2)  // Far:    w - z >= 0
        };

        for (size_t i = 0; i < 6; ++i) {
            DirectX::XMFLOAT4 p{};
            DirectX::XMStoreFloat4(&p, rawPlanes[i]);
            const float len = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
            if (len > 1e-6f) {
                const float invLen = 1.0f / len;
                p.x *= invLen;
                p.y *= invLen;
                p.z *= invLen;
                p.w *= invLen;
            }
            frustum.Planes[i] = p;
        }
        return frustum;
    }

    bool IntersectsAABB(const DirectX::XMFLOAT3& worldMin,
                        const DirectX::XMFLOAT3& worldMax) const {
        for (const auto& p : Planes) {
            // P-vertex: AABB corner farthest along the plane's inward normal
            const float px = (p.x >= 0.0f) ? worldMax.x : worldMin.x;
            const float py = (p.y >= 0.0f) ? worldMax.y : worldMin.y;
            const float pz = (p.z >= 0.0f) ? worldMax.z : worldMin.z;
            if (p.x * px + p.y * py + p.z * pz + p.w < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

// Transform a local-space AABB into a tight world-space AABB for a row-vector world matrix.
inline void TransformAABB(const DirectX::XMFLOAT3& localMin,
                          const DirectX::XMFLOAT3& localMax,
                          const DirectX::XMMATRIX& world,
                          DirectX::XMFLOAT3& outWorldMin,
                          DirectX::XMFLOAT3& outWorldMax) {
    const DirectX::XMVECTOR vMin = DirectX::XMLoadFloat3(&localMin);
    const DirectX::XMVECTOR vMax = DirectX::XMLoadFloat3(&localMax);
    const DirectX::XMVECTOR half = DirectX::XMVectorReplicate(0.5f);
    const DirectX::XMVECTOR center =
        DirectX::XMVectorMultiply(DirectX::XMVectorAdd(vMin, vMax), half);
    const DirectX::XMVECTOR extents =
        DirectX::XMVectorMultiply(DirectX::XMVectorSubtract(vMax, vMin), half);

    const DirectX::XMVECTOR worldCenter =
        DirectX::XMVector3TransformCoord(center, world);

    // Row-vector basis rows are world.r[0..2].
    const DirectX::XMVECTOR absR0 = DirectX::XMVectorAbs(world.r[0]);
    const DirectX::XMVECTOR absR1 = DirectX::XMVectorAbs(world.r[1]);
    const DirectX::XMVECTOR absR2 = DirectX::XMVectorAbs(world.r[2]);

    const DirectX::XMVECTOR ex = DirectX::XMVectorSplatX(extents);
    const DirectX::XMVECTOR ey = DirectX::XMVectorSplatY(extents);
    const DirectX::XMVECTOR ez = DirectX::XMVectorSplatZ(extents);

    const DirectX::XMVECTOR worldExtents = DirectX::XMVectorAdd(
        DirectX::XMVectorAdd(DirectX::XMVectorMultiply(absR0, ex),
                             DirectX::XMVectorMultiply(absR1, ey)),
        DirectX::XMVectorMultiply(absR2, ez));

    DirectX::XMStoreFloat3(&outWorldMin,
                           DirectX::XMVectorSubtract(worldCenter, worldExtents));
    DirectX::XMStoreFloat3(&outWorldMax,
                           DirectX::XMVectorAdd(worldCenter, worldExtents));
}

inline float DistancePointToAABB(const DirectX::XMFLOAT3& point,
                                 const DirectX::XMFLOAT3& boxMin,
                                 const DirectX::XMFLOAT3& boxMax) {
    const float dx = (point.x < boxMin.x)   ? (boxMin.x - point.x)
                     : (point.x > boxMax.x) ? (point.x - boxMax.x)
                                            : 0.0f;
    const float dy = (point.y < boxMin.y)   ? (boxMin.y - point.y)
                     : (point.y > boxMax.y) ? (point.y - boxMax.y)
                                            : 0.0f;
    const float dz = (point.z < boxMin.z)   ? (boxMin.z - point.z)
                     : (point.z > boxMax.z) ? (point.z - boxMax.z)
                                            : 0.0f;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace EngineCore::Utility

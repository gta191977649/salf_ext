#include "Core/Vector.h"

namespace stories
{
    bool CVector::IsInsideCone(CVector axis, float minCosine) const
    {
        const float scale = GetLength() * axis.GetLength();
        return scale > 0.f && (x * axis.x + y * axis.y + z * axis.z) > minCosine * scale;
    }

    float CVector::GetAngleBetweenPoints2D(CVector other) const
    {
        // SLUS 0x3690B0 passes coordinate differences to atan2f. Keep the
        // signed result, including the original zero and wrap convention.
        return std::atan2(other.x - x, y - other.y) * 57.29578f;
    }

    bool CVector::IsWithinAngledArea(CVector origin, CVector endA, CVector endB, float height) const
    {
        // 04A2 supplies two adjacent edges. Projecting along each edge only
        // works for right angles. Test the distance across each pair of sides.
        constexpr float tolerance = .2f;
        const auto p = *this - origin;
        if (p.z < -tolerance || p.z > height + tolerance)
            return false;
        const auto a = endA - origin, b = endB - origin;
        auto cross = [](CVector u, CVector v) { return u.x * v.y - u.y * v.x; };
        const float det = cross(a, b);
        if (std::abs(det) < 1.e-6f)
            return false;
        auto between = [&](float value, CVector edge)
        {
            const float margin = tolerance * std::hypot(edge.x, edge.y);
            return value >= std::min(0.f, det) - margin && value <= std::max(0.f, det) + margin;
        };
        return between(cross(p, b), b) && between(cross(a, p), a);
    }
} // namespace stories

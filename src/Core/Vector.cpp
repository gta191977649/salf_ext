#include "Core/Vector.h"

namespace vcs
{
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
} // namespace vcs

#pragma once
#include "Core/General.h"
namespace stories
{
    class CVector
    {
    public:
        float x = 0, y = 0, z = 0;
        bool IsInsideCone(CVector axis, float minCosine) const;
        float GetAngleBetweenPoints2D(CVector other) const;
        bool IsWithinAngledArea(CVector origin, CVector endA, CVector endB, float height) const;
        CVector operator-(CVector b) const
        {
            return {x - b.x, y - b.y, z - b.z};
        }
        CVector operator+(CVector b) const
        {
            return {x + b.x, y + b.y, z + b.z};
        }
        CVector operator*(float k) const
        {
            return {x * k, y * k, z * k};
        }
        float GetLength() const
        {
            return std::sqrt(x * x + y * y + z * z);
        }
        float Heading() const
        {
            return std::atan2(-x, y) * 57.2957795f;
        }
    };
    struct tCameraShot
    {
        CVector eye, aim;
    };

} // namespace stories

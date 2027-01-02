#pragma once
#include "Installer/LeedsMesh.h"

namespace stories::install::liberty
{
    using leeds::Matrix;
    using leeds::Point;
    Point Local(const Point& point, const Matrix& m, const Point& center);
    leeds::tBounds ModelBounds(View model);
    leeds::tBounds CollisionBounds(View data);
    Bytes RenameCollision(View col, const std::string& name);

    class CLibertyCollision
    {
        using Vertex = std::array<int16_t, 3>;
        struct tSphere
        {
            Point center;
            double radius;
            u8 material, piece;
        };
        std::vector<tSphere> m_Spheres;
        std::vector<Vertex> m_Vertices;
        std::map<Vertex, u32> m_Indices;
        std::vector<leeds::tFace> m_Faces;
        u32 Index(const Vertex& vertex);
        void Triangle(const Vertex& a, const Vertex& b, const Vertex& c, u8 surface);

    public:
        void Add(View data, const Matrix& matrix, const Point& center);
        std::vector<CLibertyCollision> Parts() const;
        leeds::tBounds Bounds() const;
        Bytes Encode(const std::string& name, leeds::tBounds bounds, bool fit = true) const;
    };
} // namespace stories::install::liberty

#pragma once
#include "Installer/IsoReader.h"

namespace stories::install::leeds
{
    using Point = std::array<double, 3>;
    using Matrix = std::array<double, 16>;
    using Basis = std::array<Point, 3>;
    struct tRotation
    {
        Basis axes;
        Point degrees;
        bool valid;
    };
    tRotation LocalRotation(const Matrix& matrix);
    std::array<double, 4> Quaternion(const Point& degrees);
    double Round(double value, int digits);
    double Half(uint16_t value);

    struct tVertex
    {
        Point pos;
        std::array<double, 2> uv;
        std::array<u8, 4> rgba;
        auto operator<=>(const tVertex&) const = default;
    };
    std::vector<tVertex> Mesh(View vif, double u, double v, bool prelit = true, bool normals = false,
                              std::array<u8, 4> tint = {255, 255, 255, 255});
    struct tRaster
    {
        u32 width, height;
        std::vector<Bytes> levels;
    };
    // Offset of the pixel pointer, i.e. +8 from the VCS raster header.
    tRaster Raster(View source, u32 pointer, int64_t base = 0);
    Bytes Texture(const std::string& name, const tRaster& raster, bool completeMips = false);

    struct tBounds
    {
        Point low, high, center;
        double radius;
    };
    tBounds Bounds(std::span<const Point> points);
    struct tFace
    {
        u32 a, b, c, material;
    };
    struct tMesh
    {
        std::vector<tVertex> vertices;
        std::vector<tFace> faces;
        std::vector<std::pair<std::string, int>> materials;
        tBounds Bounds() const;
        Bytes Dff(const std::string& name, const tBounds& bounds, const std::vector<Bytes>& effects = {},
                  bool fragments = false) const;
    };
    class CNameRegistry
    {
        std::map<std::string, std::string> m_Keys;
        std::set<std::string> m_Names;
        size_t m_Limit;

    public:
        explicit CNameRegistry(size_t limit = 0);
        std::string Claim(const std::string& key, std::string preferred);
    };
    struct tTextureGroup
    {
        std::string name;
        std::vector<std::pair<std::string, const Bytes*>> required;
    };
    // Fills each group's name with its assigned TXD. Output keys include .txd.
    std::map<std::string, Bytes> PackTextures(std::map<std::string, std::vector<tTextureGroup>>& groups);
} // namespace stories::install::leeds

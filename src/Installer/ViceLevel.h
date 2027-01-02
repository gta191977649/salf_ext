#pragma once
#include "Installer/LeedsMesh.h"

namespace stories::install::vice
{
    using leeds::Matrix;
    using leeds::Point;
    constexpr int Mall = 3090;
    using Hours = std::pair<int, int>;
    using Marker = std::array<double, 4>;

    double Float(View data, u32 at);
    uint16_t HalfWord(View data, u32 at);
    Point Vector(View data, u32 at);
    Point Apply(const Matrix& matrix, const Point& pos);
    double Distance(const Point& a, const Point& b);
    std::string Lower(std::string value);
    std::string Decimal(double value);
    struct tEntity
    {
        int model;
        Matrix matrix;
    };

    struct tSwap
    {
        int entity, model, dimension;
        u32 hash, state;
        Point center;
        double radius;
    };

    enum class eTier
    {
        High,
        Lod,
        SuperLod,
        Underwater
    };
    struct tKey
    {
        int dimension, entity, model;
        eTier tier;
        auto operator<=>(const tKey&) const = default;
    };
    struct tPart
    {
        unsigned geometry, pass;
        Matrix matrix;
        Marker bounds;
        Hours hours{-1, -1};
    };
    struct tGroup
    {
        std::vector<tPart> parts;
        int land;
        bool swapped;
    };

    class CViceData
    {
        CISOReader& m_Disc;
        tDiscExtent m_Image;
        std::vector<Bytes> m_Collisions;
        std::map<int, std::pair<View, u32>> m_Shapes;

    public:
        View data;
        std::map<int, tEntity> entities;
        std::map<u32, int> models;
        std::map<tKey, tGroup> groups;
        std::vector<tSwap> rooms;
        std::set<int> represented;
        int office = 0;

        explicit CViceData(CISOReader& disc);
        u32 Model(int id) const;
        Bytes Stream(u32 index) const;
        Bytes Collision(int model) const;
    };

    class CViceLevel
    {
        struct tSource
        {
            u32 offset, length, pointer;
            bool sector;
        };
        Bytes m_Level, m_Pack;
        CISOReader& m_Disc;
        tDiscExtent m_Archive;
        std::map<int, tSource> m_Sources;
        u32 m_Offset = UINT32_MAX;
        Bytes ReadPack(u32 offset, u32 length, bool sector);

    public:
        CViceLevel(CISOReader& disc, CViceData& game, int land, const std::function<void()>& poll);
        std::pair<View, u32> Resource(int id);
    };
} // namespace stories::install::vice

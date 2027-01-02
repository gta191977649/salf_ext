#pragma once
#include "Installer/ViceLevel.h"

namespace stories::install::vice
{
    struct tModel
    {
        int source, slot;
        std::string name, txd = "generic";
        double distance, draw;
        unsigned flags;
        Hours hours;
    };
    struct tPlacement
    {
        tKey key;
        int slot;
        std::string name;
        Point pos;
        Marker rotation;
        Hours hours;
        double distance;
        int related, object, root, health = -1, parent = -1;
        bool fragments;
    };

    struct tVisual
    {
        tModel model;
        tPlacement placement;
        Bytes dff, col;
        leeds::tTextureGroup textures;
        bool variant = false, contacts = false;
        double spawnDistance = 0;
    };

    class CViceGeometry
    {
        using tMaterial = std::pair<std::string, int>;
        struct tStrip
        {
            std::vector<leeds::tVertex> vertices;
            tMaterial material;
            int raster = -1;
        };
        struct tProp
        {
            std::vector<tStrip> strips;
            bool translucent = false;
            std::set<std::string> missing;
        };
        const CViceData& m_Game;
        std::map<std::pair<int, int>, tMaterial> m_Rasters;
        std::map<std::string, Bytes> m_Textures;
        std::map<std::pair<int, bool>, tProp> m_Props;
        std::map<std::string, std::string> m_Owners;
        leeds::CNameRegistry m_City{19}, m_Base{19};
        tMaterial Texture(View data, u32 raster, bool level, bool* translucent = nullptr);
        std::vector<tStrip> Strips(CViceLevel& level, int land, int geometry);
        const tProp& Prop(int model, bool shared);
        tPlacement Place(tKey key, Hours hours, double distance) const;

    public:
        explicit CViceGeometry(const CViceData& game);
        tVisual Make(tKey key, const tGroup& group, CViceLevel* level, const Point* spawn = nullptr,
                     bool script = false);
        tVisual Stream(tKey key, const Matrix& matrix, bool script = false);
    };
} // namespace stories::install::vice

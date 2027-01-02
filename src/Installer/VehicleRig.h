#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    // Serialized RenderWare records remain byte-exact unless a binding changes.
    class CVehicleRig
    {
    public:
        using Point = std::array<double, 3>;
        struct tFrame
        {
            Bytes record, extension;
            std::string name;
        };
        struct tPart
        {
            u32 frame, geometry;
            Bytes atomic;
        };
        std::vector<tFrame> m_Frames;
        std::vector<Bytes> m_Geometry;
        std::vector<tPart> m_Parts;
        Bytes m_Extension;
        explicit CVehicleRig(View data);
        Bytes Serialize() const;
        bool Has(const std::string& name) const;
        u32 Frame(const std::string& name) const;
        void Rename(u32 id, const std::string& name);
        u32 Add(const std::string& name, const Point& position = {}, u32 parent = 0);
        std::vector<Point> Vertices(u32 frame, bool absolute) const;
        static std::pair<u32, u32> Layout(View geometry);
        static Bytes Hovercraft(View data);
        static Bytes PlaneWheels(View data);
        static Bytes Quad(View data);
        void Restore(View game, u32 model);
        void AddWheel(const CVehicleRig& donor, Bytes wheel, double scale);
        void Ferry();
        void Special(const std::string& type, u32 model);
    };
} // namespace stories::install

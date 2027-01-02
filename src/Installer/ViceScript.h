#pragma once
#include "Installer/ViceLevel.h"

namespace stories::install::vice
{
    struct tFurniture
    {
        int model, health, dimension, entity;
        Matrix matrix;
    };
    struct tDoor
    {
        std::string name;
        int dimension;
        Marker entry, exit;
        double width;
    };
    class CViceScript
    {
        std::set<int> m_Numeric, m_Forwarded;
        std::vector<std::string> m_Names;

    public:
        Point spawn{};
        std::vector<std::array<double, 8>> garages;
        std::vector<tFurniture> furniture;
        std::vector<tDoor> doors;
        CViceScript(CISOReader& disc, const CViceData& game, const fs::path& inventory);
        std::vector<std::pair<std::string, int>> Objects(CISOReader& disc, const CViceData& game,
                                                         const std::set<int>& mapped) const;
        void WriteDoors(const fs::path& path, const std::map<int, int>& areas) const;
    };
} // namespace stories::install::vice

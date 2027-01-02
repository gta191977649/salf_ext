#pragma once
#include "Scripts/Script.h"
#include "Core/Vector.h"
#include "World/TrafficData.h"
#include <set>

namespace stories
{
    class CWorld;
    class CTheZones
    {
        friend class CPopulation;
        friend class CGame;
        decltype(tTrafficData::records) m_Records{};
        struct tDensity
        {
            int total{}, police{};
            std::array<int, 9> gangs{};
        };
        struct tPopulation
        {
            tDensity cars, peds;
            std::array<int, 9> civilian{};
            std::array<int, 2> boats{};
            int group{};
        };
        struct tZone
        {
            std::string name;
            int type;
            CVector min, max;
            int level;
            std::array<uint16_t, 2> population{};
            bool Contains(CVector p) const;
        };
        struct tSite
        {
            CVector pos;
            float radians;
            int owner = -1, type = 0, scale = 0, condition = 0, state = 0;
            bool damaged = false;
        };
        struct tGang
        {
            int model[2]{-1, -1}, car = -1;
            u8 percent = 0, ratio = 0;
            uint16_t values[2]{};
            int weapons[2]{};
        };
        struct tStats
        {
            int totalJumps = 0, totalRampages = 0, exported = 0, totalExports = 0;
            uint16_t balloons = 0, totalBalloons = 0;
            float weaponSpending = 0.f;
            bool showEmpire = false;
            std::array<bool, 3> unlocks{};
            std::array<u8, 4> owned{};
            std::array<u8, 6> businessSites{};
        } m_Stats;
        std::vector<tZone> m_Zones;
        std::vector<tZone> m_LevelZones;
        std::vector<tSite> m_Sites;
        std::array<tGang, 10> m_Gangs;
        std::array<std::array<u8, 4>, 10> m_Colours{};
        std::array<std::array<int, 4>, 10> m_SavedGangs{};
        std::array<u8, 10> m_SavedCops{};
        bool m_bBound = false;
        void BindGangs();
        bool ApplyGangWeapons(int gang, int first, int second, bool liberty);
        std::set<std::string> m_AreaLabels;
        const char* m_pAreaLabel = nullptr;
        const char* AreaLabelAt(const CWorld& world, CVector pos);
        std::vector<std::pair<CVector, CVector>> m_Crossings;
        int m_nLevel = 1;
        std::map<std::string, std::array<tPopulation, 2>> m_Densities;
        bool m_bExplicitLevels = false;
        const tZone& ZoneAt(CVector p, bool info) const;
        const tZone& Info(CVector p) const
        {
            return ZoneAt(p, true);
        }
        int Level(CVector p) const;
        int StreamSite(CWorld& world, int index);

    public:
        ~CTheZones();
        void Initialise();
        void UpdateLevel(CVector p)
        {
            m_nLevel = Level(p);
        }
        bool InZone(const std::string& label, CVector position) const;
        std::vector<unsigned> PoliceReport(CVector position) const;
        int Level() const
        {
            return m_nLevel;
        }
        void ProcessCommand(const scm::tScriptCommand& command, std::ostream& log);
        void Initialise(std::ostream& log, const tTrafficData& data);
        tTrafficData::tRecord PopulationAt(CVector p, int hour) const;
        bool ProcessCommand(CWorld& world, scm::CRunningScript& t, const scm::tScriptCommand& d);
        bool m_bGenerateBoats = true, m_bAllowPlanes = true;
        int PedType(int requested, int model) const;
        void Update(CWorld& world, CVector pos);
        void DisplayAreaLabel(bool enabled) const;
        void ProcessPlaceName(const CWorld& world, CVector pos);
    };
} // namespace stories

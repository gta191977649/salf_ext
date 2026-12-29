#pragma once
#include "Entities/Vehicle.h"
#include "World/PathFind.h"

namespace stories
{
    class CWorld;
    class CPopulation
    {
        struct tSpawn
        {
            CVector pos;
            unsigned edge = CPathFind::Invalid, lane = 0;
            int ped = -1, car = -1, type = -1;
            bool boat = false;
            CVector incident;
            u32 requested = 0;
            std::array<int, 2> models{-1, -1};
            std::array<bool, 2> owned{};
        };
        struct tWalker
        {
            int model, type;
            unsigned edge;
            CVector position;
            u32 next = 0, chat = 0, reaction = 0;
            bool waiting = false;
        };
        struct tCar
        {
            int model, driver, type;
            unsigned edge, lane;
            bool boat;
            CVector position, incident;
            float cruise;
            CVehicle::tRoute route{};
            u32 next = 0;
        };
        std::map<int, tWalker> m_Walkers;
        std::map<int, tCar> m_Cars;
        tSpawn m_Request;
        std::array<std::vector<unsigned>, 2> m_Nearby;
        std::array<unsigned, 2> m_Cursor{};
        CVector m_Centre{}, m_CacheCentre{};
        u32 m_nSeed = 1, m_nTime = 0, m_nNext = 0, m_nServiceTick = 0, m_nAmbulance = 0, m_nFire = 0;
        int m_nHour = 0, m_nWanted = 0;
        bool m_bActive = false;
        void Refresh(const CPathFind& paths);
        bool PickPoint(CWorld& world, tSpawn& request, bool walker);
        bool PickModels(CWorld& world, tSpawn& request, bool walker);
        void Service(CWorld& world);
        void Request(CWorld& world, tSpawn request);
        void Release(CWorld& world);
        void Create(CWorld& world);
        void Walk(CWorld& world, int handle, tWalker& ped, bool shooting);
        void Drive(CWorld& world, int handle, tCar& car, unsigned dt);
        struct tClearArea
        {
            CVector a, b;
            bool vehicles;
            bool Contains(CVector p) const;
        };
        void Update(CWorld& world, unsigned dt, bool clear, const tClearArea* area = nullptr);
        unsigned CountType(bool cars, int type) const;

    public:
        float m_fCarDensity = 1.f, m_fPedDensity = 1.f;
        bool m_bServices = true, m_bIgnorePolice = false;
        struct tCounts
        {
            unsigned pedestrians = 0, cars = 0, boats = 0, walkLinks = 0, driveLinks = 0, stops = 0, released = 0,
                     failures = 0;
        } m_Counts;
        friend class CGame;
        void Process(CWorld& world, CVector centre, unsigned dt);
        void Clear(CWorld& world);
        void ClearArea(CWorld& world, CVector a, CVector b, bool vehicles);
        int DriverType(int car, int ped) const;
        bool HasPed(int handle) const
        {
            return m_Walkers.contains(handle);
        }
        int TakePed(int handle);
        int FindCar(CWorld& world, float x1, float y1, float x2, float y2, int model, bool alive,
                    bool claim = false) const;
        size_t PedCount() const
        {
            return m_Walkers.size();
        }
        size_t CarCount() const
        {
            return m_Cars.size();
        }
    };
} // namespace stories

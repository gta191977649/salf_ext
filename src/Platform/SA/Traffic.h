#pragma once
#include "Platform/SA/PathNetwork.h"

namespace stories
{
    class CModelInfo;
    namespace lcs
    {
        class CModelStore;
    }
}

namespace stories::sa
{
    class CScriptEngine;

    class CTraffic
    {
    public:
        struct tGang
        {
            std::array<int, 2> peds;
            int car;
            bool operator==(const tGang&) const = default;
        };
        using Gangs = std::array<tGang, 9>;
        CTraffic() = default;
        ~CTraffic();
        CTraffic(const CTraffic&) = delete;
        CTraffic& operator=(const CTraffic&) = delete;
        static int CreateCarGenerator(CVector position, float angle, int model, int primary, int secondary,
                                      int force, int alarm, int lock, int minDelay, int maxDelay);
        void Mount(const CPathFind& graph, const CModelInfo& models, CScriptEngine& engine, int policeHeli, std::ostream& log);
        void SyncClosures(const CPathFind& graph, bool boats);
        void Configure(const CPathFind& paths, const tTrafficData::tRecord& info, const Gangs& gangs,
                       const CModelInfo& models, float pedDensity, float carDensity);
        void Suspend();
        bool Active() const { return m_bActive; }
        unsigned ResidentNodes() const;
        struct tAutoPilot
        {
            CPathNetwork::tAddress current, next, previous;
            u32 fieldC, speedScale;
            uint16_t currentLink, nextLink, previousLink;
            u8 padding[12];
            int8_t nextDirection, currentLane, nextLane;
        };
        static_assert(offsetof(tAutoPilot, nextLink) == 0x16 && offsetof(tAutoPilot, nextLane) == 0x28);
        static const tAutoPilot& AutoPilot(const u8* vehicle);
        const CPathNetwork::tNode* Node(CPathNetwork::tAddress address) const;
        const CPathNetwork::tNavigation* Link(uint16_t index) const;

    private:
        using tNode = CPathNetwork::tNode;
        static inline CTraffic* ms_pOwner = nullptr;
        int m_nDefaultPed = -1, m_nTaxiDriver = -1;
        const lcs::CModelStore* m_pLibertyModels = nullptr;
        uintptr_t m_PreviousDriver = 0, m_PreviousAddPed = 0;
        unsigned MountLibertyDrivers(const CModelInfo& models, CScriptEngine& engine, std::ostream& log);
        static int __cdecl SpecificDriver(int model);
        static void* __cdecl AddOccupant(int type, int model, const CVector& position, bool wander);
        std::unique_ptr<CPathNetwork> m_Network;
        std::array<tNode*, 64> m_Areas{};
        std::map<uintptr_t, Bytes> m_Saved;
        std::map<uintptr_t, Bytes> m_DispatchCode;
        std::map<int, int> m_PoliceModels;
        void BindPolice(const CModelInfo& models, bool vcs, int policeHeli, std::ostream& log);
        static int __cdecl ChoosePoliceCar(int ignoreBike);
        static int __cdecl ChoosePursuitCar(int);
        std::array<float, 4> m_CarTargets{};
        std::array<float, 3> m_PedTargets{};
        std::array<u8, 10> m_GangStrength{};
        Gangs m_Gangs{};
        tTrafficData::tRecord m_Info{};
        unsigned m_nGeneration = 0;
        bool m_bBoats = false, m_bActive = false, m_bMounted = false;
        void Save(uintptr_t address, size_t size);
        void SetCivilianGroup(const std::array<int, 16>& slots, const CModelInfo& models, bool changed);
        void UpdateTargets();
        static void __cdecl UpdatePopCycle();
    };
}

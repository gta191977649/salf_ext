#pragma once
#include "Core/General.h"
namespace stories
{
    class CWorld;

    class CWinch
    {
    public:
        bool Create(CWorld& world, int vehicle, int type, uint64_t owner);
        void Remove(CWorld& world, int vehicle);
        void Clear(CWorld& world, uint64_t owner = 0);
        void Process(CWorld& world);
        void SetEligible(int ref, bool car, bool enabled);
        int GetHook(int vehicle) const;
        int GetCargo(CWorld& world, int vehicle, bool car) const;

    private:
        struct tWinch
        {
            uintptr_t ropeId;
            uint64_t owner;
            int hook;
        };
        std::map<int, tWinch> m_Winches;
        std::set<std::pair<int, bool>> m_Eligible;
    };
} // namespace stories

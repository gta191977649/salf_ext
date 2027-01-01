#pragma once
#include "Core/Vector.h"
#include "Scripts/Script.h"
#include <optional>

namespace stories
{
    class CWorld;

    struct tImportGarage
    {
        // SLUS-21423 gaCarsToCollectInCraigsGarages, first list at 0x38E310.
        static constexpr std::array<int, 16> Models{
            156, 206, 207, 130, 141, 185, 186, 187, 189, 205, 136, 142, 160, 137, 155, 131};
        static constexpr u32 SlotBit(int slot)
        {
            return slot >= 1 && slot <= int(Models.size()) ? 1u << (slot - 1) : 0;
        }
        static constexpr u32 ModelBit(int model)
        {
            const auto it = std::find(Models.begin(), Models.end(), model);
            return SlotBit(1 + int(it - Models.begin()));
        }
    };

    class CGarages
    {
        struct tSlot
        {
            int native;
            int capacity;
            int sourceType;
            u32 pendingImport = 0;
        };
        std::vector<tSlot> m_Slots;
        static CGarages* ms_pActive;
        static void __fastcall StoreCars(void* garage, void*, void* storage, int limit);
        bool Bind();

    public:
        u32 m_nCollectedImports = 0;
        ~CGarages();
        void ProcessImports(CWorld& world, bool onMission);
        std::optional<CVector> FindResprayBay(CVector nearPoint, float range) const;
        float CrusherDropHeight(float x, float y, float hook) const;
        bool InsideCrusher(void* vehicle) const;
        void RestoreDefinitions(scm::CScriptVM& live, u32 index, std::ostream& log);
        bool ProcessCommand(scm::CRunningScript& t, const scm::tScriptCommand& d, std::ostream& log, bool liberty = false);
    };
} // namespace stories

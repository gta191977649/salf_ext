#pragma once
#include "Scripts/Script.h"

namespace stories
{
    class CGarages
    {
        struct tSlot
        {
            int native;
            int capacity;
            int sourceType;
        };
        std::vector<tSlot> m_Slots;
        static CGarages* ms_pActive;
        static void __fastcall StoreCars(void* garage, void*, void* storage, int limit);
        bool Bind();

    public:
        ~CGarages();
        float CrusherDropHeight(float x, float y, float hook) const;
        bool InsideCrusher(void* vehicle) const;
        void RestoreDefinitions(scm::CScriptVM& live, u32 index, std::ostream& log);
        bool ProcessCommand(scm::CRunningScript& t, const scm::tScriptCommand& d, std::ostream& log);
    };
} // namespace stories

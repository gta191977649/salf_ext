#pragma once
#include "Scripts/Script.h"

namespace vcs
{
    class CGarages
    {
        struct tSlot
        {
            int native;
            int capacity;
        };
        std::vector<tSlot> m_Slots;
        static CGarages* ms_pActive;
        static void __fastcall StoreCars(void* garage, void*, void* storage, int limit);
        bool Bind();

    public:
        ~CGarages();
        void RestoreDefinitions(CScriptVM& live, u32 index, std::ostream& log);
        bool ProcessCommand(CRunningScript& t, const tScriptCommand& d, std::ostream& log);
    };
} // namespace vcs

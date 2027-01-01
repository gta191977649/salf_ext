#pragma once
#include "Scripts/Script.h"
#include "Scripts/ScriptMarkers.h"

namespace stories
{
    class CRadar
    {
    public:
        struct tIcon
        {
            std::string name, legend;
            void* texture = nullptr;
            int slot = 0;
        };

        CScriptMarkers::tMapBlips m_MapBlips;
        int m_nMapGroup = -1;
        void DrawToggleableBlips();
        std::array<tIcon, 55> m_Icons{};
        void* m_pDictionary = nullptr;
        void** m_pSprites = nullptr;
        bool m_bDrawnHud = false, m_bDrawnMap = false;
        std::set<std::pair<u32, int>> m_Created;
        scm::CTheScripts& m_Scripts;
        std::map<int, unsigned> m_Missing;
        std::function<void(const std::string&)> m_OnError;

        explicit CRadar(scm::CTheScripts& scripts);
        ~CRadar();
        CRadar(const CRadar&) = delete;
        int Resolve(int id, const scm::CRunningScript& thread, const scm::tScriptCommand& command);
        static void Install();
    };
} // namespace stories

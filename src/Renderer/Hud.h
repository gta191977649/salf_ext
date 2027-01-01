#pragma once
#include "Renderer/UserDisplay.h"
#include "Platform/SA/TxdStore.h"
#include <map>
#include "Renderer/Credits.h"
#include "Renderer/EmpireHud.h"
#include "Audio/Audio.h"
#include <optional>
#include <array>
#include <cstdint>
#include <string_view>

namespace stories
{
    class CWorld;
    class CHud
    {
    public:
        CHud() = default;
        CHud(const CHud&) = delete;
        CHud& operator=(const CHud&) = delete;
        ~CHud();
        void Process(unsigned dt, bool hidden);
        void DrawPager();
        int m_nWeaponX = 0, m_nWeaponY = 0;
        int m_nClockTop = 0, m_nHealthBottom = 0;
        bool DrawWeaponIcon(CWorld& world, void* ped, int ammoX, int& ammoY, float alpha);
        bool StartCredits(int id);
        void DrawCredits();
        CCredits m_Credits;
        void DrawBinoculars();
        uint64_t m_nBinocularOwner = 0;
        static void InstallMissionTimers();
        void DrawScriptText(CWorld& world);

        // SLUS-21590 CHud flags at 0x243C. A hidden component belongs to its script.
        enum eComponent : unsigned
        {
            Weapon, Clock, Money, Armour, Health, Wanted, AreaName, VehicleName, Ammo = 12
        };
        std::array<std::optional<uint64_t>, Ammo + 1> m_HiddenBy{};
        CPager m_Pager;
        CEmpireHud m_Empire;

    private:
        CAudioVoice m_PagerTone;
        bool m_bLoaded = false;
        int m_nIconModel = -1;
        std::map<int, host::tIconFrame> m_IconFrames;
        void* m_pHud = nullptr;
        void* m_pFonts = nullptr;
        void* m_pBinoculars = nullptr;
        void* m_pPager = nullptr;
        void* m_pLetters = nullptr;
        void* m_pGameText = nullptr;
        struct tGlyph
        {
            int16_t left, advance, right;
            uint16_t height, code, u, v;
        };
        static_assert(sizeof(tGlyph) == 14);
        std::array<tGlyph, 256> m_aGlyphs{};
        bool LoadGameText();
        bool DrawGameText(std::string_view text, float x, float y, float scale, float wrap,
                          unsigned alignment, uint32_t colour);
        void LoadSprites();
    };
} // namespace stories

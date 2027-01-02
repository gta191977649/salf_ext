#include "Core/GameResources.h"
#include "Renderer/Radar.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SALF/Offsets.h"

namespace stories
{
    namespace
    {
        using namespace sa::addr;
        CRadar* active = nullptr;
        const char* caption = nullptr;
        bool hooks = false;
        using Draw = void(__cdecl*)();
        using Legend = void(__cdecl*)(int, int, int);
        using Print = void(__cdecl*)(float, float, const char*);
        Draw menuBlips, hudBlips;
        Legend menuLegend;
        Print menuPrint;

        // SA keeps its HUD geometry, waypoint and runway. Borrow the active title's radar artwork.
        // Contacts use SA contact slots, shops use location slots. The numbers refer to
        // the US 1.0 HUD, not to PS2 sprite IDs or LG_ text keys.
        constexpr std::array<int, 55> slots{0,  2,  3,  4,  6,  7,  35, 31, 63, 22, 11, 45, 52, 9,
                                            10, 14, 17, 19, 20, 23, 29, 30, 32, 33, 36, 39, 48, 49,
                                            50, 27, 54, 55, 58, 59, 60, 8,  12, 13, 15, 16, 18, 21,
                                            24, 43, 44, 46, 5,  51, 53, 28, 37, 25, 26, 40, 42};

        // Borrow textures for a single SA draw call. No SA sprite owns the Stories dictionary.
        void DrawMapBlips(Draw draw)
        {
            if (!active || !host::booted)
                return draw();
            auto sprites = active->m_pSprites;
            bool map = draw == menuBlips;
            bool& seen = map ? active->m_bDrawnMap : active->m_bDrawnHud;
            if (!seen)
            {
                seen = true;
                active->m_Scripts.m_Log << "RADAR draw=" << (map ? "map" : "hud") << " table=" << sprites << "\n"
                                        << std::flush;
            }
            void* saved[64]{};
            for (auto& icon : active->m_Icons)
                if (icon.slot && icon.texture)
                    saved[icon.slot] = std::exchange(sprites[icon.slot], icon.texture);
            draw();
            if (map && active->m_Scripts.m_VM.m_Image.Profile().story == eStory::VCS)
                active->DrawToggleableBlips();
            for (auto& icon : active->m_Icons)
                if (icon.slot && icon.texture)
                    sprites[icon.slot] = saved[icon.slot];
        }

        void __cdecl DrawMenuBlips()
        {
            DrawMapBlips(menuBlips);
        }

        void __cdecl DrawHudBlips()
        {
            DrawMapBlips(hudBlips);
        }

        void __cdecl DrawMapLegend(int x, int y, int slot)
        {
            auto draw = reinterpret_cast<void(__cdecl*)(int, int, int)>(DrawLegend);
            if (active && host::booted && slot > 0)
                for (auto& icon : active->m_Icons)
                    if (icon.slot == slot && icon.texture)
                    {
                        auto& texture = active->m_pSprites[slot];
                        auto saved = std::exchange(texture, icon.texture);
                        caption = icon.legend.empty() ? icon.name.c_str() : icon.legend.c_str();
                        draw(x, y, slot);
                        caption = nullptr;
                        texture = saved;
                        return;
                    }
            menuLegend(x, y, slot);
        }

        void __cdecl PrintLegend(float x, float y, const char* original)
        {
            if (caption)
                reinterpret_cast<Print>(PrintString)(x, y, caption);
            else
                menuPrint(x, y, original);
        }
    } // namespace

    void CRadar::DrawToggleableBlips()
    {
        using namespace sa::addr;
        // SLUS 0x26BCAC draws one selected group or none. Read the native
        // menu keyboard state only while the pause map is being drawn.
        const auto* previous = reinterpret_cast<const int16_t*>(OldStandardKeys);
        const auto* current = reinterpret_cast<const int16_t*>(NewStandardKeys);
        for (int i = 0; i < int(m_MapBlips.groups.size()); ++i)
        {
            if (current['1' + i] && !previous['1' + i])
            {
                m_nMapGroup = m_nMapGroup == i ? -1 : i;
                m_Scripts.m_Log << "RADAR activity group=" << m_nMapGroup << "\n";
                break;
            }
        }
        if (m_nMapGroup < 0)
            return;
        // Original radar_usj, radar_rampage and radar_balloon sprites.
        const auto& icon = m_Icons[48 + m_nMapGroup];
        if (!icon.texture || !icon.slot)
            return;
        using Point = CScriptMarkers::tMapBlips::tPoint;
        using Transform = void(__cdecl*)(Point&, const Point&);
        using DrawSprite = void(__cdecl*)(int, float, float, u8);
        for (const auto& position : m_MapBlips.groups[m_nMapGroup])
        {
            Point radar, screen;
            reinterpret_cast<Transform>(WorldToRadar)(radar, position);
            reinterpret_cast<Transform>(RadarToScreen)(screen, radar);
            reinterpret_cast<DrawSprite>(DrawRadarSprite)(icon.slot, screen[0], screen[1], 255);
        }
    }

    void CRadar::Install()
    {
        using namespace sa::addr;
        int32_t delta;
        memcpy(&delta, reinterpret_cast<void*>(HudBlipsJump + 1), sizeof(delta));
        const auto target = HudBlipsJump + 5 + delta;
        const auto salfBase = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
        if (*reinterpret_cast<u8*>(HudBlipsJump) != 0xe9 ||
            (target != DrawBlips && (!salf::offset::use110 || target != salfBase + salf::offset::HudBlips110)))
        {
            host::LogLine("RADAR incompatible draw sites");
            return;
        }
        hudBlips = reinterpret_cast<Draw>(target);
        // SALF wraps all three menu calls. Chain the verified targets for other titles.
        menuBlips = reinterpret_cast<Draw>(host::OriginalCall(MenuBlipsCall, DrawBlips));
        menuLegend = reinterpret_cast<Legend>(host::OriginalCall(LegendCall, DrawLegend));
        menuPrint = reinterpret_cast<Print>(host::OriginalCall(LegendPrintCall, PrintString));
        host::Branch(MenuBlipsCall, uintptr_t(&DrawMenuBlips), 0xe8);
        host::Branch(HudBlipsJump, uintptr_t(&DrawHudBlips), 0xe9);
        host::Branch(LegendCall, uintptr_t(&DrawMapLegend), 0xe8);
        host::Branch(LegendPrintCall, uintptr_t(&PrintLegend), 0xe8);
        hooks = true;
    }

    CRadar::CRadar(scm::CTheScripts& scripts) : m_Scripts(scripts)
    {
        using namespace sa::addr;
        if (!hooks)
            return;
        const bool lcs = scripts.m_VM.m_Image.Profile().story == eStory::LCS;
        // SALF relocates the actual CSprite2d array. The original SA address is
        // no longer used. Both LEA instructions must reference the same table.
        void** legend = nullptr;
        if (!host::Matches(RadarSpriteOperand - 3, "\x8d\x0c\xb5") ||
            !host::Matches(RadarLegendOperand - 3, "\x8d\x0c\xb5"))
            return;
        memcpy(&m_pSprites, reinterpret_cast<void*>(RadarSpriteOperand), sizeof(m_pSprites));
        memcpy(&legend, reinterpret_cast<void*>(RadarLegendOperand), sizeof(legend));
        if (!m_pSprites || m_pSprites != legend)
            return;
        const auto& manifest = CGameResources::Active().m_Manifest;
        // Existing LCS manifests use RADAR for the original LVZ tile inventory.
        const auto* index = manifest.Find(lcs ? "RADAR_ICONS" : "RADAR");
        const auto* icons = manifest.Find("ICONS");
        std::ifstream table(index ? fs::path(index->absolute) : manifest.m_Root / "data/lcsicons.tsv");
        auto path = icons ? fs::path(icons->absolute) : manifest.m_Root / "models/lcsicons.txd";
        if (auto it = host::activeMods.find(lcs ? "lcsicons.txd" : "vcsicons.txd"); it != host::activeMods.end())
            path = fs::path(CFileMgr::Lab) / it->second;
        if (!table || !fs::is_regular_file(path))
            return;
        m_pDictionary = host::LoadDictionary(path);
        int id, loaded = 0, flag;
        std::string name, label;
        while (table >> id >> name >> flag && table.get() == '\t' && std::getline(table, label))
        {
            if (id <= 0 || size_t(id) >= slots.size())
                continue;
            auto& icon = m_Icons[id];
            icon.name = name;
            icon.slot = slots[id];
            icon.legend = label;
            if (m_pDictionary)
                icon.texture = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(m_pDictionary,
                                                                                                  name.c_str());
            if (icon.texture)
                ++loaded;
        }
        m_Scripts.m_Log << "RADAR dictionary=" << path.string() << " textures=" << loaded << "\n" << std::flush;
        active = this;
    }

    CRadar::~CRadar()
    {
        if (active == this)
            active = nullptr;
        if (m_pDictionary)
            reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::DestroyTxd)(m_pDictionary);
    }

    int CRadar::Resolve(int id, const scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        if (!id)
            return 0;
        if (id > 0 && size_t(id) < m_Icons.size() && m_Icons[id].texture && m_Icons[id].slot)
            return m_Icons[id].slot;
        if (++m_Missing[id] == 1)
        {
            auto name = id > 0 && size_t(id) < m_Icons.size() ? m_Icons[id].name : "unknown";
            auto msg = "Missing radar icon " + std::to_string(id) + " " + name + " " + Describe(thread, command);
            m_Scripts.m_Log << "RESOURCE ERROR " << msg << "\n" << std::flush;
            if (m_OnError)
                m_OnError(msg);
        }
        return 0;
    }
} // namespace stories

#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace stories
{
    struct tEmpireLabel
    {
        int handle{}, x{}, y{}, width{}, height{};
        int font = 1, alignment = 0;
        float scale = 1.f;
        uint32_t colour = 0xffffffff;
        std::string text;
        void* texture = nullptr;
    };

    struct tEmpirePanel
    {
        bool visible{};
        int x{}, y{}, width{}, height{};
        uint32_t background{}, border{};
        std::vector<tEmpireLabel> labels;
    };

    class CEmpireHud
    {
    public:
        CEmpireHud() = default;
        ~CEmpireHud();
        CEmpireHud(const CEmpireHud&) = delete;
        CEmpireHud& operator=(const CEmpireHud&) = delete;
        bool Load(uint64_t owner);
        void Unload();
        void Clear();
        void Release(uint64_t owner);
        void AllowPause(uint64_t owner, bool allow);
        void Draw(bool widescreen, const std::string& help);
        tEmpirePanel* Panel(int id, uint64_t owner);
        tEmpireLabel* Find(int handle);
        int Add(tEmpirePanel& panel, tEmpireLabel label, const std::string& sprite);
        uint64_t m_nHelpOwner{};

    private:
        uint64_t m_nPauseOwner{}, m_nPanelOwner{}, m_nTextureOwner{};
        bool m_bPreviousPause{};
        int m_nNextHandle{};
        std::map<int, tEmpirePanel> m_Panels;
        void* m_pTextures{};
    };
} // namespace stories

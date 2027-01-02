#include "Platform/SA/Addresses.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SALF/Settings.h"
#include "Frontend/SavePages.h"
#include "Installer/Installer.h"
#include "Installer/PackageLocator.h"
#include "Frontend/LoadingScreen.h"
#include "Debug/Probe.h"
namespace stories::host::setup
{
    uintptr_t salfBase = 0;
    int CMenuManager::Title()
    {
        auto mod = reinterpret_cast<const u8*>(salfBase);
        // Only inspect the tab ID on the verified SALF build.
        return mod ? *reinterpret_cast<const int*>(mod + salf::offset::CurrentTitle) : -1;
    }

    static bool selectorBound = false;
    static const tSaveMenuEntry* Entries(int page)
    {
        uintptr_t table = sa::addr::MenuScreens + 226 * page;
        if (selectorBound)
            table = reinterpret_cast<uintptr_t(__cdecl*)(int)>(salfBase + salf::offset::MenuPage)(page);
        return reinterpret_cast<const tSaveMenuEntry*>(table + 10);
    }

    int CMenuManager::DisplayPage() const
    {
        if (m_Step == Confirm)
            return m_nPage == 9 ? 11 : m_nPage == 10 ? 12 : 17;
        if (m_Step == Done)
            return m_nPage == 10 ? 15 : 19;
        if (m_Step == Failure)
            return m_nPage == 16 ? 30 : 32;
        return m_nPage;
    }

    int CMenuManager::DisplayTitle() const
    {
        return m_Story == eStory::LCS ? CSavePageInput::LCS : CSavePageInput::VCS;
    }

    void CMenuManager::SelectTitle(int title)
    {
        if (title == CSavePageInput::VCS || title == CSavePageInput::LCS)
        {
            m_Story = title == CSavePageInput::VCS ? eStory::VCS : eStory::LCS;
            Open(screen);
            return;
        }
        if (title < 0 || title >= CSavePageInput::VCS || !selectorBound)
            return;
        if (m_nPage)
            Close(false);
        // Only the three real SALF titles may reach its storage selector.
        *reinterpret_cast<int*>(salfBase + salf::offset::CurrentTitle) = title;
        *reinterpret_cast<int*>(salfBase + salf::offset::SelectedRow) = 0;
        row = 1;
        reinterpret_cast<void(__cdecl*)(int)>(salfBase + salf::offset::SetTitle)(title);
        reinterpret_cast<void(__cdecl*)()>(salfBase + salf::offset::RefreshSlots)();
        m_bWaitRelease = true;
    }

    bool CMenuManager::Pointer(int& edge)
    {
        const int width = *reinterpret_cast<int*>(sa::addr::ScreenWidth);
        const int height = *reinterpret_cast<int*>(sa::addr::ScreenHeight);
        if (width <= 0 || height <= 0)
            return false;
        auto field = [](unsigned offset) -> int& { return *reinterpret_cast<int*>(menu + offset); };
        const int x = std::clamp(field(sa::addr::MouseWinX), 0, width);
        const int y = std::clamp(field(sa::addr::MouseWinY), 0, height);
        const float scale = 448.f / height;
        const bool moved = x != field(sa::addr::MouseX) || y != field(sa::addr::MouseY);
        const bool left = Down(VK_LBUTTON);
        int title = -1;
        if (selectorBound && m_Step == List && (screen == 9 || screen == 10))
            title = CSavePageInput::TitleHit((x - width * .5f) * scale, y * scale, m_fArrowX,
                                             m_nPage ? DisplayTitle() : Title());
        const bool owned = m_nPage || title >= 0;
        if (owned)
        {
            // The Stories page bypasses SA UserInput to protect SA saves. Mirror
            // its cursor update using the same window coordinates as the host.
            field(sa::addr::OldMouseX) = field(sa::addr::MouseX);
            field(sa::addr::OldMouseY) = field(sa::addr::MouseY);
            field(sa::addr::MouseX) = x;
            field(sa::addr::MouseY) = y;
            if (moved || left)
                menu[sa::addr::DisplayMouse] = 1;
            else if (edge)
                menu[sa::addr::DisplayMouse] = 0;
        }
        int hit = 0;
        if (m_nPage && title < 0)
        {
            hit = CSavePageInput::RowHit(Entries(DisplayPage()), y * scale, m_Step == List);
            if (m_Step == Failure && !Entries(DisplayPage())[1].y && std::abs(y * scale - 252.f) < 14.f)
                hit = 1;
        }
        if (owned)
            field(sa::addr::MouseHover) = title >= 0 || hit ? 2 : 0;
        const int target = title >= 0 ? 100 + title : hit ? int(m_Step) * 12 + hit : -1;
        const bool clicked = m_Mouse.Click(target, left);
        if (title >= 0)
        {
            if (clicked)
                SelectTitle(title);
            if (clicked || left)
                return true;
        }
        if (hit && (moved || clicked) && !edge)
        {
            if (m_Step == List)
                m_nSlot = hit;
            if (m_Step == Confirm)
                m_bYes = hit == 2;
            if (clicked)
                edge = VK_RETURN;
        }
        return false;
    }

    void CMenuManager::Scan()
    {
        std::map<std::string, std::string> labels;
        try
        {
            const auto root = install::CPackageLocator::Find(CFileMgr::Lab, m_Story);
            const auto manifest = CResourceManifest::Load(root, m_Story);
            if (m_Story == eStory::LCS)
                labels = install::GxtTable(install::SmallFile(manifest.Get("GAME_TEXT").absolute), "MAIN");
            else
            {
                std::ifstream names(manifest.Get("SOLDIER").absolute);
                std::string key, value;
                while (std::getline(names, key, '\t') && std::getline(names, value))
                    labels.emplace(key, value);
            }
        }
        catch (const std::exception& e)
        {
            LogLine("SAVE labels unavailable %s", e.what());
        }
        for (int i = 1; i <= 8; i++)
        {
            auto& s = m_aSlots[i - 1];
            s = {};
            try
            {
                const auto& dir = CGenericGameStorage::Directory();
                const auto own = save::Path(dir, i, m_Story);
                const bool play = m_nPage == 9 && CFileMgr::MultiInstance && !CFileMgr::HasArgument(" -stories-probe");
                const auto p = play ? save::LoadPath(dir, CFileMgr::Lab, i, m_Story) : own;
                s.file = p;
                save::Safe(p);
                if (!fs::exists(p))
                    continue;
                s.exists = true;
                auto bytes = save::Read(p);
                auto player = save::Unpack(bytes, nullptr, m_Story);
                s.digest = Hash256(bytes);
                s.name = m_Story == eStory::VCS ? "Vice City Stories" : "Liberty City Stories";
                if (auto label = labels.find(player.lastMission); label != labels.end())
                    s.name = label->second;
                if (p != own)
                {
                    s.name = "[Shared] " + s.name;
                    LogLine("SLOTS shared read slot=%d path=%s", i, p.string().c_str());
                }
                if (s.name.size() > 27)
                    s.name.resize(27);
                WIN32_FILE_ATTRIBUTE_DATA info{};
                FILETIME local{};
                SYSTEMTIME time{};
                if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &info) &&
                    FileTimeToLocalFileTime(&info.ftLastWriteTime, &local) && FileTimeToSystemTime(&local, &time))
                {
                    char monthKey[16], date[70];
                    snprintf(monthKey, sizeof monthKey, "MONTH%u", unsigned(time.wMonth));
                    const char* month = reinterpret_cast<const char*(__thiscall*)(void*, const char*)>(
                        sa::addr::GetText)(reinterpret_cast<void*>(sa::addr::TheText), monthKey);
                    snprintf(date, sizeof date, "%02u %.18s %04u %02u:%02u:%02u", unsigned(time.wDay),
                             month ? month : "", unsigned(time.wYear), unsigned(time.wHour),
                             unsigned(time.wMinute), unsigned(time.wSecond));
                    s.date = date;
                }
                s.ok = true;
            }
            catch (...)
            {
                s.exists = true;
                s.name = "Invalid Stories save";
            }
        }
    }

    void CMenuManager::Open(int target)
    {
        if (target == 16)
            m_Story = lcsSelected ? eStory::LCS : eStory::VCS;
        m_nPage = target;
        m_nSlot = 1;
        m_Step = List;
        if (m_nPage == 16 && CGenericGameStorage::Probe(" -stories-save-resume-"))
            m_bProbeUsed = false;
        m_bYes = false;
        m_nFrames = 0;
        Scan();
        if (m_nPage == 16 && !CGenericGameStorage::ms_Failure.empty())
            m_Step = Failure;
        LogLine("SLOTS open page=%d native=%u title=%d pack=%u", m_nPage, screen, Title(), packId);
    }

    void CMenuManager::Close(bool leave)
    {
        int old = m_nPage;
        m_nPage = 0;
        m_Step = List;
        m_bWaitRelease = true;
        if (old == 16)
        {
            CGenericGameStorage::ms_bFinished = true;
            menu[0x32] = 1; // m_bDontDrawFrontEnd, consumed by CheckForMenuClosing
        }
        else if (leave)
        {
            reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 1);
        }
        LogLine("SLOTS close page=%d leave=%d", old, leave);
    }

    void CMenuManager::Submit()
    {
        auto& s = m_aSlots[m_nSlot - 1];
        try
        {
            const auto local = save::Path(CGenericGameStorage::Directory(), m_nSlot, m_Story);
            const auto& file = m_nPage == 9 ? s.file : local;
            if (s.exists)
            {
                save::Safe(file);
                Require(Hash256(save::Read(file)) == s.digest, "Slot changed");
            }
            if (m_nPage == 16)
            {
                Require(CGenericGameStorage::ms_bSaving && !CGenericGameStorage::ms_PendingWrite.empty(),
                        "No Stories save pending");
                save::Commit(CGenericGameStorage::Directory(), m_nSlot, CGenericGameStorage::ms_PendingWrite,
                             s.exists, m_Story);
                CGenericGameStorage::ms_bCommitted = true;
                m_Step = Done;
            }
            else if (m_nPage == 10)
            {
                save::Erase(CGenericGameStorage::Directory(), m_nSlot, m_Story);
                m_Step = Done;
            }
            else
            {
                auto bytes = save::Read(file);
                save::Unpack(bytes, nullptr, m_Story);
                CGenericGameStorage::ms_PendingLoad = std::move(bytes);
                fromPause = false;
                GetLoadingScreen().Begin(m_Story);
            }
            LogLine("SLOTS success page=%d slot=%d replace=%d", m_nPage, m_nSlot, s.exists);
            if (m_nPage == 9)
            {
                m_Step = List;
                m_bWaitRelease = true;
            }
        }
        catch (const std::exception& e)
        {
            LogLine("SLOTS refused page=%d slot=%d detail=%s", m_nPage, m_nSlot, e.what());
            m_Step = Failure;
        }
    }

    void CMenuManager::Act(int k)
    {
        if (m_Step == Done || m_Step == Failure)
        {
            if (k == VK_RETURN || k == VK_ESCAPE)
            {
                if (m_nPage == 16 && (m_Step == Done || !CGenericGameStorage::ms_Failure.empty()))
                    Close(true);
                else
                {
                    Scan();
                    m_Step = List;
                }
            }
            return;
        }
        if (m_Step == Confirm)
        {
            if (k == VK_ESCAPE)
                m_Step = List;
            if (k == VK_UP || k == VK_DOWN || k == VK_LEFT || k == VK_RIGHT)
                m_bYes = !m_bYes;
            if (k == VK_RETURN)
            {
                if (m_bYes)
                    Submit();
                else
                    m_Step = List;
            }
            return;
        }
        if (k == VK_ESCAPE)
        {
            Close(true);
            return;
        }
        if (m_nPage != 16 && (k == VK_LEFT || k == VK_RIGHT || k == VK_TAB))
        {
            if (!selectorBound && k != VK_TAB &&
                ((m_Story == eStory::VCS && k == VK_RIGHT) || (m_Story == eStory::LCS && k == VK_LEFT)))
                SelectTitle(m_Story == eStory::VCS ? CSavePageInput::LCS : CSavePageInput::VCS);
            else if (selectorBound && k != VK_TAB)
                SelectTitle(CSavePageInput::Next(DisplayTitle(), k == VK_LEFT ? -1 : 1));
            else
                Close(false);
            return;
        }
        if (k == VK_UP)
            m_nSlot = m_nSlot == 1 ? 9 : m_nSlot - 1;
        if (k == VK_DOWN)
            m_nSlot = m_nSlot == 9 ? 1 : m_nSlot + 1;
        if (k == VK_RETURN)
        {
            if (m_nSlot == 9)
            {
                Close(true);
                return;
            }
            auto& s = m_aSlots[m_nSlot - 1];
            if (s.exists && !s.ok)
            {
                m_Step = Failure;
                return;
            }
            if (!s.exists && m_nPage != 16)
                return;
            m_bYes = false;
            m_Step = Confirm;
        }
    }

    bool CMenuManager::Process()
    {
        bool entering = m_nLastScreen != screen;
        m_nLastScreen = screen;
        if (menu[0x32] || (!menu[0x5c] && *reinterpret_cast<int*>(sa::addr::GameState) != 7))
        {
            if (m_nPage == 16)
            {
                CGenericGameStorage::ms_bFinished = true;
                m_nPage = 0;
            }
            m_nLastScreen = -1;
            return false;
        }
        if (m_nPage && screen != m_nPage && !(m_nPage == 16 && screen == 22))
        {
            if (m_nPage == 16)
                CGenericGameStorage::ms_bFinished = true;
            m_nPage = 0;
        }
        bool readPage = screen == 9 || screen == 10;
        if (!m_nPage && !readPage && screen != 16 && screen != 22)
            return false;
        int k = 0;
        for (int candidate : {VK_ESCAPE, VK_RETURN, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_TAB})
            if (Down(candidate))
            {
                k = candidate;
                break;
            }
        if (!k)
        {
            auto pad = reinterpret_cast<const int16_t*>(sa::addr::PadState);
            if (pad[8] || pad[1] < -64)
                k = VK_UP;
            else if (pad[9] || pad[1] > 64)
                k = VK_DOWN;
            else if (pad[10] || pad[0] < -64)
                k = VK_LEFT;
            else if (pad[11] || pad[0] > 64)
                k = VK_RIGHT;
            else if (pad[16])
                k = VK_RETURN;
            else if (pad[15] || pad[17])
                k = VK_ESCAPE;
        }
        if (m_nPage && !k && Down(VK_RBUTTON))
            k = VK_ESCAPE;
        int edge = k != m_nLastKey ? k : 0;
        if (entering)
            m_Mouse.Reset(Down(VK_LBUTTON));
        m_nLastKey = k;
        if (m_bWaitRelease)
        {
            m_bWaitRelease = k != 0;
            return true;
        }
        if ((m_nPage || readPage) && Pointer(edge))
            return true;
        if (!m_nPage)
        {
            if ((screen == 16 || screen == 22) && booted)
            {
                if (CGenericGameStorage::ms_bSaving && !CGenericGameStorage::ms_bFinished)
                    Open(16);
                else
                    menu[0x32] = 1;
                return true;
            }
            if (!readPage)
                return false;
            if (entering)
                m_nNativeFrames = 0;
            if (++m_nNativeFrames == 12)
            {
                LogLine("SLOTS native title=%d screen=%d", Title(), screen);
                if (!m_bProbeUsed && CGenericGameStorage::Probe(" -stories-save-"))
                    edge = VK_LEFT;
            }
            if (!m_bProbeUsed && m_nNativeFrames == 24 && CGenericGameStorage::Probe(" -stories-save-"))
                edge = VK_TAB;
            if ((entering && booted) || edge == VK_TAB || (edge == VK_LEFT && Title() == 0) ||
                (edge == VK_RIGHT && Title() == 2) ||
                (!selectorBound && (edge == VK_LEFT || edge == VK_RIGHT)))
            {
                const bool probe = CGenericGameStorage::Probe(" -stories-save-");
                const bool liberty = probe ? CGenericGameStorage::Probe(" -stories-lcs-story")
                                           : (entering && booted) ? lcsSelected : edge == VK_LEFT;
                m_Story = liberty ? eStory::LCS : eStory::VCS;
                Open(screen);
                return true;
            }
            return false;
        }
        ++m_nFrames;
        if (!m_bProbeUsed && (CGenericGameStorage::Probe(" -stories-save-store") ||
                              CGenericGameStorage::Probe(" -stories-save-resume") ||
                              CGenericGameStorage::Probe(" -stories-save-delete") ||
                              (m_nPage == 9 && CGenericGameStorage::Probe(" -stories-save-reload"))))
        {
            if ((m_nFrames == 40 && m_nPage == 9) || m_nFrames == 60)
                m_bProbeUsed = true;
            if (m_nFrames >= 10 && m_nFrames < 17 && !CGenericGameStorage::Probe(" -stories-save-reload"))
                edge = VK_DOWN;
            if (m_nPage == 16 && m_nFrames == 20 && CGenericGameStorage::Probe(" -stories-save-resume-cancel"))
            {
                m_bProbeUsed = true;
                edge = VK_ESCAPE;
            }
            if (m_nFrames == 24)
                edge = VK_RETURN;
            if (m_nFrames == 32)
                edge = VK_DOWN;
            if (m_nFrames == 40 || m_nFrames == 60)
                edge = VK_RETURN;
        }
        if (edge)
            Act(edge);
        return true;
    }

    CMenuManager& Slots()
    {
        static auto* value = new CMenuManager();
        return *value;
    }
    using Label = const char*(__cdecl*)(const char*);
    static Label originalTitle = nullptr;
    static bool drawingStories = false;
    const char* __cdecl TitleText(const char* key)
    {
        return drawingStories ? (Slots().m_Story == eStory::VCS ? "VCS" : "LCS") : originalTitle(key);
    }
    using DrawSelector = void(__cdecl*)(const char*, const void*, int, int, float, float);
    static void __cdecl DrawSaveSelector(const char* label, const void* colour, int count, int active, float left,
                                         float right)
    {
        const bool carousel = (screen == 9 || screen == 10) && count == 3;
        if (carousel)
        {
            count = CSavePageInput::Count;
            if (drawingStories)
                active = Slots().DisplayTitle();
        }
        reinterpret_cast<DrawSelector>(salfBase + salf::offset::DrawSelector)(label, colour, count, active, left,
                                                                              right);
        if (carousel && label)
        {
            const float height = float(*reinterpret_cast<int*>(sa::addr::ScreenHeight));
            if (height > 0.f)
            {
                const float width = reinterpret_cast<float(__cdecl*)(const char*, bool, bool)>(
                    salfBase + salf::offset::TitleWidth)(label, true, false);
                Slots().m_fArrowX = 11.5f + width * 224.f / height;
            }
        }
    }

    // Resolve the prompt at the original menu's text lookup. The full English
    // instructions overlap SALF's centered title at 4:3. Keep both native fields.
    using Lookup = const char*(__thiscall*)(void*, const char*);
    static Lookup originalPrompt = nullptr;
    const char* __fastcall MenuPrompt(void* text, void*, const char* key)
    {
        if (drawingStories && Slots().m_Step == CMenuManager::List)
        {
            if (Slots().m_nPage == 16)
                key = "FET_SG";
            if (Slots().m_nPage == 10)
                key = "FES_DEL";
        }
        return originalPrompt(text, key);
    }
    void BindNativeSlots()
    {
        auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
        if (!base || !DirectsTo(base + salf::offset::TitleTextCall, base + salf::offset::TitleText))
            return;
        salfBase = base;
        if (!salf::Enabled("SavePages"))
            return;
        originalTitle = reinterpret_cast<Label>(base + salf::offset::TitleText);
        Branch(base + salf::offset::TitleTextCall, uintptr_t(&TitleText), 0xe8);
        // Change the draw arguments only. There is no spare slot in SALF's
        // three-element title array. Its next field is the native page count.
        if (DirectsTo(base + salf::offset::DrawSelectorCall, base + salf::offset::DrawSelector) &&
            DirectsTo(base + salf::offset::SetTitleCall, base + salf::offset::SetTitle) &&
            DirectsTo(base + salf::offset::RefreshSlotsCall, base + salf::offset::RefreshSlots) &&
            DirectsTo(base + salf::offset::MenuPageCall, base + salf::offset::MenuPage) &&
            DirectsTo(base + salf::offset::PreparePageCall, base + salf::offset::PreparePage) &&
            DirectsTo(base + salf::offset::TitleWidthCall, base + salf::offset::TitleWidth))
        {
            Branch(base + salf::offset::DrawSelectorCall, uintptr_t(&DrawSaveSelector), 0xe8);
            selectorBound = true;
            LogLine("SLOTS five-title selector installed");
        }
        // SALF uses its own copy of the first row, independent of SA's aScreens.
        if (DirectsTo(base + salf::offset::PromptCall, base + salf::offset::LookupPrompt))
        {
            originalPrompt = reinterpret_cast<Lookup>(base + salf::offset::LookupPrompt);
            Branch(base + salf::offset::PromptCall, uintptr_t(&MenuPrompt), 0xe8);
        }
    }
    // SALF redirects the three original slot buffers to 13-entry copies, including
    // the autosave and title-specific entries. Substitute display data only for the
    // duration of the original draw call. Keep SALF's layout and fonts.
    template <int N> class CMenuSlots
    {
    public:
        int state[N];
        char name[N][260];
        char date[N][70];
        void Exchange(int* flags, char* names, char* dates)
        {
            auto swap = [](void* a, void* b, size_t n)
            {
                auto x = static_cast<u8*>(a), y = static_cast<u8*>(b);
                std::swap_ranges(x, x + n, y);
            };
            swap(state, flags, sizeof state);
            swap(name, names, sizeof name);
            swap(date, dates, sizeof date);
        }
    };
    void CMenuManager::Native(MenuCallback draw, void* self)
    {
        const auto oldScreen = screen, oldSlot = menu[0x15f];
        int oldRow = row;
        auto fill = [&](auto& data)
        {
            std::fill(std::begin(data.state), std::end(data.state), 1);
            for (int i = 0; i < 8; i++)
            {
                auto& s = m_aSlots[i];
                if (!s.exists)
                    continue;
                data.state[i] = s.ok ? 0 : 2;
                strncpy(data.name[i], s.name.c_str(), sizeof data.name[i] - 1);
                strncpy(data.date[i], s.date.c_str(), sizeof data.date[i] - 1);
            }
        };
        CMenuSlots<8> sa{};
        fill(sa);
        CMenuSlots<8> salf{};
        fill(salf);
        int autosave = 1;
        auto swap = [&]
        {
            sa.Exchange(reinterpret_cast<int*>(sa::addr::SlotStates), reinterpret_cast<char*>(sa::addr::SaveNames),
                        reinterpret_cast<char*>(sa::addr::SaveDates));
            if (selectorBound)
                salf.Exchange(reinterpret_cast<int*>(salfBase + salf::offset::SlotStates),
                              reinterpret_cast<char*>(salfBase + salf::offset::SaveNames),
                              reinterpret_cast<char*>(salfBase + salf::offset::SaveDates));
            if (selectorBound && m_nPage != 16)
                std::swap(autosave, reinterpret_cast<int*>(salfBase + salf::offset::SlotStates)[9]);
        };
        screen = u8(DisplayPage());
        row = m_Step == List                ? (m_nSlot == 9 ? CSavePageInput::BackRow(Entries(m_nPage)) : m_nSlot)
              : m_Step == Confirm && m_bYes ? 2
                                            : 1;
        menu[0x15f] = u8(std::min(8, m_nSlot) - 1);
        int* selection = nullptr;
        int oldSelection = 0;
        if (selectorBound && m_Step == List &&
            reinterpret_cast<bool(__cdecl*)(void*)>(salfBase + salf::offset::PreparePage)(menu))
        {
            selection = reinterpret_cast<int*>(salfBase + salf::offset::SelectedRow);
            oldSelection = *selection;
            *selection = m_nSlot == 9 && row == 11 ? 9 : m_nSlot - 1;
        }
        swap();
        drawingStories = true;
        draw(self);
        drawingStories = false;
        swap();
        if (selection)
            *selection = oldSelection;
        screen = oldScreen;
        row = oldRow;
        menu[0x15f] = oldSlot;
    }

} // namespace stories::host::setup

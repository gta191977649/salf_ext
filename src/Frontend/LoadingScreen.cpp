#include "Frontend/LoadingScreen.h"
#include "Core/Game.h"
#include "Frontend/Frontend.h"
#include "Installer/TextureConverter.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/MissionPack.h"
#include "Installer/DiscConversion.h"
#include "Installer/LcsInstaller.h"
#include "Platform/SA/Addresses.h"
#include "Debug/Probe.h"
#include "Debug/DebugLog.h"
namespace stories::host::setup
{
    void CLoadingScreen::ReleaseSplashes()
    {
        if (!m_nFirstSplash)
            return;
        for (auto& item : m_Splashes)
        {
            if (item.dictionary)
                reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::DestroyTxd)(item.dictionary);
            item = {};
        }
        m_nFirstSplash = 0;
    }

    void* CLoadingScreen::SplashTexture(unsigned slot)
    {
        if (slot >= m_Splashes.size())
            return nullptr;
        auto& item = m_Splashes[slot];
        if (item.tried)
            return item.texture;
        item.tried = true;
        if (!m_nFirstSplash)
            m_nFirstSplash = 1 + GetTickCount() % (install::SplashCount - 1);
        auto index = slot ? 1 + (m_nFirstSplash + slot - 2) % (install::SplashCount - 1) : 0;
        auto name = "loadsc" + std::to_string(index);
        try
        {
            auto file = name + ".txd";
            auto path = m_Root / "txd" / file;
            if (selected)
                if (auto mod = activeMods.find(file); mod != activeMods.end())
                    path = fs::path(CFileMgr::Lab) / mod->second;
            item.dictionary = LoadDictionary(path);
            if (item.dictionary)
                item.texture = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(sa::addr::FindTexture)(
                    item.dictionary, name.c_str());
            LogLine("SPLASH slot=%u file=%s selected=%d loaded=%d", slot, file.c_str(), selected, !!item.texture);
        }
        catch (const std::exception& e)
        {
            LogLine("SPLASH fallback %s", e.what());
        }
        return item.texture;
    }

    // The first draw and both halves of a cross-fade receive the original
    // rectangle and RGBA. SA retains ownership of its own seven sprites.
    static void __fastcall DrawSplash(void* sprite, void*, const void* rect, const u32* colour)
    {
        auto draw = reinterpret_cast<void(__thiscall*)(void*, const void*, const u32*)>(sa::addr::DrawSpriteRect);
        const auto slot = unsigned((uintptr_t(sprite) - sa::addr::SplashSprites) / sizeof(void*));
        // SALF owns the shared startup screen, even when logo cards are skipped.
        const bool vcsActive = selected && packId == vcsPack;
        // 0530 concerns transitions in an existing VCS world only.
        if (vcsActive && Current() && !Current()->m_bStopped && Current()->m_pWorld &&
            Current()->m_pWorld->m_bHandedOff && Current()->m_pWorld->m_nDisableSplashOwner)
            return;
        void* texture = vcsActive ? GetLoadingScreen().SplashTexture(slot) : nullptr;
        draw(texture ? &texture : sprite, rect, colour);
        if (probe::enabled && (texture || (!vcsActive && slot == 0)) && CFileMgr::HasArgument(" -stories-menu-test") &&
            (*colour >> 24) == 255)
        {
            static unsigned captured = 0;
            unsigned bit = 1u << (slot + (vcsActive ? 8 : 0));
            if (!(captured & bit))
            {
                captured |= bit;
                LogLine("TEST splash slot=%u source=%s pack=%u", slot, texture ? "VCS" : "native", packId);
                SnapMenu((vcsActive ? 620100 : 620000) + slot);
            }
        }
    }

    void CLoadingScreen::InstallSplashDraw()
    {
        for (auto site : sa::addr::SplashDrawCalls)
            if (!DirectsTo(site, sa::addr::DrawSpriteRect))
            {
                LogLine("SPLASH native draw changed at %08x", unsigned(site));
                return;
            }
        for (auto site : sa::addr::SplashDrawCalls)
            Branch(site, uintptr_t(&DrawSplash), 0xe8);
    }

    void CLoadingScreen::Release()
    {
        if (m_pTexture)
        {
            m_pTexture->Release();
            m_pTexture = nullptr;
        }
        std::lock_guard guard(m_Lock);
        Bytes().swap(m_Pixels);
    }

    void CLoadingScreen::Backdrop(IDirect3DDevice9* dev, float w, float h)
    {
        if (!m_pTexture)
        {
            std::lock_guard guard(m_Lock);
            if (m_Pixels.size() != 512 * 512 * 4)
                return;
            if (FAILED(dev->CreateTexture(512, 512, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &m_pTexture, nullptr)))
                return;
            D3DLOCKED_RECT rect{};
            if (FAILED(m_pTexture->LockRect(0, &rect, nullptr, 0)))
            {
                m_pTexture->Release();
                m_pTexture = nullptr;
                return;
            }
            for (int i = 0; i < 512; i++)
                memcpy((char*)rect.pBits + i * rect.Pitch, m_Pixels.data() + 2048 * i, 2048);
            m_pTexture->UnlockRect(0);
        }
        IDirect3DStateBlock9* saved = nullptr;
        if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &saved)))
            return;
        struct Vertex
        {
            float x, y, z, rhw;
            DWORD color;
            float u, v;
        };
        const float width = std::max(w, h * 4 / 3), height = width * .75f;
        const float x = (w - width) * .5f - .5f, y = (h - height) * .5f - .5f;
        Vertex quad[] = {{x, y, 0, 1, 0xffffffff, 0, 0},
                         {x + width, y, 0, 1, 0xffffffff, 1, 0},
                         {x, y + height, 0, 1, 0xff333333, 0, 1},
                         {x + width, y + height, 0, 1, 0xff333333, 1, 1}};
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(nullptr);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        dev->SetTexture(0, m_pTexture);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex));
        saved->Apply();
        saved->Release();
    }

    void CLoadingScreen::Update(std::string message, int value)
    {
        std::lock_guard guard(m_Lock);
        if (m_Label != message)
            LogLine("INSTALL %d%% %s", value, message.c_str());
        m_Label = std::move(message);
        m_nPercent = value;
    }

    void CLoadingScreen::WatchInstallation()
    {
        m_VerifiedRoot = m_Root;
        auto changes = FindFirstChangeNotificationW(m_Root.c_str(), TRUE,
                                                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                                        FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE |
                                                        FILE_NOTIFY_CHANGE_ATTRIBUTES);
        m_Changes.reset(changes == INVALID_HANDLE_VALUE ? nullptr : changes);
    }

    bool CLoadingScreen::CanReuseInstallation()
    {
        if (m_Changes && m_VerifiedRoot == m_Root && WaitForSingleObject(m_Changes.get(), 0) == WAIT_TIMEOUT)
        {
            LogLine("INSTALL session cache hit");
            return true;
        }
        m_Changes.reset();
        if (!install::VerifiedInstallUnchanged(m_Root))
            return false;
        LogLine("INSTALL published receipt unchanged");
        return true;
    }

    void CLoadingScreen::BeginLcs(bool diagnostic, bool consent)
    {
        if (m_Phase != Idle)
            return;
        m_Story = eStory::LCS;
        m_bDiagnostic = diagnostic;
        m_bHeld = true;
        m_bNeedsConsent = m_bOpcodes = m_bF10 = false;
        m_Cancel = false;
        m_Lines.clear();
        m_Result.clear();
        m_Image.reset();
        if (booted || selected || *reinterpret_cast<int*>(sa::addr::GameState) != 7)
        {
            Update("Select LCS from the main menu", 0);
            m_Phase = Error;
            return;
        }
        Update("Checking Liberty City Stories", 0);
        m_Phase = Working;
        // Only one request can own the loading screen. Join it before accepting any other title.
        try
        {
            m_aThread = std::thread([this, consent]
            {
                try
                {
                    const fs::path root(CFileMgr::LcsGame);
                    auto cache = root / "data";
                    auto image = std::make_unique<scm::CScriptImage>();
                    if (m_bDiagnostic)
                    {
                        if (!fs::is_regular_file(cache / "main.scm"))
                            cache = fs::path(CFileMgr::Build) / "disc/lcs";
                    }
                    else
                    {
                        install::CGameInstaller installer(
                            root, [this](const auto& label, uint64_t done, uint64_t total)
                            { Update(label, int(done * 98 / std::max<uint64_t>(1, total))); },
                            [this] { return m_Cancel.load(); });
                        installer.m_bConsent = consent;
                        installer.m_Background = [this](Bytes pixels)
                        {
                            std::lock_guard guard(m_Lock);
                            m_Pixels = std::move(pixels);
                            LogLine("LCS SPLASH loadsc1 pixels=%u", unsigned(m_Pixels.size()));
                        };
                        install::InstallLcs(installer);
                        LogLine("LCS INSTALL verified=%u written=%u reused=%u root=%s", installer.m_nVerifiedMembers,
                                installer.m_nWritten, installer.m_nReused, CFileMgr::LcsGame);
                    }
                    Update("Validating LCS script", 99);
                    image->Load(cache, !m_bDiagnostic, eStory::LCS);
                    m_Image = std::move(image);
                    m_Phase = m_Cancel ? Cancelled : Complete;
                }
                catch (const install::Cancelled&)
                {
                    m_Phase = Cancelled;
                }
                catch (const std::exception& e)
                {
                    m_bNeedsConsent = strncmp(e.what(), "Backup required", 15) == 0;
                    LogLine("LCS INSTALL error %s", e.what());
                    Update(e.what(), 0);
                    m_Phase = Error;
                }
            });
        }
        catch (const std::exception& e)
        {
            Update(e.what(), 0);
            m_Phase = Error;
        }
    }

    void CLoadingScreen::Begin(bool consent)
    {
        if (m_Phase != Idle)
            return;
        m_Story = eStory::VCS;
        m_bDiagnostic = false;
        if (!booted)
            debug::CDebugLog::Enable(CFileMgr::HasArgument(" -stories-debug"));
        m_bHeld = true;
        m_bNeedsConsent = false;
        m_Cancel = false;
        m_Phase = Working;
        Update("Loading Vice City Stories", 0);
        try
        {
            m_NextMods.clear();
            auto choices = install::GetOverrides();
            LogLine("MODLOADER present=%d plugin=%d selected=%u", GetModuleHandleA("modloader.asi") != nullptr,
                    GetModuleHandleA("vcs.modloader.dll") != nullptr, unsigned(choices.size()));
            m_aThread = std::thread(
                [this, consent, choices = std::move(choices)]()
                {
                    try
                    {
                        if (consent || !CanReuseInstallation())
                        {
                            m_Changes.reset();
                            try
                            {
                                const auto cached = m_Root / "txd/loadsc0.txd";
                                if (fs::is_regular_file(cached) && fs::file_size(cached) == 1048576 + 168)
                                {
                                    auto data = install::SmallFile(cached);
                                    if (install::Word(data, 0) == 22 && install::Word(data, 140) == 1048576)
                                    {
                                        std::lock_guard guard(m_Lock);
                                        m_Pixels.assign(data.begin() + 144, data.begin() + 144 + 1048576);
                                    }
                                }
                            }
                            catch (const std::exception& e)
                            {
                                LogLine("INSTALL splash unavailable %s", e.what());
                            }
                            install::CGameInstaller core(
                                m_Root, [this](const auto& name, uint64_t n, uint64_t total)
                                { Update(name, int(n * 100 / std::max<uint64_t>(total, 1))); },
                                [this]() { return m_Cancel.load(); });
                            core.m_Background = [this](Bytes rgba)
                            {
                                std::lock_guard guard(m_Lock);
                                m_Pixels = std::move(rgba);
                                LogLine("INSTALL splash decoded %u bytes", unsigned(m_Pixels.size()));
                            };
                            core.m_Host = m_Root.parent_path().parent_path();
                            core.m_bConsent = consent;
                            core.Install();
                            LogLine("INSTALL core ready written=%u reused=%u", core.m_nWritten, core.m_nReused);
                            LogLine("INSTALL verified %u IMG members", core.m_nVerifiedMembers);
                        }
                        install::PrepareMissionPack(m_Root.parent_path().parent_path() / "userfiles");
                        if (!choices.empty())
                        {
                            Update("Loading VCS mods", 99);
                            auto game = m_Root.parent_path().parent_path();
                            auto files = install::Resolve(game, choices);
                            auto palette = files.extract("timecyc.dat");
                            m_NextMods = install::MountOverrides(m_Root, files, [](const auto& s)
                                                                 { LogLine("MOD %s", s.c_str()); });
                            if (!palette.empty())
                            {
                                auto path = game / palette.mapped();
                                CTimeCycle().LoadTimeCycle(path);
                                m_NextMods["timecyc.dat"] = path.string();
                            }
                            for (auto& [name, path] : m_NextMods)
                                LogLine("MOD %s <- %s", name.c_str(), path.c_str());
                        }
                        m_Phase = Complete;
                    }
                    catch (const install::Cancelled&)
                    {
                        m_Phase = Cancelled;
                    }
                    catch (const std::exception& e)
                    {
                        m_bNeedsConsent = strncmp(e.what(), "Backup required", 15) == 0;
                        if (!m_bNeedsConsent)
                            debug::CDebugLog::Error(e.what());
                        Update(e.what(), 0);
                        m_Phase = Error;
                    }
                });
        }
        catch (...)
        {
            debug::CDebugLog::Error("Unable to start the installer");
            Update("Unable to start the installer", 0);
            m_Phase = Error;
        }
    }

    CLoadingScreen& GetLoadingScreen()
    {
        static auto* j = new CLoadingScreen;
        return *j;
    }
} // namespace stories::host::setup

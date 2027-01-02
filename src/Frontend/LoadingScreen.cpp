#include "Installer/PackageLocator.h"
#include "Core/GameResources.h"
#include "Frontend/LoadingScreen.h"
#include "Core/Game.h"
#include "SaveGame/GenericGameStorage.h"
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
        const unsigned count = m_Story == eStory::LCS ? 4u : install::SplashCount;
        if (!m_nFirstSplash)
            m_nFirstSplash = 1 + GetTickCount() % (count - 1);
        const auto index = slot ? 1 + (m_nFirstSplash + slot - 2) % (count - 1) : 0;
        auto name = "loadsc" + std::to_string(index);
        try
        {
            auto file = name + ".txd";
            auto path = ResourcePath("SPLASHES") / file;
            if (m_Story == eStory::VCS && selected)
                if (auto mod = activeMods.find(file); mod != activeMods.end())
                    path = fs::path(CFileMgr::Lab) / mod->second;
            item.dictionary = LoadDictionary(path);
            if (item.dictionary)
                item.texture = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(sa::addr::FindTexture)(
                    item.dictionary, name.c_str());
            LogLine("SPLASH slot=%u file=%s selected=%d loaded=%d root=%s", slot, file.c_str(),
                    selected || lcsSelected, !!item.texture, m_Root.string().c_str());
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
        // SA draws both loading progress and fades without returning to its
        // window loop. Service sent messages, leaving the entire posted queue
        // (including input, WM_CLOSE and WM_QUIT) for the normal loop.
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);

        auto draw = reinterpret_cast<void(__thiscall*)(void*, const void*, const u32*)>(sa::addr::DrawSpriteRect);
        const auto slot = unsigned((uintptr_t(sprite) - sa::addr::SplashSprites) / sizeof(void*));
        // SALF owns the shared startup screen, even when logo cards are skipped.
        const bool vcsActive = selected && packId == vcsPack;
        const bool lcsActive = lcsSelected && packId == lcsPack;
        // 0530 concerns transitions in an existing VCS world only.
        if (vcsActive && Current() && !Current()->m_bStopped && Current()->m_pWorld &&
            Current()->m_pWorld->m_bHandedOff && Current()->m_pWorld->m_nDisableSplashOwner)
            return;
        void* texture = (vcsActive || lcsActive) ? GetLoadingScreen().SplashTexture(slot) : nullptr;
        draw(texture ? &texture : sprite, rect, colour);
        if (probe::enabled && (texture || (!vcsActive && slot == 0)) &&
            CFileMgr::HasArgument(" -stories-menu-test") && (*colour >> 24) == 255)
        {
            static unsigned captured = 0;
            if (slot >= 7)
                return;
            unsigned bit = 1u << (slot + (lcsActive ? 16 : vcsActive ? 8 : 0));
            if (!(captured & bit))
            {
                captured |= bit;
                LogLine("TEST splash slot=%u source=%s pack=%u", slot,
                        texture ? (lcsActive ? "LCS" : "VCS") : "native", packId);
                SnapMenu((lcsActive ? 620200 : vcsActive ? 620100 : 620000) + slot);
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

    void CLoadingScreen::Shutdown()
    {
        m_Cancel = true;
        if (m_aThread.joinable())
        {
            // The worker can still inspect the mounted package and publish staging files.
            // Service sent window messages without dispatching queued input during rollback.
            while (m_Phase == Working || m_Phase == Checking)
            {
                MSG message{};
                PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
                Sleep(10);
            }
            m_aThread.join();
        }
        Release();
        ReleaseSplashes();
        m_Changes.reset();
        DiscardCandidate();
        m_Phase = Idle;
    }

    void CLoadingScreen::DiscardCandidate()
    {
        m_Image.reset();
        m_Candidate.reset();
        m_NextMods.clear();
        m_Source.clear();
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
        // Match the full-screen SA splash rectangle. Cropping a 4:3 quad on
        // widescreen puts the lower part of the title under the progress band.
        constexpr float x = -.5f, y = -.5f;
        const float width = w, height = h;
        Vertex quad[] = {{x, y, 0, 1, 0xffffffff, 0, 0},
                         {x + width, y, 0, 1, 0xffffffff, 1, 0},
                         {x, y + height, 0, 1, 0xffffffff, 0, 1},
                         {x + width, y + height, 0, 1, 0xffffffff, 1, 1}};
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
        if (!(m_Story == eStory::LCS ? install::VerifiedLcsInstallUnchanged(m_Root)
                                     : install::VerifiedInstallUnchanged(m_Root)))
            return false;
        LogLine("INSTALL published receipt unchanged");
        return true;
    }

    void CLoadingScreen::Install(bool consent)
    {
        m_Changes.reset();
        const bool lcs = m_Story == eStory::LCS;
        install::CGameInstaller task(
            m_Root, [this](const auto& label, uint64_t done, uint64_t total)
            { Update(label, int(done * 100 / std::max<uint64_t>(total, 1))); },
            [this] { return m_Cancel.load(); });
        if (!lcs)
            task.m_Host = m_Root.parent_path().parent_path();
        task.m_SourcePath = m_Source;
        task.m_bConsent = consent;
        task.m_Background = [this, lcs](Bytes pixels)
        {
            std::lock_guard guard(m_Lock);
            m_Pixels = std::move(pixels);
            LogLine(lcs ? "LCS SPLASH loadsc1 pixels=%u" : "INSTALL splash decoded %u bytes",
                    unsigned(m_Pixels.size()));
        };
        if (lcs)
        {
            install::InstallLcs(task, CFileMgr::MultiInstance);
            LogLine("LCS INSTALL verified=%u written=%u reused=%u root=%s", task.m_nVerifiedMembers,
                    task.m_nWritten, task.m_nReused, m_Root.string().c_str());
        }
        else
        {
            if (CFileMgr::MultiInstance)
            {
                task.Report("Verifying installed files");
                Require(install::Ready(m_Root, task.m_Cancelled), "Repair VCS in the main sandbox first");
                task.m_nVerifiedMembers = install::ValidateRuntimeFiles(m_Root);
            }
            else
                task.Install();
            LogLine("INSTALL core ready written=%u reused=%u", task.m_nWritten, task.m_nReused);
            LogLine("INSTALL verified %u IMG members", task.m_nVerifiedMembers);
        }
    }

    void CLoadingScreen::PrepareLcs(bool story)
    {
        if (story)
            install::PrepareLcsBootstrap(CFileMgr::Profile, m_Candidate->m_Manifest.Get("BOOT_SCM").absolute,
                                         m_Candidate->m_Manifest.Get("BOOT_TEXT").absolute);
        auto image = std::make_unique<scm::CScriptImage>();
        if (m_bDiagnostic)
        {
            const auto fixture = fs::path(CFileMgr::Build) / "disc/lcs";
            if (fs::is_regular_file(fixture / "main.scm"))
                image->Load(fixture, false, eStory::LCS);
            else
            {
                const auto root = install::CPackageLocator::Find(CFileMgr::Lab, eStory::LCS);
                const auto manifest = CResourceManifest::Load(root, eStory::LCS);
                image->LoadFiles(manifest.Get("MAIN_SCM").absolute, {}, false, eStory::LCS);
            }
        }
        else
        {
            const auto& manifest = m_Candidate->m_Manifest;
            image->LoadFiles(manifest.Get("MAIN_SCM").absolute, manifest.Get("MISSION_INDEX").absolute, true,
                             eStory::LCS);
        }
        m_Image = std::move(image);
    }

    void CLoadingScreen::PrepareResources(const install::Folders& choices, bool consent)
    {
        const auto game = m_Root.parent_path().parent_path();
        if (m_Story == eStory::VCS)
            install::PrepareMissionPack(CFileMgr::Profile);
        install::CPackageLocator::Publish(
            m_Root, m_Story,
            [this]
            {
                if (m_Cancel)
                    throw install::Cancelled();
            },
            consent, CFileMgr::MultiInstance, m_Source);
        m_Candidate = std::make_unique<CGameResources>(m_Root, m_Story);
        Require(!m_Candidate->m_Bindings.m_bExtended || SupportsExtendedModels(),
                "This Stories package requires a compatible extended model table and path streaming range");
        auto& manifest = m_Candidate->m_Manifest;
        {
            Update("Loading Stories map and mods", 99);
            auto files = install::Resolve(game, choices, *m_Candidate);
            auto palette = files.extract("timecyc.dat");
            m_NextMods =
                install::MountOverrides(*m_Candidate, files, [](const auto& s) { LogLine("MOD %s", s.c_str()); });
            if (!palette.empty())
            {
                auto path = game / palette.mapped();
                CTimeCycle().LoadTimeCycle(path, m_Story);
                m_NextMods["timecyc.dat"] = path.string();
            }
            for (auto& [name, path] : m_NextMods)
                LogLine("MOD %s <- %s", name.c_str(), path.c_str());
        }
        LogLine("MANIFEST title=%s list=%s IMG=%u IDE=%u IPL=%u script=%s", m_Story == eStory::VCS ? "VCS" : "LCS",
                manifest.Get("WORLD").engine.c_str(), unsigned(manifest.m_Archives.size()),
                unsigned(manifest.m_Definitions.size()), manifest.m_nPlacements,
                manifest.Get("MAIN_SCM").engine.c_str());
        for (const auto& img : manifest.m_Archives)
            LogLine("MANIFEST line=%u IMG %s bind=%s", unsigned(img.line), img.path.engine.c_str(),
                    img.role.c_str());
        if (m_Story == eStory::VCS)
        {
            scm::CScriptImage check;
            check.LoadFiles(manifest.Get("MAIN_SCM").absolute, manifest.Get("MISSION_INDEX").absolute, true,
                            m_Story);
        }
    }

    bool CLoadingScreen::Preflight()
    {
        using namespace install;
        const bool lcs = m_Story == eStory::LCS;
        const fs::path host = CFileMgr::Lab;
        m_Root = CPackageLocator::Find(host, m_Story, true, true);
        const auto cancelled = [this] { return m_Cancel.load(); };
        bool ready = false;
        if (!m_Root.empty())
        {
            ready = CanReuseInstallation();
            if (!ready && lcs)
            {
                CGameInstaller check(m_Root, {}, cancelled);
                ready = LcsReady(check);
            }
            else if (!ready)
                ready = Ready(m_Root, cancelled);
            ready = ready && CPackageLocator::Published(m_Root, m_Story, cancelled);
            // Keep verified older installs playable until the original facial rigs are available.
            if (ready && !lcs && !CFileMgr::MultiInstance && NeedsFaceUpgrade(m_Root) && m_Source.empty())
                m_Source = CPackageLocator::Disc(m_Root, m_Story);
        }
        if (!ready && !CFileMgr::MultiInstance)
        {
            const auto status = CPackageLocator::CheckDisc(host, m_Story, m_Root, m_Source, cancelled);
            if (status != eDiscStatus::Valid)
            {
                m_Message.Show(
                    status == eDiscStatus::Invalid ? eStoriesMessage::Invalid : eStoriesMessage::Missing, lcs);
                return false;
            }
        }
        LogLine("STORIES checked title=%s installed=%d source=%d", lcs ? "LCS" : "VCS", int(ready),
                int(!m_Source.empty()));
        if (!m_bAcknowledged && !m_bAudit)
        {
            m_Message.Show(eStoriesMessage::Disclaimer, lcs);
            return false;
        }
        return true;
    }

    bool CLoadingScreen::ProcessMessage()
    {
        if (m_aThread.joinable())
            m_aThread.join();
        if (m_Cancel)
            return false;
        const auto action = m_Message.Process();
        if (action == eStoriesAction::None)
            return true;
        if (action == eStoriesAction::Back)
        {
            LogLine("STORIES back");
            return false;
        }
        if (action == eStoriesAction::Browse)
        {
            auto path = m_Message.Browse();
            if (path.empty())
            {
                LogLine("STORIES browse cancelled");
                return true;
            }
            LogLine("STORIES browse selected");
            m_Source = std::move(path);
        }
        else
        {
            m_bAcknowledged = true;
            LogLine("STORIES acknowledged");
        }
        m_Phase = Idle;
        Continue(action == eStoriesAction::Acknowledge);
        return true;
    }

    void CLoadingScreen::Begin(eStory story, bool consent)
    {
        if (m_Phase != Idle)
            return;
        m_Story = story;
        m_bRepair = consent;
        Continue(false);
    }

    void CLoadingScreen::Continue(bool checked)
    {
        ReleaseSplashes();
        const auto story = m_Story;
        const bool consent = m_bRepair;
        const bool lcs = story == eStory::LCS;
        m_Candidate.reset();
        m_bDiagnostic = lcs && CFileMgr::HasArgument(" -stories-lcs-test");
        m_bAudit =
            lcs && CFileMgr::HasArgument(" -stories-lcs-install") && !CFileMgr::HasArgument(" -stories-lcs-story");
        if (!booted)
            debug::CDebugLog::Enable(debug::CDebugMenu::FeedEnabled());
        m_bHeld = true;
        m_bNeedsConsent = m_bOpcodes = m_bF10 = false;
        m_Cancel = false;
        m_Lines.clear();
        m_Result.clear();
        m_Image.reset();
        m_NextMods.clear();
        // The isolated verifier temporarily owns SA statistics. A real MPACK5 start
        // can use the same full world restart as MPACK4.
        if ((m_bDiagnostic || m_bAudit) && (booted || *reinterpret_cast<int*>(sa::addr::GameState) != 7))
        {
            Update("Run the LCS diagnostic from the main menu", 0);
            m_Phase = Error;
            return;
        }
        if (!m_bDiagnostic && !m_bAudit && !SupportsExtendedModels())
        {
            Update("Stories requires SALF 1.0.0 or 1.1.0. Check your installation and restart the game.", 0);
            m_Phase = Error;
            return;
        }
        Update(lcs ? "Loading Liberty City Stories" : "Loading Vice City Stories", 0);
        m_Phase = Checking;
        try
        {
            install::Folders choices;
            {
                choices = install::GetOverrides(lcs);
                LogLine("MODLOADER present=%d plugin=%d selected=%u", GetModuleHandleA("modloader.asi") != nullptr,
                        GetModuleHandleA("vcs.modloader.dll") != nullptr, unsigned(choices.size()));
            }
            m_aThread = std::thread(
                [this, lcs, consent, checked, choices = std::move(choices)]
                {
                    try
                    {
                        if (!m_bDiagnostic)
                        {
                            const auto start = GetTickCount64();
                            if (!checked && !Preflight())
                            {
                                m_Phase = m_Cancel ? Cancelled : Prompt;
                                return;
                            }
                            if (m_Cancel)
                                throw install::Cancelled{};
                            m_Phase = Working;
                            if (!CFileMgr::MultiInstance)
                                install::Directories(m_Root.parent_path().parent_path(),
                                                     fs::path("update") / m_Root.filename());
                            const bool upgrade = !lcs && !m_Source.empty() && install::NeedsFaceUpgrade(m_Root);
                            const bool reuse = !consent && !m_bAudit && !upgrade && CanReuseInstallation();
                            if (!reuse)
                            {
                                if (booted && CGameResources::Current() &&
                                    CGameResources::Active().m_Manifest.m_Root == m_Root)
                                    throw std::runtime_error(
                                        "Return to the main menu before repairing a mounted package");
                                Install(consent);
                            }
                            if (m_Cancel)
                                throw install::Cancelled{};
                            PrepareResources(choices, consent);
                            if (!CGenericGameStorage::ms_PendingLoad.empty())
                                CGenericGameStorage::Validate(CGenericGameStorage::ms_PendingLoad, m_Story);
                            LogLine("INSTALL ready title=%s reuse=%d ms=%llu", lcs ? "LCS" : "VCS", int(reuse),
                                    static_cast<unsigned long long>(GetTickCount64() - start));
                        }
                        if (lcs && !m_Cancel)
                            PrepareLcs(!m_bDiagnostic && !m_bAudit);
                        m_Phase = m_Cancel ? Cancelled : Complete;
                    }
                    catch (const install::Cancelled&)
                    {
                        m_Phase = Cancelled;
                    }
                    catch (const std::exception& e)
                    {
                        m_bNeedsConsent = strncmp(e.what(), "Backup required", 15) == 0;
                        LogLine("INSTALL error %s", e.what());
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

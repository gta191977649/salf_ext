#include "Frontend/LoadingScreen.h"
#include "Core/Game.h"
#include "Streaming/ModelStore.h"
#include "Debug/Probe.h"
#include "Scripts/CommandsShared.h"
#include "Platform/SA/Addresses.h"

namespace stories::host::setup
{
    namespace
    {
        // SA uses global argument scratch cells even with a private CRunningScript.
        // Restore only the fields used by the allowed handlers, before the frontend resumes.
        template <size_t Size> class CRestoreBytes
        {
            void* m_pAddress;
            std::array<u8, Size> m_Value;

        public:
            explicit CRestoreBytes(uintptr_t address) : m_pAddress(reinterpret_cast<void*>(address))
            {
                memcpy(m_Value.data(), m_pAddress, Size);
            }
            ~CRestoreBytes()
            {
                memcpy(m_pAddress, m_Value.data(), Size);
            }
        };

        std::string Hex(u32 value)
        {
            std::ostringstream out;
            out << std::hex << std::uppercase << std::setfill('0') << std::setw(4) << value;
            return out.str();
        }
    } // namespace

    void CLoadingScreen::RunLcsStartup()
    {
        using namespace sa::addr;
        using enum scm::eOperation;
        Require(m_Image && m_Image->Profile().story == eStory::LCS && !selected && !booted &&
                    *reinterpret_cast<int*>(GameState) == 7 && GetModuleHandleA("SALF.asi"),
                "LCS requires the standalone start menu");
        // The two stat setters may publish HUD messages when gameplay statistics are active.
        Require(*reinterpret_cast<u32*>(StatMessageCount) == 0, "SA statistics already active");
        auto root = fs::path(CFileMgr::Build) / "reports/lcs";
        fs::create_directories(root);
        Require(RegularDirectory(root.string().c_str()), "Invalid LCS report path");
        auto path =
            root / (std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()) + ".log");
        auto session = std::make_unique<CGame>(eStory::LCS, path);
        Require(bool(session->m_LogFile), "Cannot create LCS report");
        auto& image = session->m_Image;
        image = std::move(*m_Image);
        auto& log = session->m_Output;
        log << "LCS " << image.Profile().release << " strict startup pid=" << GetCurrentProcessId() << "\n";
        session->LogBuild(image.m_Script);
        std::unique_ptr<lcs::CModelStore> models;
        if (!m_bDiagnostic)
        {
            models = std::make_unique<lcs::CModelStore>(CFileMgr::LcsGame);
            auto dictionary = LoadDictionary(fs::path(CFileMgr::LcsGame) / "txd/loadsc1.txd");
            Require(dictionary, "Cannot load LCS splash dictionary");
            const auto texture =
                reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(dictionary, "loadsc1");
            reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(dictionary);
            Require(texture, "Missing LCS splash texture");
            LogLine("LCS RenderWare loaded txd/loadsc1.txd");
            image.m_OnSegment = [&](u32 id, u32 offset, u32 size, const std::string& digest)
            {
                log << "SEGMENT id=" << id << " offset=" << offset << " size=" << size << " sha256=" << digest
                    << "\n";
            };
        }
        session->m_pScripts = std::make_unique<scm::CTheScripts>(image, log, scm::eScriptMode::Strict);
        auto& scripts = *session->m_pScripts;
        auto& view = session->m_View;
        auto& missions = *reinterpret_cast<int*>(sa::addr::MissionTotal);
        auto& progress = *reinterpret_cast<float*>(sa::addr::ProgressTotal);
        const int savedMissions = missions;
        const float savedProgress = progress;
        unsigned verified = 0;
        bool pauseDisabled = false;
        std::vector<CWorld::tTaxiStop> pickups;
        sa::CScriptEngine engine;
        scripts.m_Dispatch = [&](scm::CRunningScript& thread, const scm::tScriptCommand& d)
        {
            // Only session state and restorable SA services are available before world activation.
            if (d.operation == TaxiPickup)
            {
                if (pickups.size() < 16)
                    pickups.push_back(
                        {{d.args[0].AsFloat(), d.args[1].AsFloat(), d.args[2].AsFloat()}, d.args[3].AsFloat()});
                log << "SESSION taxiPickups=" << pickups.size() << "\n";
                return true;
            }
            if (d.operation == CreateObjectNoOffset && !m_bDiagnostic)
            {
                // Resolve the original SCM model reference and exercise the actual SA
                // readers. No entity handle can be returned until this world is mounted.
                const int model = d.args.at(0).AsInt();
                const std::string_view name = model < 0 ? std::string_view(image.GetModelName(model)) : "";
                auto asset = models->Read(model < 0 ? models->FindModel(name) : model);
                const bool loaded = !asset.txd.empty() && CheckModel(asset.dff, asset.txd);
                log << "MODEL name=" << name << " slot=" << asset.slot << " txd=" << asset.texture
                    << " renderware=" << loaded << "\n";
                return false;
            }
            if (d.operation == ClockWarning)
            {
                auto& event = session->m_ClockWarning;
                int minutes = d.args.at(2).AsInt();
                if (event.warningMinutes || minutes)
                    event = {d.args.at(0).AsInt(), d.args.at(1).AsInt(), minutes, 0};
                log << "SESSION clockWarning=" << event.warningMinutes << "\n";
                return true;
            }
            if (d.operation == IsE3Build || d.operation == IsMultiplayer)
            {
                const bool value = d.operation == IsE3Build
                                       ? session->m_Profile.build == eStoryBuild::E3
                                       : session->m_SessionType == CGame::eSessionType::Multiplayer;
                thread.UpdateCompareFlag(value, d.neg);
                log << "SESSION op=" << Hex(d.op) << " value=" << value << " condition=" << thread.m_bCondition
                    << "\n";
                return true;
            }
            if (d.operation != scm::eOperation::MissionTotal && d.operation != scm::eOperation::ProgressTotal &&
                d.operation != DisablePause && d.operation != MaxWanted && d.operation != Fade)
                return false;
            if (!scm::ProcessSharedCommand(engine, pauseDisabled, thread, d))
                return false;
            if (d.operation == DisablePause)
            {
                log << "SESSION pauseDisabled=" << pauseDisabled << "\n";
                return true;
            }
            if (d.operation == Fade)
            {
                log << "SA op=" << Hex(d.op) << " fading=" << int(*reinterpret_cast<const u8*>(Fading)) << "\n";
                return true;
            }
            auto expected = d.args.at(0).AsInt();
            auto actual = d.operation == MaxWanted ? float(*reinterpret_cast<const int*>(MaximumWantedLevel))
                          : d.operation == scm::eOperation::MissionTotal ? float(missions)
                                                                         : progress;
            log << "SA op=" << Hex(d.op) << " expected=" << expected << " observed=" << actual << "\n";
            Require(actual == float(expected), "SA statistic mismatch");
            ++verified;
            return true;
        };
        scripts.m_Observe = [&](const auto& thread, const auto& d, auto status)
        {
            view.Record(thread, d, status, scripts.m_Severity);
            auto name = d.op < image.m_aArity.size() ? image.Lookup(d.op).name : std::string_view{};
            auto row = Hex(d.pc) + "   " + Hex(d.op | (d.neg ? 0x8000 : 0)) + "   " +
                       debug::CDebugMenu::tag[int(status)] + "   " + std::string(name);
            log << row << " next=" << (d.next ? Hex(d.next) : "?") << " ip=" << Hex(thread.m_nCurrentIP) << "\n";
            if (m_Lines.size() == 11)
                m_Lines.erase(m_Lines.begin());
            m_Lines.push_back(row);
            if (status >= scm::eOpcodeStatus::Missing)
                m_Result = std::string(debug::CDebugMenu::tag[int(status)]) + " " + Hex(d.op) + " at " + Hex(d.pc);
        };
        {
            CRestoreBytes<4> missionCount(sa::addr::MissionTotal), total(sa::addr::ProgressTotal);
            CRestoreBytes<12> params(ScriptParams);
            CRestoreBytes<2> count(CommandsExecuted);
            try
            {
                CRestoreBytes<4> wanted(MaximumWantedLevel), chaos(MaximumChaosLevel);
                CRestoreBytes<2> fading(Fading), direction(FadeDirection), music(MusicFadeDirection);
                CRestoreBytes<12> durations(FadeDurations);
                CRestoreBytes<8> starts(FadeStart);
                size_t threads;
                do
                {
                    threads = scripts.m_VM.m_Active.size();
                    scripts.Process(0);
                } while (scripts.m_VM.m_Active.size() > threads);
            }
            catch (const std::exception& error)
            {
                log << "STOP " << error.what() << "\n";
                if (m_Result.empty())
                    throw;
            }
            scripts.PrintReport();
            if (CFileMgr::HasArgument(" -stories-lcs-test"))
            {
                CRestoreBytes<2> fading(Fading), direction(FadeDirection), music(MusicFadeDirection);
                CRestoreBytes<12> durations(FadeDurations);
                CRestoreBytes<8> starts(FadeStart);
                probe::TestScriptCommands(image, log);
            }
        }
        Require(missions == savedMissions && progress == savedProgress, "SA statistics restoration failed");
        m_Result = std::to_string(verified) + " SA results verified    " + m_Result;
        log << "RESTORED missions=" << missions << " progress=" << progress << "\n"
            << m_Result << "\n"
            << std::flush;
        LogLine("LCS RESULT %s restored=1 report=%s", m_Result.c_str(), path.string().c_str());
    }
} // namespace stories::host::setup

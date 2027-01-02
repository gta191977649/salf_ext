#include "Platform/SA/Addresses.h"
#include "Debug/DebugMenu.h"
#include <cctype>
#include <utility>
#include "Debug/DebugLog.h"
#include "Core/FileMgr.h"
#include "Platform/SALF/Settings.h"
namespace stories::debug
{
    namespace
    {
        // Presentation preferences live across menu transitions. The command registry,
        // input, handles, opcode rows and messages belong to one running VM.
        struct tDebugSettings
        {
            const bool debugLaunch = CFileMgr::HasArgument(" -stories-debug");
            bool showFps = debugLaunch || salf::DebugMode();
            // Direct Stories launches can bypass the debug launcher. Only seed
            // the preference once so that "feed off" survives a title switch.
            bool feed = showFps || CFileMgr::HasArgument(" -stories-auto") ||
                        CFileMgr::HasArgument(" -stories-lcs-story") || CFileMgr::HasArgument(" -stories-lcs-test") ||
                        CFileMgr::HasArgument(" -stories-console-test");
            bool enabled = feed || CFileMgr::HasArgument(" -stories-smoke") ||
                           CFileMgr::HasArgument(" -stories-scm-test");
            CFrameCounter fps;
        };

        tDebugSettings& Settings()
        {
            static tDebugSettings settings;
            return settings;
        }
    } // namespace

    bool CDebugMenu::Enabled()
    {
        return Settings().enabled;
    }

    void CDebugMenu::SetEnabled(bool enabled, CDebugMenu* session)
    {
        salf::SetDebugMode(enabled);
        auto& display = Settings();
        display.enabled = display.showFps = display.feed = enabled;
        display.fps = {};
        if (!session)
            return;
        auto& view = *session;
        view.m_bFeed = enabled;
        CDebugLog::Enable(enabled);
        if (enabled)
        {
            view.m_Feed.Add("Debug mode on. Press F10 for the console.", eFeedTone::Success, GetTickCount64());
            return;
        }

        view.CloseQuick();
        view.m_bConsole = view.m_bLmb = view.m_bRmb = false;
        view.m_fScroll = 0;
        view.m_Feed = {};
        view.m_Pending.clear();
        view.m_nWatchOp = view.m_nWatchStatus = -1;
        view.Freeze(false);
        view.m_TextBox.clear();
        view.m_Inspection.clear();
        view.m_nSelectRadio = -1;
        view.m_bSkipRequested = false;
        view.m_Trainer.Shutdown();
        view.m_Debugger.Resume(CScriptDebugger::eRun::Live);
        view.m_Debugger.m_Breakpoints.clear();
        view.m_Debugger.Record(false);
        if (view.m_pCtx)
        {
            auto previous = ImGui::GetCurrentContext();
            ImGui::SetCurrentContext(view.m_pCtx);
            auto& io = ImGui::GetIO();
            io.ClearEventsQueue();
            io.ClearInputKeys();
            ImGui::SetCurrentContext(previous);
        }
    }

    bool CDebugMenu::FeedEnabled()
    {
        return Settings().feed;
    }

    void CDebugMenu::DrawFrame(IDirect3DDevice9* device, CDebugMenu* session)
    {
        auto& display = Settings();
        if (device && display.showFps && (session || display.debugLaunch))
        {
            tFrameInfo info{};
            const bool live = session && session->m_pWorld && session->m_bHasPosition &&
                              !*reinterpret_cast<bool*>(sa::addr::MenuActive);
            if (live)
            {
                const auto& p = session->m_PlayerPos;
                const auto& world = *session->m_pWorld;
                info = {p.x, p.y, p.z, world.m_Weather.m_State.next, world.m_nArea};
            }
            display.fps.Draw(device, GetTickCount64(), live ? &info : nullptr);
        }
        if (session)
            session->Draw(device);
    }

    CDebugMenu::~CDebugMenu()
    {
        if (!m_pCtx)
            return;
        auto previous = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(m_pCtx);
        m_Ui.reset();
        if (m_bReady)
            ImGui_ImplDX9_Shutdown();
        ImGui::DestroyContext(m_pCtx);
        ImGui::SetCurrentContext(previous == m_pCtx ? nullptr : previous);
    }

    void CDebugMenu::Initialise(const scm::CScriptImage& image, std::ostream& logger, const fs::path& build,
                                const fs::path& overrides)
    {
        const bool vcs = image.Profile().story == eStory::VCS;
        m_Title = vcs ? "VCS" : "LCS";
        m_pLogger = &logger;
        m_Out = build / (vcs ? "opcodes.tsv" : "lcs-opcodes.tsv");
        m_Commands.clear();
        m_TextBox.clear();
        m_Inspection.clear();
        for (u32 id = 0; id < image.m_aArity.size(); ++id)
            if (const auto name = image.Lookup(id).name; !name.empty())
                m_Names.emplace(id, name);
        auto read = [&](const char* file, auto& names)
        {
            if (overrides.empty())
                return;
            std::ifstream input(overrides / file);
            std::string line;
            while (getline(input, line))
            {
                if (line.size() <= 5 || line[4] != ' ')
                    continue;
                unsigned id = 0;
                auto [end, error] = std::from_chars(line.data(), line.data() + 4, id, 16);
                if (error != std::errc() || end != line.data() + 4 || id >= 0x8000)
                    continue;
                names[id] = line.substr(5);
            }
        };
        read("opcodes.txt", m_Names);
        read("opcode_aliases.txt", m_Aliases);
        for (const auto* table : {&m_Names, &m_Aliases})
            for (const auto& [id, name] : *table)
                m_Commands.emplace(name, id);
        m_bConsole = false;
        m_bFeed = FeedEnabled();
        CDebugLog::Enable(Enabled());
        m_Feed = {};
        m_Pending.clear();
        m_nWatchOp = m_nWatchStatus = -1;
        CloseQuick();
        if (m_bFeed || Settings().showFps)
            logger << "DEBUG F10 console closed\n";
        logger << "DEBUG title=" << m_Title << " commands=" << m_Names.size() << " feed=" << m_bFeed
               << " fps=" << Settings().showFps << " export=" << m_Out.filename().string() << "\n";
    }

    int CDebugMenu::Lookup(std::string query) const
    {
        for (auto& ch : query)
            ch = char(std::toupper(static_cast<unsigned char>(ch)));
        if (query.starts_with("COMMAND_"))
            query.erase(0, 8);
        if (auto found = m_Commands.find(query); found != m_Commands.end())
            return int(found->second);
        if (query.starts_with("0X"))
            query.erase(0, 2);
        unsigned id = 0;
        auto [end, error] = std::from_chars(query.data(), query.data() + query.size(), id, 16);
        if (error != std::errc() || end != query.data() + query.size() || id > 65535)
            return -1;
        return int(id & 0x7fff);
    }

    void CDebugMenu::Record(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status,
                            scm::eScriptSeverity severity)
    {
        if (status == scm::eOpcodeStatus::Host && d.operation == scm::eOperation::MaxWanted)
            m_Trainer.ScriptSetWantedLimit();
        auto& row = m_Rows[{d.op, status, severity}];
        if (!row.hits++)
        {
            ++m_aCounts[int(status)];
            row.first = Describe(t, d);
            if (m_pLogger && m_Names.contains(d.op))
            {
                char code[16];
                snprintf(code, sizeof(code), "%04X", unsigned(d.op));
                *m_pLogger << "OPCODE " << code << " " << m_Names.at(d.op) << "\n";
            }
        }
        row.seen = ++m_nSteps;
        row.pc = d.pc;
        row.thread = t.m_Name;
        row.mission = t.m_nMissionId;
        row.neg = d.neg;
        if (!Enabled())
            return;
        m_Feed.Observe(d.operation, m_Debugger);
        if (status >= scm::eOpcodeStatus::Missing ||
            (!m_bConsole && (int(d.op) == m_nWatchOp || int(status) == m_nWatchStatus)))
            QueueOpcode(t, d, status, severity);
    }

    void CDebugMenu::QueueOpcode(const scm::CRunningScript& t, const scm::tScriptCommand& d, scm::eOpcodeStatus status,
                                 scm::eScriptSeverity severity)
    {
        // Batch hot loops before formatting. Preserve the failing instruction
        // address while grouping successful calls across a thread's loop sites.
        Site site{d.op | (d.neg ? 0x8000u : 0u), status, severity,
                  status >= scm::eOpcodeStatus::Missing ? d.pc : 0u, t.m_Name};
        if (m_Pending.size() < 32 || m_Pending.contains(site))
            ++m_Pending[std::move(site)];
    }

    void CDebugMenu::Dump(bool manual)
    {
        if (m_Out.empty())
            return;
        std::ofstream f(m_Out);
        f << "opcode\tstatus\toperation\thits\tlast_thread\tmission\tlast_pc\tnegated\tlast_step\tfirst_call\tseverity\n";
        for (auto& [k, r] : m_Rows)
        {
            auto [op, kind, severity] = k;
            f << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << op << '\t' << tag[int(kind)]
              << '\t' << m_Names[op] << '\t' << std::dec << r.hits << '\t' << r.thread << '\t' << r.mission
              << "\t0x" << std::hex << r.pc << std::dec << '\t' << r.neg << '\t' << r.seen << '\t' << r.first
              << '\t' << scm::CScriptOpcodePolicy::Name(severity) << '\n';
        }
        if (manual && f.flush())
            Say("Saved build/%s", m_Out.filename().string().c_str());
    }

    void CDebugMenu::Freeze(bool on)
    {
        m_TextBox = on ? "Opcode table frozen" : "Opcode table live";
        if (m_bFrozen == on)
            return;
        m_bFrozen = on;
        if (on)
        {
            m_PausedRows = m_Rows;
            m_nPausedSteps = m_nSteps;
            std::copy_n(m_aCounts, 5, m_aPausedCounts);
        }
        else
            m_PausedRows.clear();
    }

    void CDebugMenu::SwitchTab(bool opcodes)
    {
        m_bShowDebugger = false;
        m_bShowOpcodes = opcodes;
        m_bSelectTab = true;
    }

    void CDebugMenu::Table()
    {
        const float unit = ImGui::GetFontSize() / 13.f;
        const auto sameLineIfFits = [](float width)
        {
            const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right)
                ImGui::SameLine();
        };
        m_nRenderedSteps = m_bFrozen ? m_nPausedSteps : m_nSteps;
        m_nVisibleRows = 0;
        auto& data = m_bFrozen ? m_PausedRows : m_Rows;
        auto n = m_bFrozen ? m_aPausedCounts : m_aCounts;
        ImGui::Text("%s    %llu steps", m_bFrozen ? "Frozen" : "Live", m_bFrozen ? m_nPausedSteps : m_nSteps);
        sameLineIfFits(90.f * unit);
        if (ImGui::SmallButton(m_bFrozen ? "Resume  F6" : "Freeze  F6"))
        {
            Freeze(!m_bFrozen);
            return;
        }
        sameLineIfFits(120.f * unit);
        if (ImGui::SmallButton("Export TSV  F8"))
            Dump(true);
        sameLineIfFits(150.f * unit);
        const float labelSpace = ImGui::CalcTextSize("Filter").x + ImGui::GetStyle().ItemInnerSpacing.x;
        m_Search.Draw("Filter", std::max(80.f * unit, ImGui::GetContentRegionAvail().x - labelSpace));
        if (ImGui::RadioButton("All", m_nOnlyStatus < 0 && m_nOnlyOp < 0))
            m_nOnlyStatus = m_nOnlyOp = -1;
        for (int i = 0; i < 5; i++)
        {
            char label[48];
            snprintf(label, sizeof(label), "%s %u###status%d", tag[i], n[i], i);
            sameLineIfFits(ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetFrameHeight() +
                           ImGui::GetStyle().ItemInnerSpacing.x);
            if (ImGui::RadioButton(label, m_nOnlyStatus == i))
            {
                m_nOnlyStatus = i;
                m_nOnlyOp = -1;
            }
        }
        if (m_nOnlyOp >= 0)
        {
            sameLineIfFits(60.f * unit);
            ImGui::Text("op %04X", m_nOnlyOp);
        }
        float footer = ImGui::GetTextLineHeightWithSpacing() * 2 + 4.f * unit;
        auto flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
        if (ImGui::BeginTable("Opcodes", 8, flags,
                              ImVec2(0, std::max(60.f * unit, ImGui::GetContentRegionAvail().y - footer))))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Code", ImGuiTableColumnFlags_WidthFixed, 46 * unit);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 71 * unit);
            ImGui::TableSetupColumn("Severity", ImGuiTableColumnFlags_WidthFixed, 75 * unit);
            ImGui::TableSetupColumn("Operation", ImGuiTableColumnFlags_WidthStretch, 2.5f);
            ImGui::TableSetupColumn("Hits", ImGuiTableColumnFlags_WidthFixed, 70 * unit);
            ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch, 1.f);
            ImGui::TableSetupColumn("Mission", ImGuiTableColumnFlags_WidthFixed, 54 * unit);
            ImGui::TableSetupColumn("Last IP", ImGuiTableColumnFlags_WidthFixed, 65 * unit);
            ImGui::TableHeadersRow();
            const ImVec4 colors[] = {{.35f, .92f, .66f, 1},
                                     {.45f, .8f, 1, 1},
                                     {1, .82f, .32f, 1},
                                     {1, .48f, .42f, 1},
                                     {1, .3f, .3f, 1}};
            for (auto& [key, r] : data)
            {
                auto [op, st, level] = key;
                const char* severity = scm::CScriptOpcodePolicy::Name(level);
                int i = int(st);
                if ((m_nOnlyStatus >= 0 && i != m_nOnlyStatus) || (m_nOnlyOp >= 0 && op != unsigned(m_nOnlyOp)))
                    continue;
                char code[16], match[240];
                snprintf(code, sizeof(code), "%04X", op);
                auto alias = m_Aliases.find(op);
                const char* runtime = alias == m_Aliases.end() ? "" : alias->second.c_str();
                snprintf(match, sizeof(match), "%s %s %s %s %s %s %06X", code, tag[i], severity,
                         m_Names[op].c_str(), runtime, r.thread.c_str(), r.pc);
                if (!m_Search.PassFilter(match))
                    continue;
                ++m_nVisibleRows;
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::PushID(int(op * 64 + i * 8 + int(level)));
                if (ImGui::Selectable(code, m_Selected == key, ImGuiSelectableFlags_SpanAllColumns))
                    m_Selected = key;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s%s%s\n%s", m_Names[op].c_str(), *runtime ? " / " : "",
                                      runtime, r.first.c_str());
                ImGui::PopID();
                ImGui::TableNextColumn();
                ImGui::TextColored(colors[i], "%s", tag[i]);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(severity);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(m_Names[op].c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%llu", r.hits);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(r.thread.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%d", r.mission);
                ImGui::TableNextColumn();
                ImGui::Text("%06X", r.pc);
            }
            ImGui::EndTable();
        }
        if (auto found = data.find(m_Selected); found != data.end())
        {
            ImGui::Text("First call: %s", found->second.first.c_str());
            ImGui::Text("Last step: %llu    Negated: %s", found->second.seen, found->second.neg ? "yes" : "no");
        }
        else
        {
            ImGui::TextDisabled("VM / HOST = handled    MISSING = decoded only    UNKNOWN = unknown signature");
            ImGui::TextDisabled("Select a row for call details. F7 switches tabs.");
        }
    }

    void CDebugMenu::Stats()
    {
        Say("VM %u | HOST %u | MISSING %u | UNKNOWN %u | FAULT %u | steps %llu", m_aCounts[0], m_aCounts[1],
            m_aCounts[2], m_aCounts[3], m_aCounts[4], m_nSteps);
    }

    void CDebugMenu::List(int status, int code, scm::eScriptSeverity severity)
    {
        size_t n = 0;
        for (auto& [key, row] : m_Rows)
        {
            auto [op, kind, level] = key;
            if (severity != scm::eScriptSeverity::None && level != severity)
                continue;
            if ((status >= 0 && int(kind) != status) || (code >= 0 && op != unsigned(code)))
                continue;
            Say("%04X %-7s %-7s %-32s %llu hits  %s m=%d ip=%06X", op, tag[int(kind)],
                scm::CScriptOpcodePolicy::Name(level), m_Names[op].c_str(), row.hits,
                row.thread.c_str(), row.mission, row.pc);
            if (code >= 0)
                Say("First: %s", row.first.c_str());
            n++;
        }
        if (code >= 0 && m_Names.contains(code))
        {
            if (!n && severity == scm::eScriptSeverity::None)
                Say("%04X %s (not seen)", unsigned(code), m_Names.at(code).c_str());
            if (m_Aliases.contains(code))
                Say("Runtime alias: %s", m_Aliases.at(code).c_str());
        }
        Say("%u matched", unsigned(n));
    }

    void CDebugMenu::Watch(int code, int status)
    {
        m_nOnlyOp = m_nWatchOp = code;
        m_nOnlyStatus = m_nWatchStatus = status;
        m_Pending.clear();
        m_Search.Clear();
        Freeze(false);
        m_TextBox = "Opcode watch on";
        if (m_bConsole)
            SwitchTab(true);
        else if (code >= 0)
            Say("Watching %04X %s", unsigned(code), m_Names[code].c_str());
        else
            Say("Watching %s", tag[status]);
    }

    // The PS2 directory only stores keys. Resolve the VCS spellings against
    // the installed roster, never the donor names in SA's vehicles.ide.
    static std::map<std::string, int> VehicleNames(const CModelInfo& models)
    {
        std::istringstream names(
            "6atv admiral cheetah autogyro baggage banshee peren blistac bmxboy bmxgirl bobcat bulldoze "
            "burrito cabbie caddy speeder2 pimp deluxo huey hueyhosp electrag electrap esperant fbicar "
            "firetruk glendale greenwoo hermes hovercr idaho landstal manana mop50 oceanic vicechee sanchez "
            "stallion policem bobo patriot pony sentinel pcj600 maverick reefer speeder linerun walton barracks "
            "predator flatbed ammotruk biplane moonbeam rumpo yola taxi ambulan stretch faggio quad angel "
            "freeway jetski enforce boxvil benson coach mule voodoo securica trash topfun yankee mrwhoo "
            "sandking rhino dinghy marquis rio tropic forklift streetfi virgo stinger bfinject pheonix squalo "
            "jetmax mesa vcnmav polmav sparrow sesparow scarab chollo comet cuban fbiran gangbur infernus "
            "regina sabre sabretb sentxs hunter washin coastg skimmer chopper airtrain");
        std::map<std::string, int> vehicles;
        for (std::string name; names >> name;)
        {
            const int id = models.FindModel(name);
            const int slot = models.GetModelId(id);
            if (id >= 0 && models.m_Vehicles.contains(slot))
                vehicles.emplace(name, id);
        }
        // Common display names whose original model keys are abbreviated or misspelled.
        static constexpr std::pair<const char*, const char*> aliases[] = {
            {"phoenix", "pheonix"}, {"washington", "washin"}, {"police", "policem"}, {"bmx", "bmxboy"},
            {"ambulance", "ambulan"}, {"landstalker", "landstal"}, {"firetruck", "firetruk"},
            {"enforcer", "enforce"}, {"perennial", "peren"}, {"sabreturbo", "sabretb"},
            {"streetfighter", "streetfi"}, {"seasparrow", "sesparow"}, {"bfinjection", "bfinject"}};
        for (auto [alias, name] : aliases)
            if (auto found = vehicles.find(name); found != vehicles.end())
                vehicles.emplace(alias, found->second);
        return vehicles;
    }

    void CDebugMenu::Notify(const std::string& text)
    {
        Say("%s", text.c_str());
        m_TextBox = text;
    }

    void CDebugMenu::Reply(const std::string& text, eFeedTone tone)
    {
        Notify(text);
        if (!m_bConsole)
            m_Feed.Add(text, tone, GetTickCount64());
    }

    bool CDebugMenu::ProcessInput()
    {
        if (!m_Inspection.empty())
            ProcessInspection();
        m_Trainer.Process(*this);
        if (m_nSelectRadio >= 0)
        {
            auto& radio = m_pWorld->m_Radio;
            if (radio.m_bInCar)
                radio.Tune(m_nSelectRadio, -1, false);
            m_nSelectRadio = -1;
        }
        return std::exchange(m_bSkipRequested, false);
    }

    void CDebugMenu::Update(unsigned)
    {
        auto& world = *m_pWorld;
        m_Trainer.Update(*this);
        m_bHasPosition = (Settings().showFps || m_bConsole || m_bQuick) && world.m_Player.m_bSpawned &&
                         world.IsPedValid(world.m_Player.m_nActor);
        if (m_bHasPosition)
            m_PlayerPos = world.GetPosition(world.m_Player.m_nActor);
        if (!m_TextBox.empty() && !world.m_CutsceneMgr.m_bPlaying)
        {
            // SA copies the text. Do not add a debug response to mission briefs.
            reinterpret_cast<void(__cdecl*)(const char*, bool, bool, bool)>(sa::addr::SetHelpMessage)(
                m_TextBox.c_str(), true, false, false);
            m_TextBox.clear();
        }
    }

    void CDebugMenu::ProcessKillEnemies()
    {
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const int player = world.m_Player.m_nActor;
        std::set<uint64_t> owners;
        for (const auto& script : world.m_Scripts.m_VM.m_Active)
            if (script->m_bMissionScoped && !script->m_bFinished && !script->m_bSuspended)
                owners.insert(script->m_nOwnerId);

        unsigned count = 0;
        for (const auto& [ped, owner] : world.m_Peds.m_Peds.Entries())
        {
            if (!owner || !owners.contains(owner) || ped == player)
                continue;
            bool attacking = false;
            if (auto it = world.m_Peds.m_State.find(ped); it != world.m_Peds.m_State.end())
            {
                const auto& state = it->second;
                if (state.leader == player)
                    continue;
                attacking = state.attackTarget == player || state.driveByTarget == player;
            }
            if (!world.m_Markers.IsEnemyTarget(ped, owner, attacking) || !world.IsPedValid(ped) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                continue;

            // SA schedules its native die task. The original SCM observes the result on later ticks.
            world.m_Scripts.m_Log << "ASSIST kill enemy owner=" << owner << " ped=" << ped << "\n" << std::flush;
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, ped, 0);
            ++count;
        }
        Reply(count ? "Mission enemies targeted: " + std::to_string(count) : "No active mission enemies.");
    }

    void CDebugMenu::ProcessInspection()
    {
        // Both console editors submit during rendering. Resolve live handles
        // here, on the game thread, before reading anything from the pool.
        std::string query;
        query.swap(m_Inspection);
        auto reply = [this](const char* format, auto... args)
        {
            char line[384];
            std::snprintf(line, sizeof(line), format, args...);
            Say("%s", line);
            if (!m_bConsole)
                m_Feed.Add(line, eFeedTone::Text, GetTickCount64());
        };
        if (!m_pWorld || !m_pWorld->m_Player.m_bSpawned)
            return reply("%s", "No active player.");
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const int player = world.m_Player.m_nActor;
        if (!world.IsPedValid(player))
            return reply("%s", "Player is unavailable.");

        if (query.starts_with("subtitle "))
        {
            const auto key = query.substr(9);
            auto& scene = world.m_CutsceneMgr;
            const auto& text = scene.m_Messages.contains(key) ? scene.m_Messages : scene.m_CaptionText;
            const auto it = text.find(key);
            if (it == text.end() || it->second.size() >= 256 || it->second.find("~1~") != std::string::npos)
                return reply("%s", "Expected a short GXT subtitle without arguments.");
            scene.Print(it->second, 5000);
            return reply("Subtitle %s %s", key.c_str(), it->second.c_str());
        }
        if (query == "global" || query == "local")
        {
            const auto index = size_t(m_nInspectionHandle);
            const auto& vm = world.m_Scripts.m_VM;
            if (query == "global" && index < vm.m_aScriptSpace.size())
            {
                const auto& var = vm.m_aScriptSpace[index];
                return reply("$%d = %d (%g)", m_nInspectionHandle, var.AsInt(), double(var.AsFloat()));
            }
            if (query == "local")
                for (const auto& task : vm.m_Active)
                    if (task->m_bMissionScoped && !task->m_bFinished && index < task->m_aLocalVars.size())
                    {
                        const auto& var = task->m_aLocalVars[index];
                        return reply("%s @%d = %d (%g)", task->m_Name.c_str(), m_nInspectionHandle,
                                     var.AsInt(), double(var.AsFloat()));
                    }
            return reply("%s", "No active variable at that index.");
        }
        auto ground = [&](CVector at)
        {
            bool hit = false;
            u8* entity = nullptr;
            const float z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(at.x, at.y, at.z + .25f, &hit, &entity);
            if (!hit)
                return reply("No ground below %.2f %.2f %.2f in area %d", at.x, at.y, at.z, int(world.m_nArea));
            const int model = entity ? *reinterpret_cast<uint16_t*>(entity + sa::addr::EntityModelOffset) : -1;
            reply("Ground z=%.2f gap=%.2f model=%d area=%d", z, at.z - z, model, int(world.m_nArea));
        };
        auto inspectPed = [&](int ped)
        {
            if (!world.IsPedValid(ped))
                return reply("Unknown ped handle %d", ped);
            const auto p = world.GetPosition(ped);
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, ped, sa::tScriptOutput{0});
            const auto hp = engine.GetResult();
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, ped, sa::tScriptOutput{0});
            const auto armour = engine.GetResult();
            int car = -1;
            if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
            {
                engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, ped, sa::tScriptOutput{0});
                car = engine.GetResult();
            }
            reply("Ped %d  %.2f %.2f %.2f  hp=%d armour=%d vehicle=%d", ped, p.x, p.y, p.z, hp, armour, car);
            if (query == "peds")
                return;
            engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, ped, sa::tScriptOutput{0});
            const auto weapon = engine.GetResult();
            auto* actor = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
            if (actor && actor[sa::addr::PedActiveWeaponSlot] < 13)
            {
                const auto* gun = actor + sa::addr::PedWeapons +
                                  actor[sa::addr::PedActiveWeaponSlot] * sa::addr::WeaponSize;
                reply("Weapon state=%u clip=%u next shot=%u clock=%u",
                      *reinterpret_cast<const u32*>(gun + sa::addr::WeaponState),
                      *reinterpret_cast<const u32*>(gun + sa::addr::WeaponClip),
                      *reinterpret_cast<const u32*>(gun + sa::addr::WeaponNextShot),
                      *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds));
            }
            if (auto it = world.m_Peds.m_State.find(ped); it != world.m_Peds.m_State.end())
            {
                const auto& s = it->second;
                reply("Weapon=%d type=%d leader=%d followTask=%d target=%d", weapon, s.scriptType,
                      s.leader, s.followTask, s.attackTarget);
            }
            else
                reply("Weapon=%d", weapon);
        };
        auto inspectCar = [&](int car)
        {
            if (!world.IsVehicleValid(car))
                return reply("Unknown vehicle handle %d", car);
            const auto p = world.GetPosition(car, true);
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, sa::tScriptOutput{0});
            const auto hp = engine.GetResult();
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
            const auto driver = engine.GetResult();
            engine.ExecuteCommand(sa::COMMAND_GET_NUMBER_OF_PASSENGERS, car, sa::tScriptOutput{0});
            const int passengers = engine.GetResult();
            auto entity = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car);
            const int model = *reinterpret_cast<const uint16_t*>(entity + sa::addr::EntityModelOffset);
            reply("Vehicle %d  SA=%d  %.2f %.2f %.2f  hp=%d driver=%d passengers=%d",
                  car, model, p.x, p.y, p.z, hp, driver, passengers);
            if (query == "cars")
                return;
            engine.ExecuteCommand(sa::COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS, car, sa::tScriptOutput{0});
            const int seats = std::min(8, int(engine.GetResult()));
            for (int i = 0; i < seats && passengers > 0; ++i)
            {
                if (const int ped = CVehicle::GetPassenger(car, i); ped > 0)
                    reply("Seat %d  ped=%d", i, ped);
            }
            ground(p);
        };
        if (query == "ground")
            return ground(world.GetPosition(player));
        if (query == "player" || query == "ped")
            return inspectPed(query == "player" ? player : m_nInspectionHandle);
        if (query == "veh")
            return inspectCar(m_nInspectionHandle);
        if (query == "remote")
        {
            const int car = world.GetRemoteVehicle();
            reply("RC fire detonation=%s  script camera=%d  SA CCTV=%d",
                  *reinterpret_cast<const bool*>(sa::addr::DisableRemoteDetonation) ? "disabled" : "enabled",
                  int(world.m_bSecurityCamera), int(*reinterpret_cast<const bool*>(sa::addr::CCTV)));
            return car < 0 ? reply("%s", "No remote vehicle.") : inspectCar(car);
        }
        if (query == "hud")
        {
            std::string hidden;
            for (unsigned slot = 0; slot < world.m_Hud.m_HiddenBy.size(); ++slot)
                if (world.m_Hud.m_HiddenBy[slot])
                    hidden += " " + std::to_string(slot);
            return reply("HUD hidden=%d radar hidden=%d hidden slots=%s", int(world.m_bHudHidden),
                         int(world.m_bRadarHidden || world.m_bInteriorRadarHidden), hidden.empty() ? "none" : hidden.c_str());
        }

        const bool cars = query == "cars";
        const auto& entries = cars ? world.m_Vehicles.m_Cars.Entries() : world.m_Peds.m_Peds.Entries();
        const auto origin = world.GetPosition(player);
        std::vector<std::pair<float, int>> nearby;
        for (const auto& [id, owner] : entries)
            if (cars ? world.IsVehicleValid(id) : id != player && world.IsPedValid(id))
            {
                const float distance = (world.GetPosition(id, cars) - origin).GetLength();
                if (std::isfinite(distance))
                    nearby.emplace_back(distance, id);
            }
        std::sort(nearby.begin(), nearby.end());
        const auto count = std::min<size_t>(8, nearby.size());
        reply("Nearest scripted %s (%u/%u)", query.c_str(), unsigned(count), unsigned(nearby.size()));
        for (size_t i = 0; i < count; ++i)
            cars ? inspectCar(nearby[i].second) : inspectPed(nearby[i].second);
    }

    void CDebugMenu::Commands()
    {
        auto& sys = m_Ui->System();
        sys.RegisterCommand(
            "source", "Show active Stories resource override, e.g. source landstal.dff",
            [this](const csys::String& name)
            { Say("%s -> %s", name.m_String.c_str(), VcsSource(name.m_String.c_str())); },
            csys::Arg<csys::String>("filename"));
        if (m_pWorld && m_pWorld->IsVcs())
            m_Ui->m_Vehicles = VehicleNames(m_pWorld->m_ModelInfo);
        else if (m_pWorld)
        {
            auto& names = m_Ui->m_Vehicles;
            for (const auto& [id, config] : m_pWorld->m_ModelInfo.Store().m_Configs)
            {
                const int slot = m_pWorld->m_ModelInfo.GetModelId(id);
                if (!m_pWorld->m_ModelInfo.m_Vehicles.contains(slot) || config.name.empty())
                    continue;
                const auto key = CDebugConsole::VehicleKey(config.name);
                // LCS uses the same text keys for two DODO and two HELI entries.
                if (!names.emplace(key, id).second)
                    names.emplace(key + std::to_string(id), id);
            }
            if (auto it = names.find("inferns"); it != names.end())
                names.emplace("infernus", it->second);
        }
        m_Ui->m_bVcs = m_pWorld && m_pWorld->IsVcs();
        m_Trainer.Register(*this);
        for (const auto& [name, description] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"player", "Show position, health, armour, vehicle and weapon"},
                 {"peds", "List the nearest eight scripted NPC handles"},
                 {"cars", "List the nearest eight scripted vehicles"},
                 {"ground", "Probe collision below the player"},
                 {"remote", "Inspect the active remote vehicle and its ground clearance"},
                 {"hud", "Show script-controlled HUD visibility"}})
            sys.RegisterCommand(name, description, [this, command = name]() { m_Inspection = command; });
        for (const char* name : {"ped", "veh"})
            sys.RegisterCommand(name, "Inspect a script handle listed by peds or cars",
                [this, name](int id) { m_nInspectionHandle = id; m_Inspection = name; }, csys::Arg<int>("handle"));
        sys.RegisterCommand("subtitle", "Preview a short GXT subtitle using SA's message queue",
            [this](const csys::String& value)
            {
                std::string key = value.m_String;
                for (auto& ch : key)
                    ch = char(std::toupper(static_cast<unsigned char>(ch)));
                m_Inspection = "subtitle " + key;
            }, csys::Arg<csys::String>("key"));
        for (const char* name : {"global", "local"})
            sys.RegisterCommand(name, "Read a global or mission local by absolute index",
                [this, name](int id) { m_nInspectionHandle = id; m_Inspection = name; }, csys::Arg<int>("index"));
        sys.RegisterCommand("stats", "Opcode counts", [this]() { Stats(); });
        sys.RegisterCommand("fps", "Show or hide coordinates, FPS, weather and interior ID (on/off)",
            [this](const csys::String& value)
            {
                if (value.m_String != "on" && value.m_String != "off")
                    return Notify("Usage: fps on or fps off");
                auto& display = Settings();
                display.showFps = value.m_String == "on";
                display.fps = {};
                Notify(display.showFps ? "FPS on" : "FPS off");
            }, csys::Arg<csys::String>("mode"));
        sys.RegisterCommand("feed", "Show or hide live warnings, errors and SCM events (on/off)",
            [this](const csys::String& value)
            {
                if (value.m_String != "on" && value.m_String != "off")
                    return Notify("Usage: feed on or feed off");
                Settings().feed = m_bFeed = value.m_String == "on";
                if (!m_bFeed)
                {
                    m_nWatchOp = m_nWatchStatus = -1;
                    m_Pending.clear();
                    m_Feed = {};
                }
                Notify(m_bFeed ? "Debug feed on" : "Debug feed off");
            }, csys::Arg<csys::String>("mode"));
        if (m_pWorld && m_pWorld->IsVcs())
        {
            sys.RegisterCommand("timecyc", "Current VCS weather and palette",
                                [this]()
                                {
                                    if (!m_pWorld)
                                        return;
                                    auto& c = m_pWorld->m_Weather;
                                    Say("VCS %d -> %d %s | forced %d | palette %d | far %.1f fog %.1f", c.m_State.old,
                                        c.m_State.next, c.names[c.m_State.next], c.m_State.forced, c.m_nExtra,
                                        c.m_Current[33], c.m_Current[34]);
                                });
        }
        sys.RegisterCommand("missing", "Decoded without a handler", [this]() { List(2); });
        sys.RegisterCommand("warnings", "List recoverable warnings", [this]() { List(-1, -1, scm::eScriptSeverity::Warning); });
        sys.RegisterCommand("errors", "List isolated errors", [this]() { List(-1, -1, scm::eScriptSeverity::Error); });
        sys.RegisterCommand("fatal", "List blocking errors", [this]() { List(-1, -1, scm::eScriptSeverity::Fatal); });
        sys.RegisterCommand("warning", "Inspect a warning by opcode or Sanny command",
            [this](const csys::String& code)
            {
                int op = Lookup(code.m_String);
                if (op < 0)
                    return Say("Usage: warning 00D9 or warning ADD_ONE_OFF_SOUND");
                List(-1, op, scm::eScriptSeverity::Warning);
            }, csys::Arg<csys::String>("code"));
        sys.RegisterCommand("strict", "Stop at the next missing opcode (on/off)",
            [this](const csys::String& arg)
            {
                if (!m_pWorld || m_pWorld->m_Scripts.m_Mode != scm::eScriptMode::Gameplay)
                    return Notify("Test and launch modes are locked.");
                if (arg.m_String != "on" && arg.m_String != "off")
                    return Notify("Usage: strict on/off");
                m_pWorld->m_Scripts.m_bStrictOverride = arg.m_String == "on";
                Notify("Strict " + arg.m_String);
            }, csys::Arg<csys::String>("mode"));
        sys.RegisterCommand("unknown", "Unknown opcode signatures", [this]() { List(3); });
        sys.RegisterCommand("faults", "Execution faults", [this]() { List(4); });
        sys.RegisterCommand("handled", "Show VM and engine handlers",
                            [this]()
                            {
                                List(0);
                                List(1);
                            });
        sys.RegisterCommand("freeze", "Freeze the opcode table",
                            [this]()
                            {
                                Freeze(true);
                                SwitchTab(true);
                            });
        sys.RegisterCommand("live", "Resume the live opcode table",
                            [this]()
                            {
                                m_Feed.Live();
                                m_nOnlyOp = m_nOnlyStatus = m_nWatchOp = m_nWatchStatus = -1;
                                m_Pending.clear();
                                m_Search.Clear();
                                Freeze(false);
                                m_TextBox = "Opcode table live";
                                if (m_bConsole)
                                    SwitchTab(true);
                                else
                                    Say("Watch cleared");
                            });
        sys.RegisterCommand("dump", "Export the current Stories opcode table", [this]() { Dump(true); });
        sys.RegisterCommand(
            "op", "Inspect an opcode or Sanny command",
            [this](const csys::String& code)
            {
                int op = Lookup(code.m_String);
                if (op < 0)
                    return Say("Usage: op 028E or op SET_RADIO_CHANNEL");
                List(-1, op);
            },
            csys::Arg<csys::String>("code"));
        sys.RegisterCommand(
            "watch", "Filter the live opcode table",
            [this](const csys::String& code)
            {
                std::string s = code.m_String;
                for (auto& ch : s)
                    ch = char(std::toupper((unsigned char)ch));
                for (int i = 0; i < 5; i++)
                    if (tag[i] == s)
                    {
                        Watch(-1, i);
                        return;
                    }
                int op = Lookup(s);
                if (op < 0)
                    return Say("Usage: watch 0377, watch GET_PAD_STATE or watch MISSING");
                Watch(op, -1);
            },
            csys::Arg<csys::String>("code"));
        sys.RegisterCommand(
            "trace", "Open SCM Debugger at a feed event (trace 123)",
            [this](const csys::String& value)
            {
                uint64_t id = 0;
                const auto& s = value.m_String;
                auto result = std::from_chars(s.data(), s.data() + s.size(), id);
                if (!id || result.ec != std::errc{} || result.ptr != s.data() + s.size())
                    return Say("Usage: trace <event number>");
                if (auto* event = m_Feed.FindEvent(id))
                    m_Debugger.Select(*event);
                else
                    m_Debugger.Select(id);
                m_Debugger.Open();
            },
            csys::Arg<csys::String>("event"));
        sys.RegisterCommand("threads", "List active SCM threads",
                            [this]()
                            {
                                if (!m_pWorld)
                                    return;
                                for (auto& p : m_pWorld->m_Scripts.m_VM.m_Active)
                                    Say("%s  mission=%d ip=%06X  wake=%llu%s", p->m_Name.c_str(), p->m_nMissionId,
                                        p->m_nCurrentIP, p->m_nWake, p->m_bSuspended ? "  SUSPENDED" : "");
                            });
        sys.RegisterCommand("pos", "Show player coordinates",
                            [this]()
                            {
                                if (!m_pWorld || !m_pWorld->m_Player.m_bSpawned)
                                    return;
                                Say("X %.3f   Y %.3f   Z %.3f", m_PlayerPos.x, m_PlayerPos.y, m_PlayerPos.z);
                            });
        if (m_pWorld)
        {
            sys.RegisterCommand("radio", "Inspect Stories radio playback",
                                [this]()
                                {
                                    if (!m_pWorld)
                                        return;
                                    auto& r = m_pWorld->m_Radio;
                                    Say("%d  %s  %s  byte=%u  played=%d", r.m_nChannel,
                                        r.m_aLabels[r.m_nChannel].c_str(), r.IsStreamPlaying(r.m_nStream) ? "playing" : "idle",
                                        r.GetPosition(), r.m_nCompleted);
                                });
        }
        sys.RegisterCommand(
            "model", "Show a model's SA slot",
            [this](int id)
            {
                if (m_pWorld)
                    Say("%s %d -> SA %d", m_Title, id, m_pWorld->m_ModelInfo.GetModelId(id));
            },
            csys::Arg<int>("id"));
        if (m_pWorld)
        {
            sys.RegisterCommand(
                "tune", "Select a Stories station (in vehicle)",
                [this](int id)
                {
                    if (!m_pWorld || !m_pWorld->m_Radio.m_bInCar || id < 0 || id > m_pWorld->m_Radio.RadioOff())
                    {
                        Say("Enter a vehicle and use tune 0 through tune %d", CAERadioTrackManager::RadioOff());
                        return;
                    }
                    m_nSelectRadio = id;
                    Notify("Tuned: " + m_pWorld->m_Radio.m_aLabels[id]);
                },
                csys::Arg<int>("station"));
        }
        sys.RegisterCommand("skip", "Skip current opening segment", [this]()
        {
            m_bSkipRequested = true;
            m_TextBox = "Skip requested";
        });
    }

    void CDebugMenu::Mouse()
    {
        if ((!m_bConsole && !m_bQuick) || *reinterpret_cast<bool*>(sa::addr::MenuActive))
            return;
        auto a = reinterpret_cast<unsigned char*>(sa::addr::NewMouseControllerState);
        m_fMx += *reinterpret_cast<float*>(a + 12);
        m_fMy += *reinterpret_cast<float*>(a + 16);
        m_bLmb = a[0];
        m_bRmb = a[1];
        m_fScroll += int(a[3]) - int(a[4]);
        std::memset(a, 0, 20);
    }

    void CDebugMenu::Inputs(ImGuiIO& io)
    {
        io.MouseDrawCursor = m_bConsole || m_bQuick;
        m_fMx = std::clamp(m_fMx, 0.f, io.DisplaySize.x - 1);
        m_fMy = std::clamp(m_fMy, 0.f, io.DisplaySize.y - 1);
        io.AddMousePosEvent(m_fMx, m_fMy);
        io.AddMouseButtonEvent(0, m_bLmb);
        io.AddMouseButtonEvent(1, m_bRmb);
        if (m_fScroll)
        {
            io.AddMouseWheelEvent(0, m_fScroll);
            m_fScroll = 0;
        }
        for (auto event : m_Events)
        {
            if (event.character)
            {
                if (event.key >= 32)
                    io.AddInputCharacter(event.key);
                continue;
            }
            ImGuiKey code = ImGuiKey_None;
            switch (event.key)
            {
            case VK_RETURN:
                code = ImGuiKey_Enter;
                break;
            case VK_TAB:
                code = ImGuiKey_Tab;
                break;
            case VK_LEFT:
                code = ImGuiKey_LeftArrow;
                break;
            case VK_RIGHT:
                code = ImGuiKey_RightArrow;
                break;
            case VK_UP:
                code = ImGuiKey_UpArrow;
                break;
            case VK_DOWN:
                code = ImGuiKey_DownArrow;
                break;
            case VK_HOME:
                code = ImGuiKey_Home;
                break;
            case VK_END:
                code = ImGuiKey_End;
                break;
            case VK_DELETE:
                code = ImGuiKey_Delete;
                break;
            case VK_BACK:
                code = ImGuiKey_Backspace;
                break;
            case VK_ESCAPE:
                code = ImGuiKey_Escape;
                break;
            case VK_SHIFT:
                code = ImGuiMod_Shift;
                break;
            case VK_CONTROL:
                code = ImGuiMod_Ctrl;
                break;
            case 'A':
                code = ImGuiKey_A;
                break;
            }
            if (code != ImGuiKey_None)
                io.AddKeyEvent(code, event.down);
        }
        m_Events.clear();
    }

    bool CDebugMenu::ProcessKey(unsigned k)
    {
        if (!Enabled())
            return false;
        if (m_Debugger.m_Run == CScriptDebugger::eRun::Held &&
            (k == VK_F5 || k == VK_F10 || k == VK_ESCAPE || k == VK_F9))
        {
            m_Debugger.Resume(k == VK_F9 ? CScriptDebugger::eRun::Step : CScriptDebugger::eRun::Live);
            if (k == VK_F10)
                m_bConsole = false;
            return true;
        }
        if (k == VK_F10)
        {
            CloseQuick();
            m_bConsole = !m_bConsole;
            m_Events.clear();
            m_bLockText = false;
            return true;
        }
        if (!m_bConsole && (k == VK_PRIOR || k == VK_NEXT))
            return m_Feed.Page(k == VK_PRIOR, GetTickCount64(), m_bQuick);
        if (!m_bConsole && !m_bQuick && k == VK_END && m_Feed.Browsing())
        {
            m_Feed.Live();
            return true;
        }
        if (m_bQuick)
            return true;
        if (!m_bConsole && k == 'T' && m_pWorld && !(GetKeyState(VK_CONTROL) & 0x8000) &&
            !(GetKeyState(VK_MENU) & 0x8000))
        {
            m_Feed.Live();
            m_bQuick = m_bIgnoreT = m_bFocusQuick = true;
            m_bLmb = m_bRmb = false;
            m_fScroll = 0.f;
            m_Events.clear();
            return true;
        }
        if (k == VK_F8)
        {
            Dump(true);
            return true;
        }
        if (!m_bConsole)
            return false;
        if (k == VK_F6)
            Freeze(!m_bFrozen);
        else if (k == VK_F7)
            SwitchTab(!m_bShowOpcodes);
        return true;
    }

    bool CDebugMenu::UpdateScale(IDirect3DDevice9* device, const ImVec2& viewport)
    {
        // Use the game's own window. A DPI-virtualized client may be smaller
        // than the DX9 back buffer, so convert logical pixels exactly once.
        D3DDEVICE_CREATION_PARAMETERS params{};
        HWND window = SUCCEEDED(device->GetCreationParameters(&params)) ? params.hFocusWindow : nullptr;
        using WindowDpi = UINT(WINAPI*)(HWND);
        static const auto getDpi =
            reinterpret_cast<WindowDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
        const UINT dpi = window && getDpi ? getDpi(window) : 0;
        RECT client{};
        float pixels = 1.f;
        if (window && GetClientRect(window, &client) && client.right > 0 && client.bottom > 0)
            pixels = std::min(viewport.x / client.right, viewport.y / client.bottom);
        const float desired = float(dpi ? dpi : 96u) / 96.f * pixels;
        const float fit = std::min(viewport.x / 650.f, viewport.y / 380.f);
        const float fontPx = std::round(16.f * std::clamp(std::min(desired, fit), 1.f, 4.f));
        const float scale = fontPx / 16.f;
        const bool resized = m_Viewport.x != viewport.x || m_Viewport.y != viewport.y;
        if (resized && m_Viewport.x > 0 && m_Viewport.y > 0)
        {
            m_fMx *= viewport.x / m_Viewport.x;
            m_fMy *= viewport.y / m_Viewport.y;
        }
        m_Viewport = viewport;
        if (scale == m_fUiScale)
            return resized;

        // Rebuild the default font before NewFrame. Always scale from a fresh
        // default style so switching monitors cannot compound the padding.
        ImGui_ImplDX9_InvalidateDeviceObjects();
        auto& io = ImGui::GetIO();
        io.Fonts->Clear();
        ImFontConfig font;
        font.SizePixels = fontPx;
        font.OversampleH = 2;
        font.OversampleV = 2;
        io.FontDefault = io.Fonts->AddFontDefault(&font);
        auto& style = ImGui::GetStyle();
        style = ImGuiStyle{};
        style.ScaleAllSizes(scale);
        m_fUiScale = scale;
        if (m_pLogger)
            *m_pLogger << "IMGUI dpi=" << dpi << " viewport=" << int(viewport.x) << 'x' << int(viewport.y)
                       << " client=" << client.right << 'x' << client.bottom << " scale=" << scale
                       << " font_px=" << fontPx << '\n'
                       << std::flush;
        return true;
    }

    // Never return into the SA frame after a fatal script error. In particular, InitialCamera
    // cannot proceed without a player. Only the window and the diagnostic UI remain active.
    [[noreturn]] void CDebugMenu::InspectFailure()
    {
        InspectLoop(true);
        std::terminate();
    }

    void CDebugMenu::InspectStop()
    {
        // Keep the VM's real C++ stack and the scheduler cursor intact. Never re-enter Idle.
        struct tPause
        {
            CCutsceneMgr& scene;
            bool paused;
            ~tPause()
            {
                scene.Synchronise(paused);
                reinterpret_cast<void(__cdecl*)()>(sa::addr::ResumeAllSounds)();
                reinterpret_cast<void(__cdecl*)()>(sa::addr::ResumeTimer)();
            }
        };
        reinterpret_cast<void(__cdecl*)()>(sa::addr::SuspendTimer)();
        auto& scene = m_pWorld->m_CutsceneMgr;
        tPause pause{scene, scene.m_bPaused};
        scene.Synchronise(true);
        InspectLoop(false);
        m_Events.clear();
        m_bLmb = m_bRmb = false;
    }

    void CDebugMenu::InspectLoop(bool fatal)
    {
        reinterpret_cast<void(__cdecl*)()>(sa::addr::PauseAllSounds)();
        auto dev = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
        IDirect3DSurface9 *base = nullptr, *target = nullptr;
        D3DDEVICE_CREATION_PARAMETERS creation{};
        D3DSURFACE_DESC desc{};
        IDirect3DSurface9* saved = nullptr;
        D3DVIEWPORT9 viewport{};
        if (dev)
        {
            dev->GetRenderTarget(0, &saved);
            dev->GetViewport(&viewport);
            dev->GetCreationParameters(&creation);
            if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &target)))
            {
                target->GetDesc(&desc);
                dev->SetRenderTarget(0, target);
                if (SUCCEEDED(dev->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0,
                                                      FALSE, &base, nullptr)) &&
                    FAILED(dev->StretchRect(target, nullptr, base, nullptr, D3DTEXF_NONE)))
                {
                    base->Release();
                    base = nullptr;
                }
                target->Release();
            }
        }
        if (m_pLogger)
            *m_pLogger << "FROZEN debugger " << desc.Width << "x" << desc.Height << "\n" << std::flush;
        bool presented = false;
        unsigned failures = 0;
        while (fatal || m_Debugger.m_Run == CScriptDebugger::eRun::Held)
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT || msg.message == WM_CLOSE ||
                    (msg.message == WM_SYSKEYDOWN && msg.wParam == VK_F4))
                {
                    if (!fatal)
                    {
                        m_Debugger.Resume(CScriptDebugger::eRun::Live);
                        PostQuitMessage(0);
                        break;
                    }
                    m_bExitRequested = true;
                }
                else if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN || msg.message == WM_KEYUP)
                {
                    if (msg.message != WM_KEYUP && !(msg.lParam & (1 << 30)))
                    {
                        if (fatal && !Enabled() && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE))
                            m_bExitRequested = true;
                        ProcessKey(unsigned(msg.wParam));
                    }
                    TranslateMessage(&msg);
                    if (m_Events.size() < 256)
                        m_Events.push_back({unsigned(msg.wParam), msg.message != WM_KEYUP, false});
                }
                else if (msg.message == WM_CHAR)
                {
                    if (m_Events.size() < 256)
                        m_Events.push_back({unsigned(msg.wParam), true, true});
                }
                else if (msg.message == WM_MOUSEWHEEL)
                    m_fScroll += float(GET_WHEEL_DELTA_WPARAM(msg.wParam)) / WHEEL_DELTA;
                else
                    DispatchMessageW(&msg);
            }
            if (m_bExitRequested)
            {
                if (base)
                    base->Release();
                ExitProcess(1);
            }
            if (!fatal && ++failures > 60)
            {
                m_Debugger.Resume(CScriptDebugger::eRun::Live);
                if (m_pLogger)
                    *m_pLogger << "Debugger resumed after display loss\n";
                break;
            }
            if (dev && desc.Width && dev->TestCooperativeLevel() == D3D_OK &&
                SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &target)))
            {
                dev->SetRenderTarget(0, target);
                if (!base || FAILED(dev->StretchRect(base, nullptr, target, nullptr, D3DTEXF_NONE)))
                    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff101010, 1.f, 0);
                target->Release();
                POINT pt{};
                RECT area{};
                auto w = creation.hFocusWindow;
                if (w && w == GetForegroundWindow() && GetCursorPos(&pt) && ScreenToClient(w, &pt) &&
                    GetClientRect(w, &area) && area.right && area.bottom)
                {
                    m_fMx = float(pt.x) * desc.Width / area.right;
                    m_fMy = float(pt.y) * desc.Height / area.bottom;
                    m_bLmb = GetKeyState(VK_LBUTTON) < 0;
                    m_bRmb = GetKeyState(VK_RBUTTON) < 0;
                }
                DrawFrame(dev, this);
                if (!fatal && m_Debugger.m_OnPausedDraw)
                    m_Debugger.m_OnPausedDraw();
                const bool shown = SUCCEEDED(dev->Present(nullptr, nullptr, nullptr, nullptr));
                if (shown)
                    failures = 0;
                if (shown && !presented)
                {
                    if (m_pLogger)
                        *m_pLogger << "FROZEN presented popup=" << m_bPopupShown << "\n" << std::flush;
                    presented = true;
                }
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 32, QS_ALLINPUT);
        }
        if (base)
        {
            // A step can enter the debugger again before RenderWare draws another frame.
            if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &target)))
            {
                dev->StretchRect(base, nullptr, target, nullptr, D3DTEXF_NONE);
                target->Release();
            }
            base->Release();
        }
        if (saved)
        {
            dev->SetRenderTarget(0, saved);
            saved->Release();
            dev->SetViewport(&viewport);
        }
    }

    void CDebugMenu::CloseQuick()
    {
        if (m_bQuick)
            m_Feed.Live();
        m_FeedTargets.clear();
        m_bQuick = m_bIgnoreT = m_bLockText = false;
        m_bCancel = m_bSubmit = m_bFocusQuick = false;
        m_Events.clear();
        if (m_Ui)
        {
            m_Ui->m_QuickBuffer.clear();
            m_Ui->m_QuickHistory = {};
        }
    }

    void CDebugMenu::FlushFeed(uint64_t now)
    {
        m_Feed.FlushEvents(now, m_bFeed, m_Names);
        CDebugLog::Drain(m_Feed, now, m_bFeed);
        for (const auto& [site, count] : m_Pending)
        {
            const auto& [raw, status, severity, pc, thread] = site;
            auto name = m_Names.find(raw & 0x7fff);
            auto tone = eFeedTone::Text;
            if (severity >= scm::eScriptSeverity::Error || status >= scm::eOpcodeStatus::Unknown)
                tone = eFeedTone::Error;
            else if (status == scm::eOpcodeStatus::Missing && severity != scm::eScriptSeverity::Info)
                tone = eFeedTone::Warning;
            char text[256];
            const char* level = severity == scm::eScriptSeverity::None ? tag[int(status)] : scm::CScriptOpcodePolicy::Name(severity);
            auto label = name == m_Names.end() ? "?" : name->second.c_str();
            if (status >= scm::eOpcodeStatus::Missing)
                snprintf(text, sizeof(text), "%s %04X %s  %s @%06X", level, raw, label, thread.c_str(), pc);
            else
                snprintf(text, sizeof(text), "%s %04X %s  %s", level, raw, label, thread.c_str());
            m_Feed.Add(text, tone, now, count, m_bFeed || int(raw & 0x7fff) == m_nWatchOp || int(status) == m_nWatchStatus);
        }
        m_Pending.clear();
    }

    void CDebugMenu::DrawFeed(float width, float height, uint64_t now)
    {
        const float font = ImGui::GetFontSize(), step = std::ceil(font * 1.24f);
        const float left = std::round(width * .018f), bottom = std::round(height * .55f);
        const float inputWidth = std::min(width * .56f, 39.f * font);
        const float span = std::min(width * .84f, 36.f * font);
        if (m_bQuick)
        {
            ImGui::SetNextWindowPos({left, bottom + step * .25f});
            ImGui::SetNextWindowSize({inputWidth, ImGui::GetFrameHeight()});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
            const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                               ImGuiWindowFlags_NoMove;
            if (ImGui::Begin("##SCMQuick", nullptr, flags))
            {
                if (m_bFocusQuick)
                {
                    ImGui::SetKeyboardFocusHere();
                    m_bFocusQuick = false;
                }
                if (m_Ui->QuickInput())
                    m_bSubmit = true;
                if (m_bCancel || m_bSubmit)
                {
                    if (m_bSubmit && !m_Ui->m_QuickBuffer.empty())
                    {
                        auto& sys = m_Ui->System();
                        auto& items = sys.Items();
                        const auto first = items.size();
                        sys.RunCommand(m_Ui->m_QuickBuffer);
                        if (items.empty())
                            m_Feed = {};
                        for (size_t i = first; i < items.size(); ++i)
                        {
                            const auto& entry = items[i];
                            const auto tone = entry.m_Type == csys::ERROR ? eFeedTone::Error
                                            : entry.m_Type == csys::WARNING ? eFeedTone::Warning
                                            : entry.m_Type == csys::COMMAND ? eFeedTone::Command : eFeedTone::Text;
                            m_Feed.Add(entry.m_Data, tone, now);
                        }
                    }
                    CloseQuick();
                }
            }
            ImGui::End();
            ImGui::PopStyleVar(3);
        }

        auto draw = ImGui::GetForegroundDrawList();
        m_Feed.SetRows(size_t(std::max(1.f, height * .34f / step)));
        const auto& lines = m_Feed.RenderLines(m_bQuick);
        const float end = m_bQuick && !m_Feed.Browsing() ? float(lines.size()) : m_Feed.ScrollEnd(now);
        const float top = bottom - float(m_Feed.Rows()) * step;
        draw->PushClipRect({left - 4.f, top - 2.f}, {left + span + 4.f, bottom + 2.f}, true);
        const float outline = std::max(1.f, std::round(font / 16.f));
        // Click the snapshot that was actually on screen, even if this frame
        // refreshed a counter, inserted a new line or advanced scrollback.
        std::shared_ptr<const CScriptDebugger::tEvent> selectedEvent;
        if (m_bQuick && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            for (const auto& target : m_FeedTargets)
                if (ImGui::IsMouseHoveringRect(target.min, target.max, false))
                {
                    selectedEvent = target.event;
                    break;
                }
        m_FeedTargets.clear();
        const size_t first = size_t(std::max(0.f, end - float(m_Feed.Rows())));
        for (size_t i = first; i < lines.size() && float(i) < end; ++i)
        {
            const float y = bottom + (float(i) - end) * step;
            const auto& line = lines[i];
            const int a = m_bQuick ? 255 : int(255 * m_Feed.Opacity(line, now));
            const auto color = line.tone == eFeedTone::Error ? IM_COL32(255, 103, 87, a)
                             : line.tone == eFeedTone::Warning ? IM_COL32(255, 174, 52, a)
                             : line.tone == eFeedTone::Success ? IM_COL32(88, 235, 120, a)
                             : line.tone == eFeedTone::Command ? IM_COL32(255, 214, 109, a)
                             : IM_COL32(246, 246, 240, a);
            std::string suffix;
            if (line.count > 1)
                suffix = " (x" + std::to_string(line.count) + ")";
            auto text = line.text;
            if (line.event)
            {
                const auto split = text.find("  ");
                if (split != std::string::npos)
                {
                    suffix += text.substr(split);
                    text.resize(split);
                }
                if (m_bQuick)
                {
                    const float hitWidth = std::min(span, ImGui::CalcTextSize((text + suffix).c_str()).x + font);
                    const ImVec2 min{left, std::max(top, y)}, max{left + hitWidth, std::min(bottom, y + step)};
                    m_FeedTargets.push_back({min, max, line.event});
                    if (ImGui::IsMouseHoveringRect(min, max, false))
                    {
                        draw->AddRectFilled(min, max, IM_COL32(40, 92, 142, 200));
                        const auto& site = line.event->site;
                        ImGui::SetTooltip("Open in F10   |   %04X @%06X   |   trace %llu", site.op, site.pc, site.id);
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    }
                }
            }
            const float room = (line.event ? span : inputWidth) - ImGui::CalcTextSize(suffix.c_str()).x;
            if (ImGui::CalcTextSize(text.c_str()).x > room)
            {
                const char* end = nullptr;
                ImGui::GetFont()->CalcTextSizeA(font, std::max(1.f, room - ImGui::CalcTextSize("...").x), 0.f,
                                                text.c_str(), nullptr, &end);
                text.resize(size_t(end - text.c_str()));
                text += "...";
            }
            text += suffix;
            for (float dx : {-outline, outline})
                for (float dy : {-outline, outline})
                    draw->AddText({left + dx, y + dy}, IM_COL32(0, 0, 0, a), text.c_str());
            draw->AddText({left, y}, color, text.c_str());
        }
        draw->PopClipRect();
        if (selectedEvent)
        {
            m_Debugger.Select(*selectedEvent);
            m_Debugger.Open();
        }
    }

    void CDebugMenu::Draw(IDirect3DDevice9* dev)
    {
        // A stopped script still needs its error and exit path with debug mode off.
        if (!Enabled() && !m_bConsole)
            return;
        const auto now = GetTickCount64();
        FlushFeed(now);
        // Keep the native centre title readable. Preserve the event history
        // and allow explicit console, quick input and scrollback requests.
        if (!m_bConsole && !m_bQuick && !m_Feed.Browsing() &&
            *reinterpret_cast<const char*>(sa::addr::BigMessages))
            return;
        if (!dev || (!m_bConsole && !m_bQuick && m_Feed.Lines().empty()))
            return;
        if (*reinterpret_cast<bool*>(sa::addr::MenuActive) && m_Error.empty() && m_Assertion.empty())
            return;
        if (dev->TestCooperativeLevel() != D3D_OK)
            return;
        D3DVIEWPORT9 vp{};
        if (FAILED(dev->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;
        // RenderWare normally keeps its D3D scene open until ShowRaster.
        // Begin only when necessary and never close a scene owned by the game.
        HRESULT hr = dev->BeginScene();
        if (FAILED(hr) && hr != D3DERR_INVALIDCALL)
            return;
        auto prev = ImGui::GetCurrentContext();
        if (!m_pCtx)
        {
            m_pCtx = ImGui::CreateContext();
            ImGui::SetCurrentContext(m_pCtx);
            ImGui::GetIO().IniFilename = nullptr;
            ImGui::GetIO().LogFilename = nullptr;
            m_bReady = ImGui_ImplDX9_Init(dev);
            m_Ui = std::make_unique<CDebugConsole>();
            Commands();
        }
        ImGui::SetCurrentContext(m_pCtx);
        if (m_bReady)
        {
            float w = float(vp.Width), h = float(vp.Height);
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = {w, h};
            m_bFitConsole |= UpdateScale(dev, io.DisplaySize);
            io.DeltaTime = m_nLastUiMs ? float(std::clamp<uint64_t>(now - m_nLastUiMs, 1, 100)) * .001f : 1.f / 60.f;
            m_nLastUiMs = now;
            if (m_bFocusQuick)
            {
                io.ClearInputKeys();
                io.ClearEventsQueue();
                // Place the quick cursor next to the event list, even on first use
                // before the F10 window has ever been opened.
                m_fMx = w * .24f;
                m_fMy = h * .55f + m_fUiScale * 10.f;
            }
            Inputs(io);
            ImGui_ImplDX9_NewFrame();
            ImGui::NewFrame();
            if (Enabled() && !m_Error.empty())
            {
                m_Ui->Line(csys::ERROR, m_Error);
                m_Error.clear();
                SwitchTab(false);
            }
            if (m_bConsole && m_bFitConsole)
            {
                m_bFitConsole = false;
                ImGui::SetNextWindowSize({w * .94f, h * .82f});
                ImGui::SetNextWindowPos({std::min(w * .03f, 18.f * m_fUiScale), h * .14f});
            }
            if (m_Debugger.m_Run == CScriptDebugger::eRun::Held)
                ImGui::SetNextWindowCollapsed(false);
            if (!m_bConsole)
                DrawFeed(w, h, now);
            else if (Enabled())
                m_Ui->Tabs(m_bShowOpcodes, m_bShowDebugger, m_bSelectTab, [this]() { Table(); },
                           [this]() { m_Debugger.Draw(); });
            else if (m_Assertion.empty())
            {
                ImGui::Begin("Stories error", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
                ImGui::TextWrapped("%s", m_Error.c_str());
                ImGui::TextUnformatted("Press Alt+F4 to exit the game.");
                ImGui::End();
            }
            if (!m_Assertion.empty())
            {
                constexpr auto title = "SCM assertion";
                if (!m_bPopupShown)
                {
                    ImGui::OpenPopup(title);
                    m_bPopupShown = true;
                }
                if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
                {
                    ImGui::PushTextWrapPos(std::min(w * .75f, 650.f * m_fUiScale));
                    ImGui::TextUnformatted(m_Assertion.c_str());
                    ImGui::TextUnformatted(Enabled() ? "Game frozen. F8 exports opcodes."
                                                     : "Game frozen. Press Enter or Esc to exit.");
                    ImGui::PopTextWrapPos();
                    if (Enabled())
                    {
                        if (ImGui::Button("Inspect in F10") || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
                            ImGui::IsKeyPressed(ImGuiKey_Escape))
                            ImGui::CloseCurrentPopup();
                        ImGui::SameLine();
                    }
                    if (ImGui::Button("Exit game"))
                        m_bExitRequested = true;
                    ImGui::EndPopup();
                }
            }
            m_Ui->Trim();
            m_bLockText = m_bConsole && io.WantTextInput;
            ImGui::Render();
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            // RenderWare may reset between any two frames. Do not retain default-pool objects.
            ImGui_ImplDX9_InvalidateDeviceObjects();
        }
        ImGui::SetCurrentContext(prev);
        if (SUCCEEDED(hr))
            dev->EndScene();
    }
} // namespace stories::debug

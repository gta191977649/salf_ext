#include "Platform/SA/Addresses.h"
#include "Debug/DebugMenu.h"
#include "Debug/DebugLog.h"
#include "Core/FileMgr.h"
namespace vcs
{
    void CDebugMenu::Initialise(fs::path data, fs::path build)
    {
        m_Out = build / "opcodes.tsv";
        m_Commands.clear();
        auto read = [&](const char* file, auto& names)
        {
            names.clear();
            std::ifstream input(data / file);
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
                m_Commands.emplace(names[id], id);
            }
        };
        read("opcodes.txt", m_Names);
        read("opcode_aliases.txt", m_Aliases);
        m_bConsole = false;
        m_bFeed = CFileMgr::HasArgument(" -vcs-debug");
        CDebugLog::Enable(m_bFeed);
        m_bShowFps = m_bFeed;
        m_Fps = {};
        m_Feed = {};
        m_Pending.clear();
        m_nWatchOp = m_nWatchStatus = -1;
        CloseQuick();
        if (m_pLogger && CFileMgr::HasArgument(" -vcs-debug"))
            *m_pLogger << "DEBUG F10 console closed\n";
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

    // These handlers commit their allocated handle to the last output argument.
    // Commands without an observable allocation (e.g. random parking) are excluded.
    static bool CreatedElement(const tScriptCommand& command)
    {
        switch (command.op)
        {
        case COMMAND_CREATE_PLAYER:
        case COMMAND_CREATE_CHAR:
        case COMMAND_CREATE_CHAR_AS_PASSENGER:
        case COMMAND_CREATE_CHAR_INSIDE_CAR:
        case COMMAND_CREATE_CAR:
        case COMMAND_CREATE_CAR_GENERATOR:
        case COMMAND_CREATE_OBJECT:
        case COMMAND_CREATE_OBJECT_NO_OFFSET:
        case COMMAND_CREATE_PICKUP:
        case COMMAND_CREATE_PICKUP_WITH_AMMO:
        case COMMAND_CREATE_MONEY_PICKUP:
        case COMMAND_START_SCRIPT_FIRE:
        case COMMAND_START_CAR_FIRE:
        case COMMAND_ADD_SPHERE:
        case COMMAND_ADD_SPHERE_0172:
        case COMMAND_ADD_BLIP_FOR_PICKUP:
        case COMMAND_ADD_BLIP_FOR_COORD_OLD:
        case COMMAND_ADD_BLIP_FOR_CAR:
        case COMMAND_ADD_BLIP_FOR_CHAR:
        case COMMAND_ADD_BLIP_FOR_OBJECT:
        case COMMAND_ADD_BLIP_FOR_COORD:
        case COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_CONTACT_POINT:
        case COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT:
        case COMMAND_ADD_SPRITE_BLIP_FOR_COORD:
        case COMMAND_ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD:
            return !command.args.empty() && command.args.back().ptr && command.args.back().ptr->AsInt() != -1;
        default:
            return false;
        }
    }

    void CDebugMenu::Record(const CRunningScript& t, const tScriptCommand& d, eOpcodeStatus status,
                            eScriptSeverity severity)
    {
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
        if (m_bFeed && status == eOpcodeStatus::Host && CreatedElement(d))
        {
            const auto name = m_Names.find(d.op);
            char text[256];
            snprintf(text, sizeof(text), "%04X %s  %s @%06X", unsigned(d.op),
                     name != m_Names.end() ? name->second.c_str() : "?", t.m_Name.c_str(), unsigned(d.pc));
            CDebugLog::Created(text);
        }
        if ((m_bFeed && status >= eOpcodeStatus::Missing) ||
            (!m_bConsole && (int(d.op) == m_nWatchOp || int(status) == m_nWatchStatus)))
            QueueOpcode(t, d, status, severity);
    }

    void CDebugMenu::QueueOpcode(const CRunningScript& t, const tScriptCommand& d, eOpcodeStatus status,
                                 eScriptSeverity severity)
    {
        // Batch hot loops before formatting. Preserve the failing instruction
        // address while grouping successful calls across a thread's loop sites.
        Site site{d.op | (d.neg ? 0x8000u : 0u), status, severity,
                  status >= eOpcodeStatus::Missing ? d.pc : 0u, t.m_Name};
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
              << '\t' << CScriptOpcodePolicy::Name(severity) << '\n';
        }
        if (manual && f.flush())
            Say("Saved build/opcodes.tsv");
    }

    void CDebugMenu::Freeze(bool on)
    {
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
                const char* severity = CScriptOpcodePolicy::Name(level);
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

    void CDebugMenu::List(int status, int code, eScriptSeverity severity)
    {
        size_t n = 0;
        for (auto& [key, row] : m_Rows)
        {
            auto [op, kind, level] = key;
            if (severity != eScriptSeverity::None && level != severity)
                continue;
            if ((status >= 0 && int(kind) != status) || (code >= 0 && op != unsigned(code)))
                continue;
            Say("%04X %-7s %-7s %-32s %llu hits  %s m=%d ip=%06X", op, tag[int(kind)],
                CScriptOpcodePolicy::Name(level), m_Names[op].c_str(), row.hits,
                row.thread.c_str(), row.mission, row.pc);
            if (code >= 0)
                Say("First: %s", row.first.c_str());
            n++;
        }
        if (code >= 0 && m_Names.contains(code))
        {
            if (!n && severity == eScriptSeverity::None)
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
        if (m_bConsole)
            SwitchTab(true);
        else if (code >= 0)
            Say("Watching %04X %s", unsigned(code), m_Names[code].c_str());
        else
            Say("Watching %s", tag[status]);
    }

    void CDebugMenu::Commands()
    {
        auto& sys = m_Ui->System();
        sys.RegisterCommand(
            "source", "Show active VCS resource override, e.g. source landstal.dff",
            [this](const csys::String& name)
            { Say("%s -> %s", name.m_String.c_str(), VcsSource(name.m_String.c_str())); },
            csys::Arg<csys::String>("filename"));
        sys.RegisterCommand("stats", "Opcode counts", [this]() { Stats(); });
        sys.RegisterCommand("fps", "Show or hide the frame counter (on/off)",
            [this](const csys::String& value)
            {
                if (value.m_String != "on" && value.m_String != "off")
                    return Say("Usage: fps on or fps off");
                m_bShowFps = value.m_String == "on";
                m_Fps = {};
                Say("FPS %s", m_bShowFps ? "on" : "off");
            }, csys::Arg<csys::String>("mode"));
        sys.RegisterCommand("feed", "Show or hide live warnings, errors and created elements (on/off)",
            [this](const csys::String& value)
            {
                if (value.m_String != "on" && value.m_String != "off")
                    return Say("Usage: feed on or feed off");
                m_bFeed = value.m_String == "on";
                CDebugLog::Enable(m_bFeed);
                if (!m_bFeed)
                {
                    m_nWatchOp = m_nWatchStatus = -1;
                    m_Pending.clear();
                    m_Feed = {};
                }
                Say("Debug feed %s", m_bFeed ? "on" : "off");
            }, csys::Arg<csys::String>("mode"));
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
        sys.RegisterCommand(
            "weather", "Set VCS weather 0..7, -1 releases",
            [this](int id)
            {
                if (!m_pWorld || id < -1 || id > 7)
                {
                    Say("Use weather -1 through 7");
                    return;
                }
                m_pWorld->m_Weather.Set(m_pWorld->m_ScriptEngine, id, id >= 0);
                Say("VCS weather %s", id < 0 ? "released" : CWeather::names[id]);
            },
            csys::Arg<int>("id"));
        sys.RegisterCommand("missing", "Decoded without a handler", [this]() { List(2); });
        sys.RegisterCommand("warnings", "List recoverable warnings", [this]() { List(-1, -1, eScriptSeverity::Warning); });
        sys.RegisterCommand("errors", "List isolated errors", [this]() { List(-1, -1, eScriptSeverity::Error); });
        sys.RegisterCommand("fatal", "List blocking errors", [this]() { List(-1, -1, eScriptSeverity::Fatal); });
        sys.RegisterCommand("warning", "Inspect a warning by opcode or Sanny command",
            [this](const csys::String& code)
            {
                int op = Lookup(code.m_String);
                if (op < 0)
                    return Say("Usage: warning 00D9 or warning ADD_ONE_OFF_SOUND");
                List(-1, op, eScriptSeverity::Warning);
            }, csys::Arg<csys::String>("code"));
        sys.RegisterCommand("strict", "Stop at the next missing opcode (on/off)",
            [this](const csys::String& arg)
            {
                if (!m_pWorld || m_pWorld->m_Scripts.m_Mode != eScriptMode::Gameplay)
                    return Say("Test and launch modes are locked.");
                if (arg.m_String != "on" && arg.m_String != "off")
                    return Say("Usage: strict on/off");
                m_pWorld->m_Scripts.m_bStrictOverride = arg.m_String == "on";
                Say("Strict %s", arg.m_String.c_str());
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
                                if (m_bConsole)
                                    SwitchTab(true);
                                else
                                    Say("Watch cleared");
                            });
        sys.RegisterCommand("dump", "Write build/opcodes.tsv", [this]() { Dump(true); });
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
        sys.RegisterCommand("radio", "Inspect VCS radio playback",
                            [this]()
                            {
                                if (!m_pWorld)
                                    return;
                                auto& r = m_pWorld->m_Radio;
                                Say("%d  %s  %s  byte=%u  played=%d", r.m_nChannel,
                                    r.m_aLabels[r.m_nChannel].c_str(), r.m_Device ? "playing" : "idle",
                                    r.GetPosition(), r.m_nCompleted);
                            });
        sys.RegisterCommand(
            "model", "Show a model's SA slot",
            [this](int id)
            {
                if (m_pWorld)
                    Say("VCS %d -> SA %d", id, m_pWorld->m_ModelInfo.GetModelId(id));
            },
            csys::Arg<int>("id"));
        sys.RegisterCommand(
            "tune", "Select VCS station 0..8, 9 off (in vehicle)",
            [this](int id)
            {
                if (!m_pWorld || !m_pWorld->m_Radio.m_bInCar || id < 0 || id > 9)
                {
                    Say("Enter a vehicle and use tune 0 through tune 9");
                    return;
                }
                m_nSelectRadio = id;
                Say("Tuned: %s", m_pWorld->m_Radio.m_aLabels[id].c_str());
            },
            csys::Arg<int>("station"));
        sys.RegisterCommand("skip", "Skip current opening segment", [this]() { m_bSkipRequested = true; });
    }

    void CDebugMenu::Mouse()
    {
        if (!m_bConsole || *reinterpret_cast<bool*>(sa::addr::MenuActive))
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
        io.MouseDrawCursor = m_bConsole;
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
        if (k == VK_F10)
        {
            CloseQuick();
            m_bConsole = !m_bConsole;
            m_Events.clear();
            m_bLockText = false;
            return true;
        }
        if (!m_bConsole && (k == VK_PRIOR || k == VK_NEXT))
            return m_Feed.Page(k == VK_PRIOR, GetTickCount64());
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
        const float fontPx = std::round(13.f * std::clamp(std::min(desired, fit), 1.f, 4.f));
        const float scale = fontPx / 13.f;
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
        reinterpret_cast<void(__cdecl*)()>(sa::addr::PauseAllSounds)();
        auto dev = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
        IDirect3DSurface9 *base = nullptr, *target = nullptr;
        D3DDEVICE_CREATION_PARAMETERS creation{};
        D3DSURFACE_DESC desc{};
        if (dev)
        {
            dev->GetCreationParameters(&creation);
            if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &target)))
            {
                target->GetDesc(&desc);
                dev->SetRenderTarget(0, target);
                if (SUCCEEDED(dev->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE,
                                                      0, FALSE, &base, nullptr)) &&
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
        for (;;)
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT || msg.message == WM_CLOSE ||
                    (msg.message == WM_SYSKEYDOWN && msg.wParam == VK_F4))
                    m_bExitRequested = true;
                else if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN || msg.message == WM_KEYUP)
                {
                    if (msg.message != WM_KEYUP && !(msg.lParam & (1 << 30)))
                    {
                        if (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)
                            m_bPopupShown = true;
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
                Draw(dev);
                if (SUCCEEDED(dev->Present(nullptr, nullptr, nullptr, nullptr)) && !presented)
                {
                    if (m_pLogger)
                        *m_pLogger << "FROZEN presented popup=" << m_bPopupShown << "\n" << std::flush;
                    presented = true;
                }
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 32, QS_ALLINPUT);
        }
    }

    void CDebugMenu::CloseQuick()
    {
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
        m_Feed.Expire(now);
        CDebugLog::Drain(m_Feed, now);
        for (const auto& [site, count] : m_Pending)
        {
            const auto& [raw, status, severity, pc, thread] = site;
            auto name = m_Names.find(raw & 0x7fff);
            auto tone = eFeedTone::Text;
            if (severity >= eScriptSeverity::Error || status >= eOpcodeStatus::Unknown)
                tone = eFeedTone::Error;
            else if (status == eOpcodeStatus::Missing && severity != eScriptSeverity::Info)
                tone = eFeedTone::Warning;
            char text[256];
            const char* level = severity == eScriptSeverity::None ? tag[int(status)] : CScriptOpcodePolicy::Name(severity);
            auto label = name == m_Names.end() ? "?" : name->second.c_str();
            if (status >= eOpcodeStatus::Missing)
                snprintf(text, sizeof(text), "%s %04X %s  %s @%06X", level, raw, label, thread.c_str(), pc);
            else
                snprintf(text, sizeof(text), "%s %04X %s  %s", level, raw, label, thread.c_str());
            m_Feed.Add(text, tone, now, count);
        }
        m_Pending.clear();
    }

    void CDebugMenu::DrawFeed(float width, float height, uint64_t now)
    {
        const float font = ImGui::GetFontSize(), step = std::ceil(font * 1.24f);
        const float left = std::round(width * .018f), bottom = std::round(height * .55f);
        const float span = std::min(width * .56f, 39.f * font);
        if (m_bQuick)
        {
            ImGui::SetNextWindowPos({left, bottom + step * .25f});
            ImGui::SetNextWindowSize({span, ImGui::GetFrameHeight()});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
            const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoMouseInputs;
            if (ImGui::Begin("##SCMQuick", nullptr, flags))
            {
                if (m_bFocusQuick)
                {
                    ImGui::SetKeyboardFocusHere();
                    m_bFocusQuick = false;
                }
                m_Ui->QuickInput();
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
        const auto& lines = m_Feed.RenderLines();
        const float end = m_Feed.ScrollEnd(now);
        const float top = bottom - float(m_Feed.Rows()) * step;
        draw->PushClipRect({left - 4.f, top - 2.f}, {left + span + 4.f, bottom + 2.f}, true);
        const float outline = std::max(1.f, std::round(font / 16.f));
        const size_t first = size_t(std::max(0.f, end - float(m_Feed.Rows())));
        for (size_t i = first; i < lines.size() && float(i) < end; ++i)
        {
            const float y = bottom + (float(i) - end) * step;
            const auto& line = lines[i];
            const int a = int(255 * m_Feed.Opacity(line, now));
            const auto color = line.tone == eFeedTone::Error ? IM_COL32(255, 103, 87, a)
                             : line.tone == eFeedTone::Warning ? IM_COL32(255, 174, 52, a)
                             : line.tone == eFeedTone::Success ? IM_COL32(88, 235, 120, a)
                             : line.tone == eFeedTone::Command ? IM_COL32(255, 214, 109, a)
                             : IM_COL32(246, 246, 240, a);
            std::string suffix;
            if (line.count > 1)
                suffix = " (x" + std::to_string(line.count) + ")";
            const float room = span - ImGui::CalcTextSize(suffix.c_str()).x;
            auto text = line.text;
            if (ImGui::CalcTextSize(text.c_str()).x > room)
            {
                const char* end = nullptr;
                ImGui::GetFont()->CalcTextSizeA(font, std::max(1.f, room - ImGui::CalcTextSize("...").x),
                                                0.f, text.c_str(), nullptr, &end);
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
    }

    void CDebugMenu::Draw(IDirect3DDevice9* dev)
    {
        if (dev && m_bShowFps)
            m_Fps.Draw(dev, GetTickCount64());
        const auto now = GetTickCount64();
        FlushFeed(now);
        if (!dev || (!m_bConsole && !m_bQuick && m_Feed.Lines().empty()))
            return;
        if (!m_bConsole && (*reinterpret_cast<bool*>(sa::addr::MenuActive) ||
                            (!m_bQuick && m_Feed.Lines().empty())))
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
            }
            Inputs(io);
            ImGui_ImplDX9_NewFrame();
            ImGui::NewFrame();
            if (!m_Error.empty())
            {
                m_Ui->Line(csys::ERROR, m_Error);
                m_Error.clear();
                SwitchTab(false);
            }
            if (m_bConsole && m_bFitConsole)
            {
                m_bFitConsole = false;
                ImGui::SetNextWindowSize({w * .94f, h * .82f});
                ImGui::SetNextWindowPos(
                    {std::min(w * .03f, 18.f * m_fUiScale), std::min(h * .05f, 24.f * m_fUiScale)});
            }
            if (m_bConsole)
                m_Ui->Tabs(m_bShowOpcodes, m_bSelectTab, [this]() { Table(); });
            else
                DrawFeed(w, h, now);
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
                    ImGui::TextUnformatted("Game frozen. F8 exports opcodes. Trace saved in build/assertion.txt.");
                    ImGui::PopTextWrapPos();
                    if (ImGui::Button("Inspect in F10") || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
                        ImGui::IsKeyPressed(ImGuiKey_Escape))
                        ImGui::CloseCurrentPopup();
                    ImGui::SameLine();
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
} // namespace vcs

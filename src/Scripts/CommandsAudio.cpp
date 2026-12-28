#include "Animation/AnimBlendAssociation.h"
#include "Platform/SA/Addresses.h"
#include "Cutscenes/CutsceneManager.h"
#include "World/World.h"
#include "Core/FileMgr.h"
#include "Cutscenes/CutsceneData.h"
#include "Cutscenes/CutsceneAssets.h"
namespace vcs
{
    bool CCutsceneMgr::ProcessCutsceneCommands(CRunningScript& t, const tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        switch (d.op)
        {
        case COMMAND_UNKNOWN_AUDIO_COMMAND_4817:
            // 0x1C2030 sets the per-slot bit tested at 0x1C6B78 before
            // automatic release. Explicit release still takes precedence.
            if (h < 0 || h >= 5)
                return false;
            m_RetainedSlots.insert(h);
            break;
        case COMMAND_ADD_ONE_OFF_SOUND:
        {
            const int sound = a.at(3).AsInt();
            float distance = 0.f;
            if ((sound == 68 || sound == 69) && m_World.m_Player.m_bSpawned)
            {
                const CVector source{a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()};
                distance = (m_World.GetPosition(m_World.m_Player.m_nActor) - source).GetLength();
            }
            return m_ScriptTone.PlayEffect(sound, distance);
        }
        case COMMAND_UNKNOWN_AUDIO_COMMAND_7659:
            m_nAudioMode = u8(h);
            break;
        case COMMAND_CLEAR_PAGER:
            m_World.m_Hud.m_Pager.ClearMessages();
            m_World.m_Scripts.m_Log << "PAGER clear\n" << std::flush;
            break;
        case COMMAND_ADD_PAGER_MESSAGE:
        case COMMAND_ADD_PAGER_MESSAGE_WITH_NUMBER:
        {
            const bool numbered = d.op == COMMAND_ADD_PAGER_MESSAGE_WITH_NUMBER;
            const size_t first = numbered ? 2 : 1;
            if (a.size() != first + 3 || a.back().AsInt() != 0)
                return false;
            const auto& key = a[0].val.str;
            const auto& table = m_Messages.contains(key) ? m_Messages : m_CaptionText;
            auto line = table.find(key);
            if (line == table.end() || line->second.empty())
                return false;
            auto& pager = m_World.m_Hud.m_Pager;
            const auto speed = uint16_t(a[first].AsInt()), priority = uint16_t(a[first + 1].AsInt());
            std::optional<int> number;
            if (numbered)
                number = a[1].AsInt();
            const bool added = pager.AddMessage(line->second, speed, priority, number);
            m_World.m_Scripts.m_Log << "PAGER " << (added ? "add " : "full ") << key << " speed=" << speed
                                    << " priority=" << priority << " queued=" << pager.Count() << "\n" << std::flush;
            break;
        }
        case COMMAND_PLAY_MISSION_PASSED_TUNE:
            if (h != 1)
                return false;
            try
            {
                m_PassedTune.Load(fs::path(rootDir) / "audio/MISCOM2.wav");
                m_PassedTune.Play();
            }
            catch (const std::runtime_error& e)
            {
                m_PassedTune.Close();
                if (!m_World.m_Scripts.IsGameplay())
                    throw;
                m_World.m_Scripts.m_RejectReason = std::string("MISCOM2.wav ") + e.what();
                return false;
            }
            m_World.m_Scripts.m_Log << "MISSION_TUNE start MISCOM2 duration=" << m_PassedTune.GetLength()
                                    << " mission=" << t.m_nMissionId << "\n" << std::flush;
            break;
        case COMMAND_CLEAR_BIG_MESSAGES:
            reinterpret_cast<void(__cdecl*)(bool)>(sa::addr::ClearMessages)(false);
            break;
        case COMMAND_PRINT_BIG:
        case COMMAND_PRINT_WITH_NUMBER_BIG:
        {
            // Contact threads can display a title before the mission segment starts.
            auto it = m_GameText.find(a[0].val.str);
            if (it == m_GameText.end())
                return false;
            int style = std::clamp(a.back().AsInt() - 1, 0, 6);
            if (d.op == COMMAND_PRINT_BIG)
                reinterpret_cast<void(__cdecl*)(const char*, unsigned, int)>(sa::addr::AddBigMessage)(
                    it->second.c_str(), a[1].AsInt(), style);
            else
                reinterpret_cast<void(__cdecl*)(const char*, unsigned, int, int, int, int, int, int, int)>(
                    sa::addr::AddBigMessageWithNumber)(it->second.c_str(), a[2].AsInt(), style, a[1].AsInt(), -1,
                                                       -1, -1, -1, -1);
            m_World.m_Scripts.m_Log << "MESSAGE " << it->first << " " << it->second << "\n" << std::flush;
            break;
        }
        case COMMAND_PRINT_SOON:
        case COMMAND_CLEAR_THIS_PRINT:
        {
            const auto it = m_Messages.find(a.at(0).val.str);
            if (it == m_Messages.end())
                return false;
            if (d.op == COMMAND_CLEAR_THIS_PRINT)
                reinterpret_cast<void(__cdecl*)(const char*)>(sa::addr::ClearThisPrint)(it->second.c_str());
            else
                reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, bool)>(
                    sa::addr::AddMessageQueue)(it->second.c_str(), a.at(1).AsInt(), a.at(2).AsInt(), false);
            break;
        }
        case COMMAND_PRINT_WITH_2_NUMBERS_NOW:
        case COMMAND_TEXT_2NUMBERS_HIGHPRIORITY:
        {
            const auto& key = a.at(0).val.str;
            const auto& table = m_Messages.contains(key) ? m_Messages : m_CaptionText;
            const auto line = table.find(key);
            if (line == table.end())
                return false;
            using PrintNumbers = void(__cdecl*)(const char*, unsigned, unsigned short, int, int, int, int, int, int, bool);
            const auto print = reinterpret_cast<PrintNumbers>(d.op == COMMAND_PRINT_WITH_2_NUMBERS_NOW
                                                                  ? sa::addr::AddMessageJumpQWithNumber
                                                                  : sa::addr::AddMessageWithNumberQ);
            print(line->second.c_str(), a[3].AsInt(), a[4].AsInt(), a[1].AsInt(), a[2].AsInt(), -1, -1, -1, -1, false);
            m_World.m_Scripts.m_Log << "MESSAGE " << key << " " << line->second << "\n" << std::flush;
            break;
        }
        case COMMAND_PRINT_NOW:
        case COMMAND_PRINT_HELP:
        case COMMAND_PRINT_HELP_FOREVER_VERSION_B:
        case COMMAND_PRINT_HELP_FOREVER:
        case COMMAND_PRINT_HELP_PERMANENT_ALWAYS_ALLOW:
        case COMMAND_PRINT_HELP_ALWAYS_ALLOW:
        {
            auto it = m_Messages.find(a[0].val.str);
            if (it == m_Messages.end())
                return false;
            const bool permanent = d.op == COMMAND_PRINT_HELP_FOREVER || d.op == COMMAND_PRINT_HELP_FOREVER_VERSION_B ||
                                   d.op == COMMAND_PRINT_HELP_PERMANENT_ALWAYS_ALLOW;
            if (d.op == COMMAND_PRINT_HELP || d.op == COMMAND_PRINT_HELP_ALWAYS_ALLOW || permanent)
            {
                // Resident shop menus can request the same persistent hint on every
                // script tick. Reposting it restarts SA's fade and adds duplicate briefs.
                if (permanent && m_PermanentHelp == it->second &&
                    *reinterpret_cast<const int*>(sa::addr::HelpMessageState) != 0)
                    break;
                reinterpret_cast<void(__cdecl*)(const char*, bool, bool, bool)>(sa::addr::SetHelpMessage)(
                    it->second.c_str(), false, permanent, true);
                m_PermanentHelp = permanent ? it->second : "";
            }
            else
                Print(it->second, a[1].AsInt());
            m_World.m_Scripts.m_Log << "MESSAGE " << it->first << " " << it->second << "\n" << std::flush;
            break;
        }
        case COMMAND_IS_HELP_MESSAGE_BEING_DISPLAYED:
            // SLUS-21590 361968 -> 323008 reads the pager slide state (4883E0).
            // The help box has a separate predicate at 31C310. Confusing them
            // makes a new hint cancel its own wait on the next script tick.
            test(m_World.m_Hud.m_Pager.IsDisplayed());
            break;
        case COMMAND_CLEAR_HELP:
            m_PermanentHelp.clear();
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_HELP);
            break;
        case COMMAND_CLEAR_PRINTS:
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_PRINTS);
            break;
        case COMMAND_LOAD_CUTSCENE:
            LoadCutsceneData(a[0].val.str);
            break;
        case COMMAND_HAS_CUTSCENE_LOADED:
            test(m_bLoaded);
            break;
        case COMMAND_START_CUTSCENE:
            StartCutscene(m_nPreviewOffset);
            break;
        case COMMAND_HAS_CUTSCENE_FINISHED:
            test(HasCutsceneFinished());
            break;
        case COMMAND_CLEAR_CUTSCENE:
            DeleteCutsceneData();
            break;
        case COMMAND_REQUEST_ANIMS:
            m_AnimationGroups.insert(h);
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
            break;
        case COMMAND_REMOVE_ANIMS:
            if (m_AnimationGroups.erase(h) && m_AnimationGroups.empty())
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ANIMATION, "vcposes");
            break;
        case COMMAND_HAVE_ANIMS_LOADED:
            test(m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"));
            break;
        case COMMAND_UNKNOWN_CHAR_CHECK_COMMAND_5936:
        {
            int id = a.at(1).AsInt();
            if (!m_Poses.contains(id))
                return false;
            auto name = "v" + std::to_string(id);
            test(m_World.IsPedValid(h) &&
                 m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, h, name.c_str()));
            break;
        }
        case COMMAND_UNKNOWN_COMMAND_6825:
        case COMMAND_UNKNOWN_CHAR_ANIMATION_COMMAND_18F3:
        case COMMAND_UNKNOWN_CHAR_ANIMATION_6727:
        {
            if (!m_World.IsPedValid(h))
                return false;
            int id = a[d.op == COMMAND_UNKNOWN_COMMAND_6825 ? 1 : 2].AsInt();
            if (!m_Poses.contains(id))
                return false;
            auto& pose = m_Poses.at(id);
            auto name = "v" + std::to_string(id);
            auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!entity)
                return false;
            auto clump = *reinterpret_cast<void**>(entity + 0x18);
            if (!clump)
                return false;
            if (d.op == COMMAND_UNKNOWN_COMMAND_6825)
            {
                auto assoc = reinterpret_cast<u8*(__cdecl*)(void*, const char*)>(sa::addr::GetAssociation)(
                    clump, name.c_str());
                if (assoc)
                {
                    *reinterpret_cast<float*>(assoc + 0x1c) = a[2].AsFloat();
                    *reinterpret_cast<uint16_t*>(assoc + 0x2e) |=
                        CAnimBlendAssociation::REMOVE_ON_BLEND | CAnimBlendAssociation::REMOVE_ON_FINISH;
                }
                break;
            }
            if (a[1].AsInt() != pose.group)
                return false;
            // Ambient actors can request the same looping pose each tick. Avoid
            // restarting the association or flooding the diagnostics on each frame.
            if (d.op == COMMAND_UNKNOWN_CHAR_ANIMATION_COMMAND_18F3 &&
                (pose.flags & CAnimBlendAssociation::LOOPED) &&
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, h, name.c_str()))
                break;
            if (!m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"))
            {
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            }
            auto block = reinterpret_cast<void*(__cdecl*)(const char*)>(sa::addr::GetAnimationBlock)("vcposes");
            if (!block)
                return false;
            auto clip =
                reinterpret_cast<void*(__cdecl*)(const char*, void*)>(sa::addr::GetAnimation)(name.c_str(), block);
            if (!clip)
                return false;
            // The PS2 association specifies loop/partial/fade flags. The last
            // operand of 04B4 is a floating blend rate, not a repetition count.
            float rate = d.op == COMMAND_UNKNOWN_CHAR_ANIMATION_6727 ? a[3].AsFloat() : 8.f;
            const int flags = CAnimBlendAssociation::ToScriptFlags(pose.flags);
            auto assoc = reinterpret_cast<void*(__cdecl*)(void*, void*, int, float)>(sa::addr::BlendAnimation)(
                clump, clip, flags, std::clamp(rate, .01f, 1000.f));
            if (d.op == COMMAND_UNKNOWN_CHAR_ANIMATION_6727)
                test(assoc != nullptr);
            m_World.m_Scripts.m_Log << "GESTURE " << h << " " << name << " " << pose.name << " blend=" << rate
                                    << " active=" << (assoc != nullptr) << "\n"
                                    << std::flush;
            if (!assoc)
                return false;
            break;
        }
        case COMMAND_GET_FREE_MISSION_AUDIO_SLOT:
        {
            int slot = -1;
            for (int n = 0; n < 5; n++)
                if (!m_Slots.contains(n) || !m_Slots[n].m_Device ||
                    (m_Slots[n].Done() && !m_RetainedSlots.contains(n)))
                {
                    slot = n;
                    break;
                }
            a[0].Set(slot);
            break;
        }
        case COMMAND_UNKNOWN_AUDIO_COMMAND_6363:
        case COMMAND_LOAD_MISSION_AUDIO:
        {
            int n = d.op == COMMAND_UNKNOWN_AUDIO_COMMAND_6363 ? a[2].AsInt() : h;
            auto& key = a[d.op == COMMAND_UNKNOWN_AUDIO_COMMAND_6363 ? 0 : 1].val.str;
            if (!m_Lines.contains(key))
                return false;
            Require(n >= 0 && n < 5, "bad voice slot");
            m_Names[n] = key;
            if (d.op == COMMAND_UNKNOWN_AUDIO_COMMAND_6363)
            {
                const auto& label = a[1].val.str;
                if (auto it = m_Messages.find(label); it != m_Messages.end())
                    m_Lines[key] = it->second;
            }
            m_EndedSlots.erase(n);
            m_ReleaseSlots.erase(n);
            m_RetainedSlots.erase(n);
            m_Slots[n].Load(fs::path(rootDir) / "audio" / (key + ".wav"));
            m_World.m_Scripts.m_Log << "AUDIO loaded " << key << " slot=" << n << "\n" << std::flush;
            break;
        }
        case COMMAND_HAS_MISSION_AUDIO_LOADED:
            test(m_Slots.contains(h) && m_Slots[h].m_Device);
            break;
        case COMMAND_PLAY_MISSION_AUDIO:
            if (!m_Names.contains(h))
                return false;
            if (m_RetainedSlots.contains(h) && m_Slots[h].Done())
            {
                m_Slots[h].Close();
                m_Slots[h].Load(fs::path(rootDir) / "audio" / (m_Names.at(h) + ".wav"));
                m_EndedSlots.erase(h);
            }
            m_Slots[h].Play();
            if (!m_Lines.at(m_Names[h]).empty())
                Print(m_Lines.at(m_Names[h]), m_Slots[h].GetLength());
            m_World.m_Scripts.m_Log << "AUDIO playing " << m_Names[h] << "\n" << std::flush;
            break;
        case COMMAND_HAS_MISSION_AUDIO_FINISHED:
            // The script can clear a slot before reaching its wait, for example
            // when the speaker was removed. The SA audio query treats an empty
            // slot as idle. A loaded voice still waits for the device's completion.
            test(!m_Slots.contains(h) || !m_Slots.at(h).m_Device || m_EndedSlots.contains(h));
            break;
        case COMMAND_UNKNOWN_AUDIO_COMMAND_0648:
            if (!m_Names.contains(h))
                return false;
            a[1].Set(int(m_Slots[h].GetLength()));
            break;
        case COMMAND_CLEAR_MISSION_AUDIO:
            m_RetainedSlots.erase(h);
            if (m_Slots.contains(h))
            {
                m_Slots[h].Close();
                m_Names.erase(h);
            }
            break;
        case COMMAND_GET_MISSION_AUDIO_SLOT_UNKNOWN_5634:
        {
            int busy = 0;
            for (auto& [id, voice] : m_Slots)
                busy += voice.m_Device && !voice.Done();
            a.at(0).Set(busy);
            break;
        }
        case COMMAND_UNKNOWN_MISSION_AUDIO_SLOT_COMMAND_751F:
            m_RetainedSlots.erase(h);
            if (h < 0 || h >= 5)
                return false;
            if (auto it = m_Slots.find(h); it != m_Slots.end())
            {
                if (it->second.m_bPlayed && !it->second.Done())
                {
                    m_ReleaseSlots.insert(h);
                    break;
                }
                it->second.Close();
                m_Names.erase(h);
                m_EndedSlots.erase(h);
            }
            break;
        default:
            return m_World.ProcessWorldCommands(t, d);
        }
        return true;
    }
} // namespace vcs

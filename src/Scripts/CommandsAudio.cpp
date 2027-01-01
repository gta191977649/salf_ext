#include "Core/GameResources.h"
#include "Installer/SpeechBank.h"
#include "Animation/AnimBlendAssociation.h"
#include "Platform/SA/Addresses.h"
#include "Cutscenes/CutsceneManager.h"
#include "World/World.h"
#include "Platform/SA/Host.h"
#include "Core/FileMgr.h"
#include "Cutscenes/CutsceneData.h"
#include "Cutscenes/CutsceneAssets.h"
namespace stories
{
    static u32 EmpireColour(const scm::tScriptCommand& d)
    {
        const auto& a = d.args;
        return u32(u8(a[1].AsInt())) | u32(u8(a[2].AsInt())) << 8 | u32(u8(a[3].AsInt())) << 16 |
               u32(u8(a[4].AsInt())) << 24;
    }

    // SA US 1.0 CMessages::Process compares now with created + duration
    // BEFORE this frame's Stories scheduler. Keep only our own jump-queue
    // entry alive until the next VM tick, then let SA advance it normally.
    struct tBrief
    {
        const char* text;
        u32 flagsAndPadding, duration, created;
        std::byte fields[0x20];
    };
    static_assert(sizeof(tBrief) == 0x30 && offsetof(tBrief, duration) == 8);

    void CCutsceneMgr::HoldFrameBrief(const char* text, unsigned duration)
    {
        m_pFrameBrief = nullptr;
        if (!scm::CScriptVM::IsFrameBrief(duration))
            return;
        auto& first = *reinterpret_cast<tBrief*>(sa::addr::BriefMessages);
        if (first.text == text && first.duration == duration)
        {
            m_pFrameBrief = text;
            first.duration = UINT32_MAX - first.created;
        }
    }

    void CCutsceneMgr::ReleaseFrameBrief()
    {
        if (!m_pFrameBrief)
            return;
        auto& first = *reinterpret_cast<tBrief*>(sa::addr::BriefMessages);
        if (first.text == m_pFrameBrief && first.created + first.duration == UINT32_MAX)
            first.duration = 0;
        m_pFrameBrief = nullptr;
    }

    const char* CCutsceneMgr::RetainText(const std::string& text)
    {
        // Store only distinct GXT strings, never formatted per-frame values.
        return m_QueuedText.insert(text).first->c_str();
    }

    void CCutsceneMgr::ShowBigMessage(unsigned style, const std::string& text, unsigned duration,
                                      std::optional<int> number, int secondNumber, int thirdNumber)
    {
        const char* message = RetainText(text);
        if (number)
            reinterpret_cast<void(__cdecl*)(const char*, unsigned, int, int, int, int, int, int, int)>(
                sa::addr::AddBigMessageWithNumber)(message, duration, style, *number, secondNumber, thirdNumber, -1, -1, -1);
        else
            reinterpret_cast<void(__cdecl*)(const char*, unsigned, int)>(sa::addr::AddBigMessage)(message, duration,
                                                                                                  style);
    }

    void CCutsceneMgr::FlushExtraMessage()
    {
        // Stories has an eighth channel. Its message survives CLEAR_SMALL_PRINTS
        // between the reason and the title. SA has only seven big-message slots.
        const auto owner = std::exchange(m_FailureTitleOwner, std::nullopt);
        if (!m_ExtraMessage)
            return;
        auto extra = std::move(*m_ExtraMessage);
        m_ExtraMessage.reset();
        if (owner != extra.owner)
        {
            // Standalone announcements such as race countdowns.
            ShowBigMessage(BigStyles - 1, extra.text, extra.duration, extra.number, extra.secondNumber, extra.thirdNumber);
            return;
        }
        const char* reason = RetainText(extra.text);
        if (extra.number)
            reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, int, int, int, int, int, int,
                                            bool)>(sa::addr::AddMessageJumpQWithNumber)(
                reason, extra.duration, 1, *extra.number, extra.secondNumber, extra.thirdNumber, -1, -1, -1, false);
        else
            reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, bool)>(
                sa::addr::AddMessageJump)(reason, extra.duration, 1, false);
    }

    static void ReserveNextBrief()
    {
        // SLUS-21590 0x3B0450 keeps the current caption, moves slots 1..6
        // back one cell and discards the last. The SA queue at 0x69E3D0
        // scans for the first unused text pointer and timestamps the entry.
        auto queue = reinterpret_cast<tBrief*>(sa::addr::BriefMessages);
        if (!queue[0].text)
            return;
        std::copy_backward(queue + 1, queue + 7, queue + 8);
        queue[1] = {};
    }

    bool CCutsceneMgr::ProcessCutsceneCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        switch (d.operation)
        {
        case scm::eOperation::LoadEmpireHud:
            return m_World.m_Hud.m_Empire.Load(t.m_nOwnerId);
        case scm::eOperation::UnknownDisableEmpireDisplay:
            m_World.m_Hud.m_Empire.Unload();
            break;
        case scm::eOperation::UnknownEmpireDisplayCommand8542:
            m_World.m_Hud.m_Empire.Clear();
            break;
        case scm::eOperation::UnknownEmpireDisplayCommand7317:
        case scm::eOperation::UnknownEmpireDisplayCommand91e4:
        case scm::eOperation::UnknownEmpireDisplayCommand6b43:
        case scm::eOperation::UnknownEmpireDisplayCommand3866:
        case scm::eOperation::UnknownEmpireDisplayCommand7217:
        case scm::eOperation::UnknownEmpireDisplayCommand6438:
        {
            auto panel = m_World.m_Hud.m_Empire.Panel(h, t.m_nOwnerId);
            if (!panel)
                return false;
            if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand6438)
                panel->labels.clear();
            else if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand7317)
                panel->visible = a[1].AsInt() != 0;
            else if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand91e4)
            {
                panel->x = a[1].AsInt();
                panel->y = a[2].AsInt();
            }
            else if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand6b43)
            {
                panel->width = a[1].AsInt();
                panel->height = a[2].AsInt();
            }
            else
            {
                auto& colour = d.operation == scm::eOperation::UnknownEmpireDisplayCommand3866 ? panel->background
                                                                                               : panel->border;
                colour = EmpireColour(d);
            }
            break;
        }
        case scm::eOperation::UnknownEmpireDisplayCommand8527:
        case scm::eOperation::UnknownEmpireDisplayCommand0471:
        case scm::eOperation::DrawEmpireBoxWithText:
        {
            // 0x265E24, 0x265F58 and 0x26648C read the text or texture key first.
            auto& hud = m_World.m_Hud.m_Empire;
            auto panel = hud.Panel(a[1].AsInt(), t.m_nOwnerId);
            if (!panel || !a.back().ptr)
                return false;
            const auto& key = a[0].val.str;
            tEmpireLabel label;
            label.x = a[2].AsInt();
            label.y = a[3].AsInt();
            const bool image = d.operation == scm::eOperation::DrawEmpireBoxWithText;
            if (image)
            {
                label.width = a[4].AsInt();
                label.height = a[5].AsInt();
            }
            else
            {
                const auto& table = m_Messages.contains(key) ? m_Messages : m_CaptionText;
                auto it = table.find(key);
                if (it == table.end())
                    return false;
                label.text = it->second;
                if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand0471)
                {
                    const int count = a[4].AsInt();
                    if (count < 0 || count > 6)
                        return false;
                    for (int i = 0; i < count; ++i)
                        if (auto pos = label.text.find("~1~"); pos != std::string::npos)
                            label.text.replace(pos, 3, std::to_string(a[5 + i].AsInt()));
                }
            }
            int id = hud.Add(*panel, std::move(label), image ? key : "");
            if (id < 0)
                return false;
            a.back().Set(id);
            break;
        }
        case scm::eOperation::UnknownEmpireDisplayCommand5372:
        case scm::eOperation::UnknownEmpireDisplayCommand7492:
        case scm::eOperation::UnknownEmpireDisplayCommand9274:
        case scm::eOperation::UnknownEmpireDisplayCommand8917:
        {
            auto label = m_World.m_Hud.m_Empire.Find(h);
            if (!label)
                return false;
            if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand5372)
                label->colour = EmpireColour(d);
            else if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand7492)
                label->scale = a[1].AsFloat();
            else if (d.operation == scm::eOperation::UnknownEmpireDisplayCommand9274)
                label->font = a[1].AsInt();
            else
                label->alignment = a[1].AsInt();
            break;
        }
        case scm::eOperation::UnknownAudioCommand4817:
            // 0x1C2030 sets the per-slot bit tested at 0x1C6B78 before
            // automatic release. Explicit release still takes precedence.
            if (h < 0 || h >= 5)
                return false;
            m_RetainedSlots.insert(h);
            break;
        case scm::eOperation::AddContinuousSound:
        {
            if (!a.at(4).ptr)
                return false;
            const CVector pos{a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()};
            if (!std::isfinite(pos.GetLength()))
                return false;
            int handle;
            do
                handle = int(++m_nNextSound & 0x7fffffff);
            while (!handle || m_Sounds.contains(handle));
            if (!m_Sounds[handle].Create(a[3].AsInt(), pos, t.m_nOwnerId))
            {
                m_Sounds.erase(handle);
                return false;
            }
            a[4].Set(handle);
            m_World.m_Scripts.m_Log << "SFX loop id=" << a[3].AsInt() << " ref=" << handle << "\n";
            break;
        }
        case scm::eOperation::RemoveSound:
            m_Sounds.erase(h);
            break;
        case scm::eOperation::PoliceRadioMessage:
        {
            // 0x229240 -> 0x2A20D8 -> 0x22D378. Leave room for a whole
            // report. The PS2 end marker is not a playable sample.
            if (m_nAudioMode == 2 || m_PoliceQueue.size() > 50)
                break;
            const auto report = m_World.m_Zones.PoliceReport({a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()});
            if (!report.empty() && m_PoliceSamples.empty())
                IndexMissionSpeech();
            for (auto sample : report)
                if (!m_PoliceSamples.contains(sample))
                    return false;
            m_PoliceQueue.insert(m_PoliceQueue.end(), report.begin(), report.end());
            m_World.m_Scripts.m_Log << "POLICE RADIO queued=" << report.size() << '\n';
            break;
        }
        case scm::eOperation::AddOneOffSound:
        {
            const int sound = a.at(3).AsInt();
            float distance = 0.f;
            if (m_World.m_Player.m_bSpawned)
            {
                const CVector source{a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()};
                distance = (m_World.GetPosition(m_World.m_Player.m_nActor) - source).GetLength();
            }
            // The script can issue several one-shots in one update. Keep
            // their wave headers stable until the driver returns each one.
            const unsigned count = std::size(m_aScriptTones);
            for (unsigned i = 0; i < count; ++i)
            {
                auto& tone = m_aScriptTones[m_nNextTone];
                if (!tone.m_bPlayed || tone.Done())
                    break;
                m_nNextTone = (m_nNextTone + 1) % count;
            }
            auto& tone = m_aScriptTones[m_nNextTone];
            m_nNextTone = (m_nNextTone + 1) % count;
            return tone.PlayEffect(sound, distance);
        }
        case scm::eOperation::UnknownAudioCommand7659:
            m_nAudioMode = u8(h);
            break;
        case scm::eOperation::ClearPager:
            m_World.m_Hud.m_Pager.ClearMessages();
            m_World.m_Scripts.m_Log << "PAGER clear\n" << std::flush;
            break;
        case scm::eOperation::AddPagerMessage:
        case scm::eOperation::AddPagerMessageWithNumber:
        {
            const bool numbered = d.operation == scm::eOperation::AddPagerMessageWithNumber;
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
                                    << " priority=" << priority << " queued=" << pager.Count() << "\n"
                                    << std::flush;
            break;
        }
        case scm::eOperation::UnknownCommandVcs02aa:
            // The entire SLUS handler at 0x366DC8 is jr ra / move v0, zero.
            return a.empty();
        case scm::eOperation::LoadEndOfGameTune:
        case scm::eOperation::PlayEndOfGameTune:
        {
            const bool preload = d.operation == scm::eOperation::LoadEndOfGameTune;
            const bool liberty = m_World.IsLcs();
            const char* track = liberty ? "music/finale.vb" : "THEME.wav";
            try
            {
                if (liberty)
                {
                    if (preload || !m_EndGameTune.m_Device || m_EndGameTune.m_bPlayed)
                        m_EndGameTune.LoadStereo(
                            install::DecodeStereoStream(install::SmallFile(ResourcePath("AUDIO") / track)), 32000);
                }
                else
                    m_EndGameTune.Load(ResourcePath("AUDIO") / track);
                if (!preload)
                    m_EndGameTune.Play(0, true);
            }
            catch (const std::runtime_error& e)
            {
                m_EndGameTune.Close();
                m_World.m_Scripts.m_RejectReason = std::string(track) + " " + e.what();
                return false;
            }
            m_World.m_Scripts.m_Log << "END_TUNE " << (preload ? "loaded" : "start")
                                    << (liberty ? " stream=FINALE" : " stream=109")
                                    << " duration=" << m_EndGameTune.GetLength() << "\n";
            break;
        }
        case scm::eOperation::StopEndOfGameTune:
            m_EndGameTune.Close();
            m_EndGameTune.m_Bytes.clear();
            m_EndGameTune.m_Bytes.shrink_to_fit();
            m_World.m_Scripts.m_Log << "END_TUNE stop\n";
            break;
        case scm::eOperation::StartCredits:
            // LCS stores all sections in CRED01, selected by the title rather than the group parameter.
            if (!m_World.m_Hud.StartCredits(m_World.IsLcs() ? 0 : h))
                return false;
            m_World.m_Scripts.m_Log << "CREDITS start section=" << h
                                    << " lines=" << m_World.m_Hud.m_Credits.Lines().size() << "\n"
                                    << std::flush;
            break;
        case scm::eOperation::AreCreditsFinished:
            test(!m_World.m_Hud.m_Credits.IsActive());
            break;
        case scm::eOperation::PlayMissionPassedTune:
            if (h != 1)
                return false;
            try
            {
                if (m_World.IsVcs())
                    m_PassedTune.Load(ResourcePath("AUDIO") / "MISCOM2.wav");
                else
                    m_PassedTune.LoadStereo(install::DecodeStereoStream(
                        install::SmallFile(ResourcePath("AUDIO") / "music" / "miscom.vb")), 32000);
                m_PassedTune.Play();
            }
            catch (const std::runtime_error& e)
            {
                m_PassedTune.Close();
                if (!m_World.m_Scripts.IsGameplay())
                    throw;
                m_World.m_Scripts.m_RejectReason = std::string("Mission passed stream ") + e.what();
                return false;
            }
            m_World.m_Scripts.m_Log << "MISSION_TUNE start " << (m_World.IsVcs() ? "MISCOM2" : "MISCOM") << " duration=" << m_PassedTune.GetLength()
                                    << " mission=" << t.m_nMissionId << "\n"
                                    << std::flush;
            break;
        case scm::eOperation::ClearBigMessages:
            m_ExtraMessage.reset();
            m_FailureTitleOwner.reset();
            // SA clears the head and promotes the next queued message. A
            // CLEAR_BIG_MESSAGES must also remove pending PRINT_BIG_Q entries.
            for (unsigned style = 0; style < BigStyles; ++style)
                for (unsigned slot = 0; slot < 4; ++slot)
                    reinterpret_cast<void(__cdecl*)(int)>(sa::addr::ClearThisPrintBigNow)(style);
            break;
        case scm::eOperation::PrintBig:
        case scm::eOperation::PrintBigQ:
        case scm::eOperation::PrintWithNumberBig:
        case scm::eOperation::PrintWith2NumbersBig:
        case scm::eOperation::PrintWith3NumbersBig:
        {
            // Contact threads can display a title before the mission segment starts.
            const auto& key = a[0].val.str;
            const auto it = m_Messages.find(key);
            const unsigned style = unsigned(a.back().AsInt()) - 1;
            if (style > BigStyles || a[0].ptr == &m_World.m_Scripts.m_VM.m_Invalid)
                return false;
            // SLUS-21590 0x3DA844..0x3DA878 passes the GXT result to the
            // title queue even on a miss. The lookup at 0x3FA310 returns
            // an empty string in that case. Preserve the style and duration.
            const bool absent = it == m_Messages.end();
            if (absent && (!m_World.IsVcs() || d.operation != scm::eOperation::PrintBig || key.empty()))
                return false;
            const std::string empty;
            const auto& text = absent ? empty : it->second;
            const auto& plain = absent ? empty : m_GameText.at(key);
            unsigned duration = unsigned(a[a.size() - 2].AsInt());
            // SLUS 0x3AF648 and 0x3B0630 override these three style durations.
            if (m_World.IsVcs() && (style < 2 || style == 6))
                duration = 4900;
            std::optional<int> number;
            if (a.size() >= 4)
                number = a[1].AsInt();
            const int secondNumber = a.size() >= 5 ? a[2].AsInt() : -1;
            const int thirdNumber = a.size() == 6 ? a[3].AsInt() : -1;
            if (d.operation == scm::eOperation::PrintBigQ)
            {
                // The standalone eighth channel shares the last native queue.
                reinterpret_cast<void(__cdecl*)(const char*, unsigned, int)>(sa::addr::AddBigMessageQ)(
                    RetainText(text), duration, std::min(style, BigStyles - 1));
            }
            else if (style == BigStyles)
                m_ExtraMessage = tExtraMessage{t.m_nOwnerId, text, duration, number, secondNumber, thirdNumber};
            else
            {
                // Both Stories GXT banks use the uncoloured generic failure label.
                // Preserve the localized wording and use SA's CFont red token.
                const bool failure = !absent && key == "M_FAIL";
                if (failure)
                    m_FailureTitleOwner = t.m_nOwnerId;
                ShowBigMessage(style, failure ? "~r~" + plain : text, duration, number, secondNumber, thirdNumber);
            }
            if (absent)
                m_World.m_Scripts.m_Log << "GXT empty title key=" << key << " style=" << style
                                        << " duration=" << duration << "\n" << std::flush;
            else
                m_World.m_Scripts.m_Log << "MESSAGE " << key << " " << plain << "\n" << std::flush;
            break;
        }
        case scm::eOperation::GetLengthOfTextEntry:
        {
            if (!a[1].ptr || a[1].ptr == &m_World.m_Scripts.m_VM.m_Invalid)
                return false;
            // SLUS 0x3DD6B4 stops at the first zero, including a missing key's empty string.
            const auto it = m_TextLengths.find(a[0].val.str);
            a[1].Set(it == m_TextLengths.end() ? 0 : it->second);
            break;
        }
        case scm::eOperation::PrintStringInStringNow:
        {
            const auto base = m_Messages.find(a[0].val.str);
            const auto insert = m_Messages.find(a[1].val.str);
            if (base == m_Messages.end() || insert == m_Messages.end())
                return false;
            // Both US builds consume ~a~. SA's temporary buffer holds 400
            // bytes, and the native substitution scans the combined length.
            if (base->second.size() + insert->second.size() >= 400)
                return false;
            const auto token = base->second.find("~a~");
            if (token == std::string::npos || base->second.find("~a~", token + 3) != std::string::npos)
                return false;
            const char* text = RetainText(base->second);
            const auto duration = unsigned(a[2].AsInt());
            reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, const char*, bool)>(
                sa::addr::AddMessageJumpQWithString)(text, duration, a[3].AsInt(), RetainText(insert->second), false);
            HoldFrameBrief(text, duration);
            m_World.m_Scripts.m_Log << "MESSAGE " << base->first << " insert=" << insert->first << "\n";
            break;
        }
        case scm::eOperation::ClearThisBigPrint:
        case scm::eOperation::ClearThisPrint:
        {
            // SLUS 0x3DC160 clears by localized text. When neither GXT table
            // contains the key, 0x3FA310 returns the empty string at 0x4C2D68.
            if (a.size() != 1 || a[0].val.str.empty())
                return false;
            const auto& key = a[0].val.str;
            const auto it = m_Messages.find(key);
            const char* text = it == m_Messages.end() ? "" : it->second.c_str();
            if (d.operation == scm::eOperation::ClearThisBigPrint)
            {
                if (m_ExtraMessage && m_ExtraMessage->text == text)
                    m_ExtraMessage.reset();
                if (it != m_Messages.end() && it->first == "M_FAIL")
                {
                    m_FailureTitleOwner.reset();
                    text = RetainText("~r~" + m_GameText.at(it->first));
                }
                reinterpret_cast<void(__cdecl*)(const char*)>(sa::addr::ClearThisBigPrint)(text);
            }
            else
                reinterpret_cast<void(__cdecl*)(const char*)>(sa::addr::ClearThisPrint)(text);
            break;
        }
        case scm::eOperation::Print:
        case scm::eOperation::PrintSoon:
        {
            const auto it = m_Messages.find(a.at(0).val.str);
            if (it == m_Messages.end())
                return false;
            if (d.operation == scm::eOperation::PrintSoon)
                ReserveNextBrief();
            reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, bool)>(
                sa::addr::AddMessageQueue)(RetainText(it->second), a.at(1).AsInt(), a.at(2).AsInt(), false);
            break;
        }
        case scm::eOperation::PrintWith3Numbers:
        case scm::eOperation::PrintWith4Numbers:
        case scm::eOperation::PrintWith6Numbers:
        case scm::eOperation::PrintWithNumber:
        case scm::eOperation::PrintWithNumberNowNoBrief:
        case scm::eOperation::PrintWith2NumbersNowNoBrief:
        case scm::eOperation::PrintWithNumberNow:
        case scm::eOperation::PrintWithNumberSoon:
        case scm::eOperation::Text2numbers:
        case scm::eOperation::Text3numbersHighpriority:
        case scm::eOperation::PrintWith2NumbersNow:
        case scm::eOperation::Text2numbersHighpriority:
        {
            const auto& key = a.at(0).val.str;
            const auto& table = m_Messages.contains(key) ? m_Messages : m_CaptionText;
            const auto line = table.find(key);
            if (line == table.end())
                return false;
            using PrintNumbers =
                void(__cdecl*)(const char*, unsigned, unsigned short, int, int, int, int, int, int, bool);
            const bool noBrief = d.operation == scm::eOperation::PrintWithNumberNowNoBrief ||
                                 d.operation == scm::eOperation::PrintWith2NumbersNowNoBrief;
            const bool immediate = noBrief || d.operation == scm::eOperation::PrintWith2NumbersNow ||
                                   d.operation == scm::eOperation::PrintWithNumberNow;
            const auto print = reinterpret_cast<PrintNumbers>(immediate ? sa::addr::AddMessageJumpQWithNumber
                                                                        : sa::addr::AddMessageWithNumberQ);
            if (d.operation == scm::eOperation::PrintWithNumberSoon)
                ReserveNextBrief();
            const size_t count = a.size() - 3;
            const auto duration = unsigned(a[count + 1].AsInt());
            const char* text = RetainText(line->second);
            print(text, duration, a[count + 2].AsInt(), a[1].AsInt(),
                  count >= 2 ? a[2].AsInt() : -1, count >= 3 ? a[3].AsInt() : -1, count >= 4 ? a[4].AsInt() : -1,
                  count >= 5 ? a[5].AsInt() : -1, count >= 6 ? a[6].AsInt() : -1, !m_World.IsVcs() && !noBrief);
            if (immediate)
                HoldFrameBrief(text, duration);
            m_World.m_Scripts.m_Log << "MESSAGE " << key << " " << line->second << "\n" << std::flush;
            break;
        }
        case scm::eOperation::PrintNowNoBrief:
        case scm::eOperation::PrintNow:
        case scm::eOperation::PrintHelp:
        case scm::eOperation::PrintHelpForeverVersionC:
        case scm::eOperation::PrintHelpForeverVersionB:
        case scm::eOperation::PrintHelpForever:
        case scm::eOperation::PrintHelpPermanentAlwaysAllow:
        case scm::eOperation::PrintHelpAlwaysAllow:
        {
            auto it = m_Messages.find(a[0].val.str);
            if (it == m_Messages.end())
                return false;
            const bool permanent = d.operation == scm::eOperation::PrintHelpForever ||
                                   d.operation == scm::eOperation::PrintHelpForeverVersionB ||
                                   d.operation == scm::eOperation::PrintHelpForeverVersionC ||
                                   d.operation == scm::eOperation::PrintHelpPermanentAlwaysAllow;
            if (d.operation == scm::eOperation::PrintHelp ||
                d.operation == scm::eOperation::PrintHelpAlwaysAllow || permanent)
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
            {
                const auto duration = unsigned(a[1].AsInt());
                const bool brief = !m_World.IsVcs() && d.operation == scm::eOperation::PrintNow;
                const char* text = RetainText(it->second);
                reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, bool)>(
                    sa::addr::AddMessageJump)(text, duration, static_cast<unsigned short>(a[2].AsInt()), brief);
                HoldFrameBrief(text, duration);
            }
            m_World.m_Scripts.m_Log << "MESSAGE " << it->first << " " << it->second << "\n" << std::flush;
            break;
        }
        case scm::eOperation::IsHelpMessageBeingDisplayed:
            // SLUS-21590 361968 -> 323008 reads the pager slide state (4883E0).
            // The help box has a separate predicate at 31C310. Confusing them
            // makes a new hint cancel its own wait on the next script tick.
            test(m_World.m_Hud.m_Pager.IsDisplayed());
            break;
        case scm::eOperation::RequestAnims:
            m_AnimationGroups.insert(h);
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
            break;
        case scm::eOperation::RemoveAnims:
            if (m_AnimationGroups.erase(h) && m_AnimationGroups.empty())
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ANIMATION, "vcposes");
            break;
        case scm::eOperation::HaveAnimsLoaded:
            test(m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, "vcposes"));
            break;
        case scm::eOperation::UnknownCharCommand7812:
        {
            // SLUS-21590 0x1841D0 fades every association tagged 0x40000 by
            // 0414 / 04B4. Only those commands blend the converted v<ID> clips.
            if (!m_World.IsPedValid(h))
                return false;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            auto clump = ped ? *reinterpret_cast<void**>(ped + 0x18) : nullptr;
            if (!clump)
                return false;
            auto find =
                reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(sa::addr::GetAssociation);
            for (const auto& [id, variants] : m_Animations.Associations())
                for (const auto& [group, pose] : variants)
                    if (auto assoc = find(clump, pose.clip.c_str()))
                    {
                        assoc->delta = a.at(1).AsFloat();
                        assoc->flags |=
                            CAnimBlendAssociation::REMOVE_ON_BLEND | CAnimBlendAssociation::REMOVE_ON_FINISH;
                    }
            break;
        }
        case scm::eOperation::UnknownCharCheckCommand5936:
        {
            const auto* variants = m_Animations.Variants(a.at(1).AsInt());
            if (!variants)
                return false;
            test(m_World.IsPedValid(h) &&
                 std::any_of(variants->begin(), variants->end(),
                             [&](const auto& item)
                             {
                                 return m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, h,
                                                                              item.second.clip.c_str());
                             }));
            break;
        }
        case scm::eOperation::UnknownCommand6825:
        case scm::eOperation::UnknownCharAnimCommand5618:
        case scm::eOperation::UnknownCharCommand8377:
        case scm::eOperation::UnknownCharAnimCommand7281:
        case scm::eOperation::UnknownCharAnimationCommand18f3:
        case scm::eOperation::UnknownCharAnimation6727:
        {
            if (!m_World.IsPedValid(h))
                return false;
            const bool getTime = d.operation == scm::eOperation::UnknownCharCommand8377;
            const bool setTime = d.operation == scm::eOperation::UnknownCharAnimCommand7281;
            if (a.size() < 3 || (getTime && !a[2].ptr))
                return false;
            int id = a[d.operation == scm::eOperation::UnknownCommand6825 || getTime || setTime ? 1 : 2].AsInt();
            auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!entity)
                return false;
            auto clump = *reinterpret_cast<void**>(entity + 0x18);
            if (!clump)
                return false;
            auto find =
                reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(sa::addr::GetAssociation);
            if (getTime || setTime)
            {
                // 0x1842E8 returns seconds (-1 for an inactive association).
                // 0x184398 seeks every animated node, preserving the blend.
                const auto* variants = m_Animations.Variants(id);
                if (!variants)
                    return false;
                tAssociationState* active = nullptr;
                for (const auto& [group, clip] : *variants)
                    if ((active = find(clump, clip.clip.c_str())))
                        break;
                if (getTime)
                    a[2].Set(active ? active->time : -1.f);
                else if (active)
                {
                    const float seconds = a[2].AsFloat();
                    if (!std::isfinite(seconds))
                        return false;
                    if (seconds >= 0.f)
                        reinterpret_cast<void(__thiscall*)(tAssociationState*, float)>(sa::addr::SetAnimationTime)(
                            active, seconds);
                }
                break;
            }
            if (d.operation == scm::eOperation::UnknownCommand6825)
            {
                const auto* variants = m_Animations.Variants(id);
                if (!variants)
                    return false;
                for (const auto& [group, clip] : *variants)
                    if (auto assoc = find(clump, clip.clip.c_str()))
                    {
                        assoc->delta = a[2].AsFloat();
                        assoc->flags |=
                            CAnimBlendAssociation::REMOVE_ON_BLEND | CAnimBlendAssociation::REMOVE_ON_FINISH;
                    }
                break;
            }
            const auto* motion = m_Animations.Find(a[1].AsInt(), id);
            if (!motion)
                return false;
            const auto& pose = *motion;
            const auto& name = pose.clip;
            // Ambient actors can request the same looping pose each tick. Avoid
            // restarting the association or flooding the diagnostics on each frame.
            if (d.operation == scm::eOperation::UnknownCharAnimationCommand18f3 &&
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
            float rate = d.operation == scm::eOperation::UnknownCharAnimation6727 ? a[3].AsFloat() : 8.f;
            const int flags = CAnimBlendAssociation::ToScriptFlags(pose.flags);
            const float blend = std::clamp(rate, .01f, 1000.f);
            // The hierarchy overload of SA BlendAnimation fades every other
            // partial association. Speech only drives the jaw and can overlap
            // a hand gesture. Keep 0528 in charge of the speech fade.
            auto jaw = m_JawClip.empty() ? nullptr : find(clump, m_JawClip.c_str());
            tAssociationState* assoc = nullptr;
            if (d.operation == scm::eOperation::UnknownCharAnimCommand5618)
            {
                // 0x215928 adds a layer without fading other partial associations.
                assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int)>(
                    sa::addr::AddHierarchyAnimation)(clump, clip, flags);
            }
            else if (name == m_JawClip)
            {
                assoc = jaw;
                if (!assoc)
                {
                    assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int)>(
                        sa::addr::AddHierarchyAnimation)(clump, clip, flags);
                    if (assoc)
                        assoc->amount = 0.f;
                }
                if (assoc)
                {
                    assoc->flags &=
                        ~(CAnimBlendAssociation::REMOVE_ON_BLEND | CAnimBlendAssociation::REMOVE_ON_FINISH);
                    assoc->delta = (1.f - assoc->amount) * blend;
                }
            }
            else
            {
                const float delta = jaw ? jaw->delta : 0.f;
                const auto previous = jaw ? jaw->flags : 0;
                assoc = reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int, float)>(
                    sa::addr::BlendAnimation)(clump, clip, flags, blend);
                if (jaw && find(clump, m_JawClip.c_str()) == jaw)
                {
                    jaw->delta = delta;
                    jaw->flags = previous;
                }
            }
            if (d.operation == scm::eOperation::UnknownCharAnimation6727)
                test(assoc != nullptr);
            m_World.m_Scripts.m_Log << "GESTURE " << h << " " << name << " " << pose.name << " blend=" << rate
                                    << " active=" << (assoc != nullptr) << "\n"
                                    << std::flush;
            if (!assoc)
                return false;
            break;
        }
        case scm::eOperation::GetFreeMissionAudioSlot:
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
        case scm::eOperation::UnknownAudioCommand6363:
        case scm::eOperation::LoadMissionAudio:
        {
            int n = d.operation == scm::eOperation::UnknownAudioCommand6363 ? a[2].AsInt() : h;
            auto& key = a[d.operation == scm::eOperation::UnknownAudioCommand6363 ? 0 : 1].val.str;
            if (!m_World.IsVcs() && m_SpeechEntries.empty())
                IndexMissionSpeech();
            const auto sound = ResolveMissionSound(key);
            if (sound.empty())
                return false;
            if (sound == m_DefaultSound && key != sound)
                m_World.m_Scripts.m_Log << "WARNING PS2 mission audio lookup missed " << key
                                        << ", using disc default " << sound << "\n";
            Require(n >= 0 && n < 5, "bad voice slot");
            m_VoicePositions.erase(n);
            m_Names[n] = key;
            if (d.operation == scm::eOperation::UnknownAudioCommand6363)
            {
                const auto& label = a[1].val.str;
                if (auto it = m_Messages.find(label); it != m_Messages.end())
                    m_Lines[key] = it->second;
            }
            m_EndedSlots.erase(n);
            m_ReleaseSlots.erase(n);
            m_RetainedSlots.erase(n);
            LoadVoice(n, sound);
            m_World.m_Scripts.m_Log << "AUDIO loaded " << key << " slot=" << n << "\n" << std::flush;
            break;
        }
        case scm::eOperation::HasMissionAudioLoaded:
            test(m_Slots.contains(h) && m_Slots[h].m_Device);
            break;
        case scm::eOperation::SetMissionAudioPosition:
        {
            // SLUS 0x1C6C30 accepts five zero-based slots. LCS uses 1 through 4.
            const int slot = m_World.IsVcs() ? u8(h) : h;
            const CVector position{a[1].AsFloat(), a[2].AsFloat(), a[3].AsFloat()};
            if (slot < int(!m_World.IsVcs()) || slot > 4 || !std::isfinite(position.GetLength()))
                return false;
            m_VoicePositions[slot] = position;
            break;
        }
        case scm::eOperation::PlayMissionAudio:
            if (m_World.IsLcs())
            {
                if (h < 1 || h > 4)
                    return false;
                // LCS PlayLoadedMissionAudio only arms a loaded, stopped slot.
                // A repeated request must not rescale or requeue live PCM.
                const auto slot = m_Slots.find(h);
                if (slot == m_Slots.end() || !slot->second.m_Device || slot->second.m_bPlayed)
                    break;
            }
            if (!m_Names.contains(h))
                return false;
            if (m_RetainedSlots.contains(h) && m_Slots[h].Done())
            {
                m_Slots[h].Close();
                LoadVoice(h, ResolveMissionSound(m_Names.at(h)));
                m_EndedSlots.erase(h);
            }
            if (auto it = m_VoicePositions.find(h); it != m_VoicePositions.end())
            {
                // Attenuate this slot's own mono PCM, without changing the system mixer.
                const float distance = (m_World.GetPosition(m_World.m_Player.m_nActor) - it->second).GetLength();
                const float gain = std::clamp((40.f - distance) / 35.f, 0.f, 1.f);
                auto& voice = m_Slots[h];
                if (voice.m_bPlayed || voice.m_Format.wBitsPerSample != 16)
                    return false;
                for (size_t i = 0; i + sizeof(short) <= voice.m_Bytes.size(); i += sizeof(short))
                {
                    short sample;
                    std::memcpy(&sample, voice.m_Bytes.data() + i, sizeof(sample));
                    sample = short(float(sample) * gain);
                    std::memcpy(voice.m_Bytes.data() + i, &sample, sizeof(sample));
                }
            }
            m_Slots[h].Play();
            if (m_Lines.contains(m_Names[h]) && !m_Lines.at(m_Names[h]).empty())
                Print(m_Lines.at(m_Names[h]), m_Slots[h].GetLength());
            m_World.m_Scripts.m_Log << "AUDIO playing " << m_Names[h] << "\n" << std::flush;
            break;
        case scm::eOperation::HasMissionAudioFinished:
            // The script can clear a slot before reaching its wait, for example
            // when the speaker was removed. The SA audio query treats an empty
            // slot as idle. A loaded voice still waits for the device's completion.
            test(!m_Slots.contains(h) || !m_Slots.at(h).m_Device || m_EndedSlots.contains(h));
            break;
        case scm::eOperation::UnknownAudioCommand0648:
            if (!m_Names.contains(h))
                return false;
            a[1].Set(int(m_Slots[h].GetLength()));
            break;
        case scm::eOperation::ClearMissionAudio:
            m_RetainedSlots.erase(h);
            if (m_Slots.contains(h))
            {
                m_Slots[h].Close();
                m_Names.erase(h);
                m_VoicePositions.erase(h);
            }
            break;
        case scm::eOperation::GetMissionAudioSlotUnknown5634:
        {
            int busy = 0;
            for (auto& [id, voice] : m_Slots)
                busy += voice.m_Device && !voice.Done();
            a.at(0).Set(busy);
            break;
        }
        case scm::eOperation::UnknownMissionAudioSlotCommand751f:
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
} // namespace stories

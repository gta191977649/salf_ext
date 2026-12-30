#include "Core/Game.h"
#include "Audio/StoriesDecoder.h"
#include "Game/VCS/ScriptCommands.h"
#include "Entities/Weapon.h"
#include "Platform/SA/GameAudio.h"
#include "Game/VCS/ScriptSignatures.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    namespace
    {
        void CheckProfiles(CWorld& world, int handle, std::ostream& out)
        {
            using namespace sa::addr;
            auto vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
            Require(vehicle, "smoke vehicle unavailable");
            const auto slot = *reinterpret_cast<uint16_t*>(vehicle + EntityModelOffset);
            const auto& h = world.m_ModelInfo.m_Vehicles.at(slot).handling;
            auto live = *reinterpret_cast<u8**>(vehicle + VehicleHandling);
            Require(live && *reinterpret_cast<float*>(vehicle + PhysicalMass) == h.mass &&
                        *reinterpret_cast<float*>(vehicle + PhysicalTurnMass) == h.turn &&
                        *reinterpret_cast<float*>(live + HandlingAcceleration) == h.acceleration &&
                        *reinterpret_cast<float*>(live + HandlingBrake) == h.brake &&
                        *reinterpret_cast<float*>(live + HandlingTraction) == h.traction &&
                        live[HandlingGears] == h.gears &&
                        !memcmp(live + HandlingTransmission, h.ratios.data(), sizeof(h.ratios)),
                    "live vehicle handling mismatch");
            unsigned profiles = 0;
            for (const auto& [type, w] : world.m_ModelInfo.m_Weapons)
            {
                auto info = reinterpret_cast<u8*(__cdecl*)(int, int)>(GetWeaponInfo)(type, 1);
                const int visual = world.m_ModelInfo.GetModelId(w.model);
                Require(info && visual >= 20000 && *reinterpret_cast<int*>(info + WeaponModel) != visual &&
                            w.range > 0.f && w.damage > 0 && w.clip > 0,
                        "weapon profile is not isolated");
                ++profiles;
            }
            out << "SMOKE profiles=" << profiles << " handling=" << slot << " gears=" << h.gears
                << " mass=" << h.mass << "\n"
                << std::flush;
        }

        // Exercise native parameter consumption without touching mission locals, IP or IF state.
        void CheckLocateCommands(CWorld& world, int bike, std::ostream& out)
        {
            int object = -1;
            for (auto [id, owner] : world.m_Objects.m_Objects.Entries())
                if (world.IsObjectValid(id))
                {
                    object = id;
                    break;
                }
            Require(object >= 0, "missing smoke test object");
            const int player = world.m_Player.m_nActor;
            const auto p = world.GetPosition(player);
            scm::CRunningScript scratch;
            unsigned count = 0;
            for (auto [first, last] : {std::pair{0x46, 0x47},
                                       {0x53, 0x54},
                                       {0x80, 0x91},
                                       {0xf6, 0x105},
                                       {0x132, 0x137},
                                       {0x2c1, 0x2c6},
                                       {0x304, 0x305},
                                       {0x307, 0x308}})
            {
                for (int op = first; op <= last; ++op)
                {
                    scm::tScriptCommand q;
                    q.op = op;
                    q.operation = world.m_Scripts.m_VM.m_Image.Lookup(q.op).operation;
                    const int subject =
                        op >= 0x304 ? object : ((op >= 0x100 && op <= 0x105) || first == 0x53 ? bike : player);
                    q.args.push_back({scm::SCRIPT_VAR(subject)});
                    const int arity = vcs::operandCounts[op];
                    auto add = [&](float value) { q.args.push_back({scm::SCRIPT_VAR::FromFloat(value)}); };
                    if ((op >= 0x86 && op <= 0x88) || (op >= 0x8f && op <= 0x91) || first == 0x132 ||
                        first == 0x2c1)
                    {
                        q.args.push_back({scm::SCRIPT_VAR(first == 0x132 ? bike : first == 0x2c1 ? object : player)});
                        while (q.args.size() < arity - 1)
                            add(10.f);
                    }
                    else
                    {
                        const bool box = op <= 0x54 || (op >= 0xf6 && op <= 0x101) || first == 0x307;
                        add(p.x - (box ? 10.f : 0.f));
                        add(p.y - (box ? 10.f : 0.f));
                        if (arity == 8)
                            add(p.z - (box ? 10.f : 0.f));
                        add(box ? p.x + 10.f : 10.f);
                        add(box ? p.y + 10.f : 10.f);
                        if (arity == 8)
                            add(box ? p.z + 10.f : 10.f);
                    }
                    q.args.push_back({scm::SCRIPT_VAR(0)});
                    Require(q.args.size() == arity && world.ProcessLocateCommands(scratch, q),
                            "invalid location probe");
                    const bool inside = scratch.m_bCondition;
                    if (op == COMMAND_LOCATE_CHAR_ANY_MEANS_3D || op == COMMAND_LOCATE_CHAR_ON_FOOT_2D)
                        Require(inside, "on-foot positive locate failed");
                    if (op == COMMAND_LOCATE_CHAR_IN_CAR_2D)
                        Require(!inside, "on-foot negative locate failed");
                    q.neg = true;
                    q.args.back().val = 1;
                    Require(world.ProcessLocateCommands(scratch, q) && scratch.m_bCondition != inside,
                            "locate flag affected condition");
                    ++count;
                }
            }
            world.m_Markers.Release(scratch.m_nOwnerId);
            out << "SMOKE locations=" << count << " checks=" << count * 2 << "\n" << std::flush;
        }
    } // namespace

    void CGame::SmokeTest()
    {
        auto& b = *m_pWorld;
        auto ms = m_pScripts->m_VM.m_nClock;
        if (m_nSmokePhase == 0 && ms >= 4700)
        {
            ProcessKey(VK_SPACE);
            ++m_nSmokePhase;
        }
        if (m_nSmokePhase == 1 && b.m_CutsceneMgr.m_bPlaying)
        {
            m_nPhaseAt = ms;
            ++m_nSmokePhase;
        }
        if (m_nSmokePhase == 2 && ms - m_nPhaseAt >= 2600)
        {
            ProcessKey(VK_RETURN);
            ++m_nSmokePhase;
        }
        if (m_nSmokePhase == 3 && b.m_bControlReady && b.m_CutsceneMgr.m_Slots.contains(0) &&
            b.m_CutsceneMgr.m_Slots.at(0).m_bPlayed)
        {
            m_nPhaseAt = ms;
            ++m_nSmokePhase;
        }
        if (m_nSmokePhase == 4 && ms - m_nPhaseAt >= 1200)
        {
            ProcessKey(VK_SPACE);
            ++m_nSmokePhase;
        }
        // A high refresh rate must not change command order or switch
        // stations faster than the SA streaming channel can retune.
        if (b.m_bHandedOff && ms >= m_nSmokeNext)
        {
            m_nSmokeNext = ms + 33;
            if (m_nSmokeFrame == 590)
            {
                const auto& radio = b.m_Radio;
                Require(ms - m_nPhaseAt < 12000, "Radio bulletin did not resume the station");
                if (radio.m_nNews != -1 || !radio.IsStreamPlaying(radio.m_nChannel) || !radio.m_bAnnounced)
                    return;
                m_Output << "SMOKE bulletin resumed channel=" << radio.m_nChannel << "\n" << std::flush;
            }
            ++m_nSmokeFrame;
            if (m_nSmokeFrame == 590)
            {
                // Exercise the final 3.584 seconds of a real one-shot stream.
                auto& radio = b.m_Radio;
                radio.m_nNews = 33;
                auto& news = radio.m_aStations[radio.m_nNews];
                news.offset = news.size - std::min(news.size, 8 * CStoriesDecoder::Pair);
                m_nPhaseAt = ms;
            }
            if (m_nSmokeFrame == 104)
            {
                m_View.m_bConsole = false;
                ProcessKey(VK_F10);
                VcsSnapshot(210001);
            }
            if (m_nSmokeFrame == 107)
            {
                for (char c : std::string("stats"))
                    m_View.m_Events.push_back({unsigned(c), true, true});
            }
            if (m_nSmokeFrame == 108)
                m_View.m_Events.push_back({VK_RETURN, true, false});
            if (m_nSmokeFrame == 109)
                m_View.m_Events.push_back({VK_RETURN, false, false});
            if (m_nSmokeFrame == 114)
                VcsSnapshot(210002);
            if (m_nSmokeFrame == 116)
                ProcessKey(VK_F7);
            if (m_nSmokeFrame == 122)
                VcsSnapshot(210003);
            if (m_nSmokeFrame == 130)
            {
                ProcessKey(VK_F10);
                ProcessKey(VK_F8);
            }
            if (m_nSmokeFrame == 140)
            {
                int bike = m_pScripts->m_VM.m_aScriptSpace[5403].AsInt();
                m_Output << "SMOKE bike=" << bike << " valid=" << b.IsVehicleValid(bike) << "\n" << std::flush;
                if (b.IsVehicleValid(bike))
                {
                    CheckProfiles(b, bike, m_Output);
                    CheckLocateCommands(b, bike, m_Output);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, b.m_Player.m_nActor, bike);
                }
            }
            if (m_nSmokeFrame == 164)
                VcsSnapshot(210004);
            if (m_nSmokeFrame == 202)
                ProcessKey(VK_OEM_6);
            if (m_nSmokeFrame == 232)
                VcsSnapshot(210005);
            if (m_nSmokeFrame == 264)
                ProcessKey(VK_OEM_4);
            if (m_nSmokeFrame >= 275 && m_nSmokeFrame < 555 && (m_nSmokeFrame - 275) % 40 == 0)
                ProcessKey(VK_OEM_6);
            if (m_nSmokeFrame == 495)
                VcsSnapshot(210007); // Fresh 105 FM, distinct from the entry station Flash FM.
            if (m_nSmokeFrame == 555)
                ProcessKey(VK_OEM_6);
            if (m_nSmokeFrame == 595)
                ProcessKey(VK_OEM_6);
            // Batch the independent model scan so all entries are exercised
            // while the player still has control in the original script.
            const unsigned index = (m_nSmokeFrame - 275) * 4;
            for (unsigned i = index; m_nSmokeFrame >= 275 && i < index + 4 && i < b.m_ModelInfo.m_Models.size(); ++i)
            {
                auto it = b.m_ModelInfo.m_Models.begin();
                std::advance(it, i);
                auto [source, id] = *it;
                m_Output << "STREAM " << source << " => " << id << std::flush;
                bool loaded = b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id);
                if (!loaded)
                {
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, id);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                }
                bool ok = b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id);
                int archive = CStreaming::StreamArchive(id);
                m_Output << (ok ? " ok" : " failed") << " img=" << archive << "\n" << std::flush;
                if (ok && !loaded)
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, id);
            }
            if (m_nSmokeFrame == 610 &&
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, b.m_Player.m_nActor))
            {
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, b.m_Player.m_nActor,
                                                -1614.15f, -132.33f, 14.79f);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                Require(CWeapon::Resolve(b.m_ScriptEngine, 19) == 22, "missing SA pistol action");
                int pistol = b.m_ModelInfo.GetModelId(346);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, pistol);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                if (b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, pistol))
                {
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, b.m_Player.m_nActor, 22, 30);
                    Require(b.m_ModelInfo.RecordWeapon(b.m_Player.m_nActor, 22, 19) >= 0, "pistol slot");
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, b.m_Player.m_nActor, 22);
                }
            }
            if (m_nSmokeFrame == 655)
            {
                // Exercise the shared rifle action with the VCS heavy weapon model.
                const int type = CWeapon::Resolve(b.m_ScriptEngine, 34);
                Require(type == 31, "missing heavy weapon model");
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, b.m_Player.m_nActor, type, 100);
                Require(b.m_ModelInfo.RecordWeapon(b.m_Player.m_nActor, type, 34) >= 0, "heavy weapon slot");
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, b.m_Player.m_nActor, type);
            }
            // SA finishes changing the active weapon on subsequent frames.
            if (m_nSmokeFrame == 695)
                b.m_ModelInfo.RefreshWeapon(b.m_Player.m_nActor, 34);
            if (m_nSmokeFrame == 620 || m_nSmokeFrame == 645 || m_nSmokeFrame == 696)
            {
                // Exercise the actual SA weapon sound event, without firing a projectile.
                auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(b.m_Player.m_nActor);
                Require(ped && ped[sa::addr::PedActiveWeaponSlot] < 13, "missing audio test ped");
                auto weapon =
                    ped + sa::addr::PedWeapons + ped[sa::addr::PedActiveWeaponSlot] * sa::addr::WeaponSize;
                m_Output << "SMOKE active weapon=" << *reinterpret_cast<int*>(weapon) << "\n";
                reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::PedWeaponAudioEvent)(
                    ped + sa::addr::PedWeaponAudio, sa::addr::WeaponFireEvent);
                m_Output << "SMOKE weapon audio event\n" << std::flush;
            }
            if (m_nSmokeFrame == 652)
                VcsSnapshot(210006);
            if (m_nSmokeFrame == 720)
                m_Output << "SMOKE end\n" << std::flush;
        }
    }
} // namespace stories

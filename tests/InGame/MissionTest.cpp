#include "Core/Game.h"
#include "Frontend/Frontend.h"
namespace vcs
{
    namespace
    {
        // Read SA's script sphere and C3dMarker pools independently of the VM.
        struct tScriptSphere
        {
            u8 used, pad;
            uint16_t serial;
            u32 id;
            CVector pos;
            float radius;
        };
        struct tMarker
        {
            u8 matrix[0x30];
            CVector pos;
            u8 tail[0x48 - 0x3c];
            void* atomic;
            void* material;
            uint16_t type;
            u8 used, active;
            u32 id;
            u8 r, g, b, a;
            u8 pulse[12];
            float size;
            u8 rest[0xa0 - 0x6c];
        };
        static_assert(sizeof(tScriptSphere) == 0x18 && sizeof(tMarker) == 0xa0);
        // Never assume the target's height is safe on the other side of
        // a wall or over a drop. Check the loaded SA world before relocating.
        bool FindFiringPosition(CVector target, CVector offset, CVector& point)
        {
            auto ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord);
            auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool,
                                                         bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
            for (int i = 0; i < 4; ++i)
            {
                point = target + offset;
                offset = {-offset.y, offset.x, 0.f};
                bool hit = false;
                const float floor = ground(point.x, point.y, target.z + 1.f, &hit, nullptr);
                if (!hit || !std::isfinite(floor) || std::abs(floor + 1.f - target.z) > 1.f)
                    continue;
                point.z = floor + 1.05f;
                if (clear(point, target, true, true, false, true, true, false, false))
                    return true;
            }
            return false;
        }

        // SA's car generators can create parked cars outside the set of
        // handles known to script threads. Use the live pool generation.
        int FindEscortVehicle(CWorld& world, CVector origin, int required)
        {
            const auto pool = *reinterpret_cast<u8**>(sa::addr::VehiclePool);
            if (!pool)
                return -1;
            auto& engine = world.m_ScriptEngine;
            const auto flags = *reinterpret_cast<const u8**>(pool + 4);
            const auto capacity = *reinterpret_cast<u32*>(pool + 8);
            float best = 220.f;
            int selected = -1;
            for (u32 i = 0; i < capacity; ++i)
            {
                if (flags[i] & 0x80)
                    continue;
                const int car = int(i << 8) | flags[i];
                if (!engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CAR_IN_WATER, car))
                    continue;
                const auto distance = (world.GetPosition(car, true) - origin).GetLength();
                if (distance >= best)
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, tScriptOutput{0});
                if (engine.GetResult() > 0)
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS, car, tScriptOutput{0});
                if (engine.GetResult() < required)
                    continue;
                best = distance;
                selected = car;
            }
            return selected;
        }

        void TraceMarkers(std::ostream& out, int phase, int handle)
        {
            out << "OBJECTIVE phase=" << phase << " handle=" << handle << "\n";
            for (auto& s : *reinterpret_cast<const tScriptSphere(*)[16]>(sa::addr::ScriptSphereArray))
                if (s.used)
                    out << "NATIVE_SPHERE id=" << s.id << " serial=" << s.serial << " pos=" << s.pos.x << ","
                        << s.pos.y << "," << s.pos.z << " radius=" << s.radius << "\n";
            for (auto& m : *reinterpret_cast<const tMarker(*)[32]>(sa::addr::MarkerArray))
                if (m.atomic)
                    out << "NATIVE_MARKER id=" << m.id << " type=" << m.type << " pos=" << m.pos.x << ","
                        << m.pos.y << "," << m.pos.z << " size=" << m.size << " rgba=" << int(m.r) << ","
                        << int(m.g) << "," << int(m.b) << "," << int(m.a) << " used=" << int(m.used)
                        << " active=" << int(m.active) << "\n";
            out << std::flush;
        }
    } // namespace

    void CGame::AuditMission(const CRunningScript& t, const tScriptCommand& d, eOpcodeStatus status)
    {
        static const bool storyTest = CFileMgr::HasArgument(" -vcs-story-test");
        const bool campaign = CFileMgr::HasArgument(" -vcs-campaign-test");
        if (storyTest && status == eOpcodeStatus::Host)
        {
            if (campaign && d.op == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT && d.args.size() == 5 &&
                d.args[4].ptr && (d.args[3].AsInt() == 43 || d.args[3].AsInt() == 40))
            {
                m_TestContacts[d.args[4].ptr->AsInt()] = {d.args[0].AsFloat(), d.args[1].AsFloat(), d.args[2].AsFloat()};
                m_nNextContact = m_pScripts->m_VM.m_nClock + 5000;
                m_Output << "TEST contact " << Describe(t, d) << "\n" << std::flush;
            }
            if (campaign && d.op == COMMAND_REMOVE_BLIP)
                m_TestContacts.erase(d.args[0].AsInt());
            if (((d.op == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT && !m_Resumed && !m_pScripts->GetMissionRequests(44)) ||
                 (d.op == COMMAND_ADD_BLIP_FOR_COORD && (t.m_nMissionId == 44 || (campaign && t.m_bMissionScoped)))) && d.args.size() >= 4)
            {
                m_Contact = CVector{d.args[0].AsFloat(), d.args[1].AsFloat(), d.args[2].AsFloat()};
                m_nNextTravel = m_pScripts->m_VM.m_nClock + 2300;
            }
            if (d.op == COMMAND_CREATE_PICKUP_WITH_AMMO && d.args.size() == 7 && d.args.back().ptr &&
                d.args[1].AsInt() == 11 && CWeapon::ToScript(22, m_pWorld->m_ModelInfo.GetModelId(d.args[0].AsInt())) >= 0)
                m_TestAmmoPickups.emplace(d.args.back().ptr->AsInt(),
                                          CVector{d.args[3].AsFloat(), d.args[4].AsFloat(), d.args[5].AsFloat()});
            if (d.op == COMMAND_ADD_BLIP_FOR_CHAR && t.m_bMissionScoped && d.args.size() == 2 && d.args[1].ptr)
            {
                m_TestTargets[d.args[1].ptr->AsInt()] = d.args[0].AsInt();
                m_Captures.insert(44003);
            }
            if (d.op == COMMAND_CHANGE_BLIP_DISPLAY && t.m_bMissionScoped)
            {
                const int id = d.args[0].AsInt();
                if (d.args[1].AsInt() == 0 && m_pWorld->m_Markers.HasBlip(id))
                    m_HiddenTestBlips.insert(id);
                else
                    m_HiddenTestBlips.erase(id);
            }
            if (d.op == COMMAND_REMOVE_BLIP)
            {
                m_HiddenTestBlips.erase(d.args[0].AsInt());
                m_TestTargets.erase(d.args[0].AsInt());
                m_TestFriends.erase(d.args[0].AsInt());
            }
            if (d.op == COMMAND_CHANGE_BLIP_COLOUR)
            {
                const int handle = d.args[0].AsInt(), colour = d.args[1].AsInt();
                if (campaign && colour == 2 && m_TestTargets.contains(handle))
                {
                    m_TestFriends[handle] = m_TestTargets.at(handle);
                    m_nNextTravel = m_pScripts->m_VM.m_nClock + 1800;
                }
                if (colour == 0 && m_TestFriends.contains(handle))
                    m_TestTargets[handle] = m_TestFriends.at(handle);
                if (colour != 2)
                    m_TestFriends.erase(handle);
                if (colour != 0)
                    m_TestTargets.erase(handle);
            }
            if (d.op == COMMAND_GET_PAD_STATE && d.args[0].AsInt() == 44 && t.m_bMissionScoped &&
                m_pWorld->m_bHudHidden && !m_pWorld->m_bHandedOff && !m_pWorld->m_CutsceneMgr.m_bPlaying &&
                m_pScripts->m_VM.m_nClock >= m_nNextSkip)
            {
                m_pWorld->SkipCutscene();
                m_nNextSkip = m_pScripts->m_VM.m_nClock + 1600;
            }
            if (d.op == COMMAND_ADD_BLIP_FOR_CAR && t.m_nMissionId == 44 && !d.args.empty())
            {
                m_nTestVehicle = d.args[0].AsInt();
                m_bEnterTestVehicle = true;
                // Let the passenger's native entry task finish before test travel.
                m_nNextTravel = m_pScripts->m_VM.m_nClock + 6500;
            }
        }
        if (!t.m_bMissionScoped || status == eOpcodeStatus::VM || status == eOpcodeStatus::Host ||
            !m_UnboundSites.insert(d.pc).second)
            return;
        m_Missing << m_pScripts->m_VM.m_nClock << '\t' << m_pScripts->m_VM.m_aScriptSpace[5368].AsInt() << '\t'
                  << int(status) << '\t' << Describe(t, d) << '\n'
                  << std::flush;
    }

    // Only available in the scripted campaign lab. This accepts player actions,
    // never SCM addresses, variable writes, objective or progression commands.
    void CGame::CampaignInput(uint64_t now)
    {
        if (now < m_nNextProbe)
            return;
        m_nNextProbe = now + 500;
        auto& b = *m_pWorld;
        auto& engine = b.m_ScriptEngine;
        const auto file = fs::path(CFileMgr::Build) / "campaign.in";
        std::ifstream input(file);
        std::string action;
        const bool manual = bool(input >> action);
        const auto player = b.m_Player.m_nActor;
        if (manual && action == "press")
        {
            int index = -1;
            if (input >> index && index >= 4 && index < 20 && !*reinterpret_cast<bool*>(sa::addr::MenuActive))
            {
                reinterpret_cast<short*>(sa::addr::PadState)[index] = 255;
                m_Output << "TEST press button=" << index << "\n";
            }
            input.close();
            std::error_code ec;
            fs::remove(file, ec);
            return;
        }
        if (*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) || b.m_bHudHidden)
            return;
        if (manual && (action == "tail" || action == "follow"))
        {
            int car;
            if (input >> car)
            {
                m_nTestPursuit = car;
                m_bFollowBehind = action == "follow";
            }
        }
        if (m_nTestPursuit >= 0)
        {
            const auto car = m_nTestPursuit;
            if (car == m_nTestVehicle || !b.IsVehicleValid(car) || !b.IsVehicleValid(m_nTestVehicle) ||
                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car) || engine.ExecuteCommand(sa::COMMAND_IS_CAR_ON_FIRE, car))
                m_nTestPursuit = -1;
            else
            {
                // Move only the player. Keep the passenger side facing
                // the target during a drive-by and leave space on escort.
                const auto position = b.GetPosition(car, true);
                const auto distance = (position - b.GetPosition(m_nTestVehicle, true)).GetLength();
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, tScriptOutput{0});
                const int hp = engine.GetResult();
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, m_nTestVehicle, tScriptOutput{0});
                m_Output << "TEST tail car=" << car << " range=" << distance << " hp=" << hp
                         << " own=" << engine.GetResult();
                for (const auto& [ped, state] : b.m_Peds.m_State)
                    if (state.driveByTarget >= 0 && b.IsPedValid(ped))
                    {
                        engine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, ped, tScriptOutput{0});
                        const auto weapon = engine.GetResult();
                        engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, ped, weapon, tScriptOutput{0});
                        m_Output << " gun=" << weapon << " ammo=" << engine.GetResult();
                        if (b.IsPedValid(state.driveByTarget))
                        {
                            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, state.driveByTarget, tScriptOutput{0});
                            m_Output << " target=" << state.driveByTarget << " life=" << engine.GetResult();
                        }
                    }
                m_Output << "\n" << std::flush;
                if (distance > (m_bFollowBehind ? 32.f : 14.f) || distance < (m_bFollowBehind ? 10.f : 6.f))
                {
                    engine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS, car,
                                          m_bFollowBehind ? 0.f : -8.f, m_bFollowBehind ? -16.f : -2.f, .25f,
                                          tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2});
                    CVector from{engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
                    engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, car, tScriptOutput{0});
                    const float heading = engine.GetFloatResult(0);
                    engine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, car, tScriptOutput{0});
                    const float speed = engine.GetFloatResult(0);
                    engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, from.x, from.y);
                    if (distance > 80.f)
                        engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, from.x, from.y, from.z);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, m_nTestVehicle, from.x, from.y, from.z);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTestVehicle, heading);
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, m_nTestVehicle, std::min(22.f, speed));
                }
            }
        }
        if (!manual)
            return;
        int id;
        CVector p{};
        if (action == "fork" && input >> id)
            testForkAxis = short(std::clamp(id, -128, 128));
        if ((action == "heading" || action == "speed") && b.IsVehicleValid(m_nTestVehicle) &&
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle))
        {
            float value;
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, m_nTestVehicle, tScriptOutput{0});
            if (engine.GetResult() == player && input >> value && std::isfinite(value))
                engine.ExecuteCommand(action == "heading" ? sa::COMMAND_SET_CAR_HEADING : sa::COMMAND_SET_CAR_FORWARD_SPEED,
                                      m_nTestVehicle, value);
        }
        if (action == "ground" && input >> p.x >> p.y >> p.z && std::isfinite(p.GetLength()))
            b.Ground(p, "probe");
        if (action == "travel" && input >> p.x >> p.y >> p.z && std::isfinite(p.GetLength()))
            m_Contact = p;
        if (action == "hold" || action == "continue")
            m_bHoldContacts = action == "hold";
        if (action == "preview" && input >> id && id >= 0 && size_t(id) + 1 < m_Image.m_Offsets.size() &&
            !m_bPreviewMission && b.m_bHandedOff && !b.m_nArea && b.m_nMissionFlag >= 0 &&
            !m_pScripts->m_VM.m_aScriptSpace.at(b.m_nMissionFlag).AsInt())
        {
            // Isolated segment playback cannot unlock or save a campaign.
            // Use the same verified disc loader and entry point as 0289.
            auto& vm = m_pScripts->m_VM;
            if (std::none_of(vm.m_Active.begin(), vm.m_Active.end(), [](const auto& t) { return t->m_bMissionScoped; }))
            {
                m_bPreviewMission = m_bHoldContacts = true;
                m_Output << "PREVIEW segment=" << id << " checkpoint=disabled\n" << std::flush;
                m_Image.LoadMission(id);
                vm.StartNewScript(m_Image.m_Offsets[id], id).m_Name = "mission" + std::to_string(id);
            }
        }
        if (action == "pickup")
            for (const auto& [handle, point] : b.m_SavePickups)
                if (point.area == b.m_nArea)
                {
                    m_Contact = point.at - CVector{0.f, 0.f, 1.f};
                    break;
                }
        if (action == "fire" && input >> p.x >> p.y >> p.z && b.IsPedValid(player))
        {
            // Use the player's ammunition and SA's normal aim and hit tests.
            auto delta = p - b.GetPosition(player);
            int burst = 1200;
            if (!(input >> burst))
                burst = 1200;
            burst = std::clamp(burst, 200, 10000);
            for (int weapon : {31, 30, 29, 28, 27, 24, 22})
            {
                engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, player, weapon, tScriptOutput{0});
                if (engine.GetResult() <= 0)
                    continue;
                m_Output << "TEST fire weapon=" << weapon << " ammo=" << engine.GetResult() << " at "
                         << p.x << "," << p.y << "," << p.z << "\n";
                engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, player, weapon);
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, player, delta.Heading());
                engine.ExecuteCommand(sa::COMMAND_TASK_SHOOT_AT_COORD, player, p.x, p.y, p.z, burst);
                break;
            }
        }
        if (action == "door" || action == "status")
        {
            auto pos = b.GetPosition(player);
            float best = 60.f;
            for (const auto& gate : b.m_EntryExitMgr.m_Gates)
            {
                const auto distance = (gate.entry - pos).GetLength();
                if (distance > best || !b.m_EntryExitMgr.IsEntryExitActive(gate))
                    continue;
                if (action == "door")
                {
                    best = distance;
                    m_Contact = gate.entry;
                }
                m_Output << "TEST doorway " << gate.name << " pos=" << gate.entry.x << "," << gate.entry.y
                         << "," << gate.entry.z << " distance=" << distance << "\n";
            }
        }
        if (action == "approach" && input >> id && b.IsPedValid(id))
            m_Contact = b.GetPosition(id) + CVector{2.f, 0.f, 0.f};
        if (action == "jack" && input >> id && b.IsVehicleValid(id) && b.IsPedValid(player) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player) &&
            !engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, id))
            engine.ExecuteCommand(sa::COMMAND_TASK_ENTER_CAR_AS_DRIVER, player, id, 10000);
        if (action == "enter" && input >> id && b.IsVehicleValid(id))
        {
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, id, tScriptOutput{0});
            if (engine.GetResult() <= 0 && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
            {
                m_nTestVehicle = id;
                m_bEnterTestVehicle = true;
            }
        }
        if (action == "leave" && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, player))
            engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, player);
        if (action == "block" && input >> id && id != m_nTestVehicle &&
            b.IsVehicleValid(id) && b.IsVehicleValid(m_nTestVehicle) &&
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle))
        {
            m_nTestPursuit = -1;
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, id, tScriptOutput{0});
            const float lead = std::clamp(8.f + engine.GetFloatResult(0), 10.f, 36.f);
            engine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS, id, 0.f, lead, 0.f,
                                  tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2});
            m_Contact = CVector{engine.GetFloatResult(0), engine.GetFloatResult(1), engine.GetFloatResult(2)};
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, id, tScriptOutput{0});
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTestVehicle, engine.GetFloatResult(0) + 90.f);
        }
        if (action == "ram" && input >> id && id != m_nTestVehicle &&
            b.IsVehicleValid(id) && b.IsVehicleValid(m_nTestVehicle) &&
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, player, m_nTestVehicle))
        {
            const auto target = b.GetPosition(id, true);
            auto delta = target - b.GetPosition(m_nTestVehicle, true);
            delta.z = 0.f;
            if (delta.GetLength() > .01f)
            {
                // Approach with the actual player's vehicle. Native physics
                // handles collision, contact detection and damage to both cars.
                auto from = target - delta * (11.f / delta.GetLength());
                engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, from.x, from.y);
                engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, from.x, from.y, from.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, m_nTestVehicle, from.x, from.y, from.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, m_nTestVehicle, delta.Heading());
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, m_nTestVehicle, 30.f);
            }
        }
        if (action == "status")
        {
            for (auto [object, owner] : b.m_Objects.m_Objects.Entries())
            {
                if (!b.IsObjectValid(object))
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, object, tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2});
                auto obj = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(object);
                m_Output << "TEST object " << object << " at " << engine.GetFloatResult(0) << "," << engine.GetFloatResult(1)
                         << "," << engine.GetFloatResult(2);
                if (obj)
                    m_Output << " health=" << *reinterpret_cast<const float*>(obj + sa::addr::ObjectHealth);
                m_Output << "\n";
            }
            for (const auto& [ped, state] : b.m_Peds.m_State)
            {
                if (!b.IsPedValid(ped))
                    continue;
                auto pos = b.GetPosition(ped);
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, ped, tScriptOutput{0});
                const int life = engine.GetResult();
                const bool dead = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped);
                const bool aboard = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped);
                m_Output << "TEST ped " << ped << " type=" << state.scriptType << " life=" << life << " dead=" << dead
                         << " aboard=" << aboard << " at " << pos.x << "," << pos.y << "," << pos.z
                         << " leader=" << state.leader << " follow=" << state.followTask << "\n";
            }
            for (auto& script : m_pScripts->m_VM.m_Active)
                if (script->m_bMissionScoped)
                    m_Output << "TEST thread " << std::hex << script->m_nCurrentIP << std::dec << "\n";
            for (auto [car, owner] : b.m_Vehicles.m_Cars.Entries())
            {
                if (!b.IsVehicleValid(car))
                    continue;
                auto pos = b.GetPosition(car, true);
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, tScriptOutput{0});
                const int driver = engine.GetResult();
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, tScriptOutput{0});
                m_Output << "TEST vehicle " << car << " driver=" << driver << " health=" << engine.GetResult() << " at "
                         << pos.x << "," << pos.y << "," << pos.z;
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEADING, car, tScriptOutput{0});
                m_Output << " heading=" << engine.GetFloatResult(0);
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, car, tScriptOutput{0});
                if (engine.GetResult() == 530)
                    if (auto ptr = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(car))
                        m_Output << " lift=" << *reinterpret_cast<uint16_t*>(ptr + sa::addr::MiscComponentAngleOffset);
                m_Output << "\n";
            }
        }
        input.close();
        std::error_code ec;
        fs::remove(file, ec);
        m_Output << "TEST input " << action << "\n" << std::flush;
    }

    bool CGame::TestCombat(uint64_t now)
    {
        // Drive SA tasks on the player using the script's live targets and the
        // player's actual inventory. Only the game can decide hits and deaths.
        if (m_TestTargets.empty())
            return false;
        if (now < m_nNextAction)
            return true;
        auto& world = *m_pWorld;
        const int actor = world.m_Player.m_nActor;
        auto& engine = world.m_ScriptEngine;
        const CVector from = world.GetPosition(actor);
        int target = -1;
        float distance = 1.e6f;
        for (auto [blip, ped] : m_TestTargets)
        {
            if (m_HiddenTestBlips.contains(blip) || !world.m_Markers.HasBlip(blip) || !world.IsPedValid(ped) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                continue;
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, ped, tScriptOutput{0});
            if (engine.GetResult() <= 0 || engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped))
                continue;
            float range = (world.GetPosition(ped) - from).GetLength();
            if (range < distance)
            {
                target = ped;
                distance = range;
            }
        }
        if (target < 0)
            return false;
        if (engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
        {
            if (CFileMgr::HasArgument(" -vcs-campaign-test"))
                for (const auto& [ped, state] : world.m_Peds.m_State)
                    if (state.driveByTarget == target && world.IsPedValid(ped))
                        return false;
            engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, actor);
            m_nNextAction = now + 2400;
            return true;
        }
        auto at = world.GetPosition(target);
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, target, tScriptOutput{0});
        int hp = engine.GetResult();
        int weapon = 0, ammo = 0;
        for (int type : {31, 30, 29, 28, 27, 24, 22})
        {
            engine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, actor, type, tScriptOutput{0});
            if (engine.GetResult() > 0)
            {
                weapon = type;
                ammo = engine.GetResult();
                break;
            }
        }
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, actor, tScriptOutput{0});
        const int armour = engine.GetResult();
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, actor, tScriptOutput{0});
        m_Output << "TEST target=" << target << " range=" << distance << " hp=" << hp << " ammo=" << ammo
                 << " weapon=" << weapon << " armour=" << armour << " health=" << engine.GetResult()
                 << " player=" << from.x << "," << from.y << "," << from.z
                 << " pos=" << at.x << "," << at.y << "," << at.z << "\n" << std::flush;
        // Break a blocked line of fire before spending the whole magazine
        // on cover or hitting another character who walks into the shot.
        const bool blocked = target == m_nLastTarget && hp == m_nLastTargetHealth;
        m_nLastTarget = target;
        m_nLastTargetHealth = hp;
        if (distance > (ammo ? 12.f : 1.8f) || (ammo && blocked && distance > 0.1f))
        {
            auto direction = (from - at) * (1.f / distance);
            // A closer point on the same ray can still be behind cover.
            // Try a flank after an ineffective burst, then take a fresh shot.
            if (ammo && blocked)
                direction = CVector{-direction.y, direction.x, 0.f};
            auto offset = direction * (ammo ? (blocked ? 3.5f : 7.f) : 1.2f);
            engine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
            CVector standPoint;
            if (FindFiringPosition(at, offset, standPoint))
            {
                m_nLastTarget = -1;
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, actor,
                                      standPoint.x, standPoint.y, standPoint.z);
                engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, (at - standPoint).Heading());
                m_nNextAction = now + 180;
                return true;
            }
        }
        if (ammo > 0)
        {
            engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, actor, weapon);
            engine.ExecuteCommand(sa::COMMAND_TASK_SHOOT_AT_CHAR, actor, target, 1250);
        }
        else
        {
            engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, actor, 0);
            engine.ExecuteCommand(sa::COMMAND_TASK_KILL_CHAR_ON_FOOT, actor, target);
        }
        m_nNextAction = now + (ammo ? 1450 : 2300);
        return true;
    }

    // Only publish data prepared by the real SCM save menu. A world
    // snapshot between missions has not run the PS2 pre-save routine.
    void CGame::CampaignCheckpoint()
    {
        const auto& bytes = CGenericGameStorage::ms_PendingWrite;
        CGenericGameStorage::ms_bCommitted = false;
        try
        {
            Require(!m_bPreviewMission, "isolated segment cannot create a campaign checkpoint");
            const auto dir = fs::path(CFileMgr::Build) / "campaign-lab";
            fs::create_directories(dir);
            Require(!fs::is_symlink(dir) && fs::canonical(dir) == fs::absolute(dir), "invalid lab checkpoint path");
            const auto player = save::Unpack(bytes);
            save::Commit(dir, 1, bytes, fs::exists(save::Path(dir, 1)));
            CGenericGameStorage::ms_bCommitted = true;
            m_Output << "TEST checkpoint " << player.lastMission << " bytes=" << bytes.size() << "\n" << std::flush;
        }
        catch (const std::exception& error)
        {
            m_Output << "TEST checkpoint failed " << error.what() << "\n" << std::flush;
        }
        CGenericGameStorage::ms_bFinished = true;
    }

    void CGame::MissionTest()
    {
        swimTest = false;
        const bool resumed = m_bRestored && CFileMgr::HasArgument(" -vcs-campaign-resume");
        if (!m_bTestMission || (!resumed && !m_pScripts->GetMissionRequests(7)))
            return;
        auto& b = *m_pWorld;
        const auto& pager = b.m_Hud.m_Pager;
        // Observe native HUD transitions independently of the VM's decisions.
        const int help = *reinterpret_cast<const int*>(sa::addr::HelpMessageState);
        if (help != m_nTestHelpState)
        {
            m_nTestHelpState = help;
            m_Output << "HELP_TEST ms=" << m_pScripts->m_VM.m_nClock << " state=" << help
                     << " pager=" << pager.IsDisplayed() << "\n" << std::flush;
        }
        if (pager.Count() && pager.Offset() < 5.f)
        {
            const auto line = pager.Display();
            const size_t first = line.find_first_not_of(' ');
            if (first != std::string::npos && (first == 0 || first == 7))
            {
                unsigned id = 660000 + (m_pScripts->GetMissionRequests(44) ? 10 : 0) + unsigned(first);
                if (m_Captures.insert(id).second)
                {
                    VcsSnapshot(id);
                    m_Output << "PAGER_TEST frame=" << id << " text=[" << line << "]\n" << std::flush;
                }
            }
        }
        if (resumed || m_pScripts->GetMissionRequests(44))
        {
            const bool campaign = CFileMgr::HasArgument(" -vcs-campaign-test");
            if (!b.m_CutsceneMgr.m_bPlaying)
                m_nCutsceneSkips = 0;
            if (b.m_CutsceneMgr.m_bPlaying && b.m_CutsceneMgr.m_nIndex >= 180 && !m_nCutsceneSkips++)
            {
                VcsSnapshot(440002);
                b.SkipCutscene();
            }
            const auto now = m_pScripts->m_VM.m_nClock;
            if (b.m_CutsceneMgr.m_bPlaying || now < m_nNextTravel)
                return;
            if (*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) || b.m_bHudHidden)
            {
                // Scripted shops can wait for controller input while movement is disabled.
                if (campaign)
                    CampaignInput(now);
                return;
            }
            if (m_Captures.contains(44003))
            {
                if (m_Captures.insert(44004).second)
                    m_nReportAt = now + 1800;
                if (now >= m_nReportAt && m_Captures.insert(44005).second)
                    VcsSnapshot(440005);
            }
            const auto actor = b.m_Player.m_nActor;
            if (!resumed && m_Captures.insert(44006).second)
            {
                // Exercise both original forms against a live actor without
                // diverting mission execution or changing the live SCM globals.
                auto scratch = std::make_unique<CScriptVM>(m_pScripts->m_VM.m_Image);
                scratch->m_aScriptSpace[5013] = actor;
                auto& t = scratch->StartNewScript(0x37dee);
                t.m_aLocalVars[24] = actor;
                auto& flags = b.m_Peds.m_State[actor].pedFlags[1];
                const auto original = flags;
                constexpr uint64_t mask = (1ull << 26) | (1ull << 54);
                auto apply = [&](u32 pc, bool on)
                {
                    t.m_nCurrentIP = pc;
                    auto command = scratch->ReadCommand(t);
                    Require(command.op == COMMAND_SET_CHAR_FRIGHTENED_IN_JACKED_CAR &&
                                command.args.at(0).AsInt() == actor && command.args.at(1).AsInt() == int(on) &&
                                b.ProcessScriptCommand(t, command), "0368 dispatch");
                    Require(flags == (on ? original | mask : original & ~mask), "0368 changed unrelated flags");
                };
                apply(0x37dee, true);
                apply(0xc08db, false);
                flags = original;
                m_Output << "SCM_TEST 0368 actor=" << actor << " set=1 clear=1 adjacent=preserved\n" << std::flush;
            }
            if (campaign && !m_bHoldContacts && now >= m_nNextContact && !m_Contact && !m_bEnterTestVehicle &&
                b.m_nMissionFlag >= 0 && !m_pScripts->m_VM.m_aScriptSpace.at(b.m_nMissionFlag).AsInt() &&
                !b.m_nArea && b.m_bHandedOff)
            {
                const auto player = b.GetPosition(actor);
                float nearest = 1.e6f;
                for (auto& [handle, point] : m_TestContacts)
                    if (b.m_Markers.HasBlip(handle) && (point - player).GetLength() < nearest)
                    {
                        m_Contact = point;
                        nearest = (point - player).GetLength();
                    }
                if (m_Contact)
                {
                    m_nNextContact = now + 12000;
                    m_nTestVehicle = -1;
                }
            }
            if (campaign)
            {
                CampaignInput(now);
                if (!m_bHoldContacts && !m_Contact && !m_bEnterTestVehicle && m_TestTargets.empty())
                    for (auto [blip, ped] : m_TestFriends)
                        if (!m_HiddenTestBlips.contains(blip) && b.m_Markers.HasBlip(blip) && b.IsPedValid(ped))
                        {
                            auto point = b.GetPosition(ped);
                            if ((point - b.GetPosition(actor)).GetLength() > 6.f)
                            {
                                m_Contact = point + CVector{2.f, 0.f, 0.f};
                                m_Output << "TEST approach friend " << ped << "\n";
                            }
                            break;
                        }
            }
            if (campaign && b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
            {
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, actor, tScriptOutput{0});
                m_nTestVehicle = b.m_ScriptEngine.GetResult();
                m_bEnterTestVehicle = false;
            }
            std::optional<CVector> pickup;
            // For distant markers an escort cannot keep up with on-foot test travel.
            // Board a real nearby car and let the follower's own SA task handle entry.
            if (campaign && m_Contact && !m_bEnterTestVehicle && !b.m_nArea &&
                (*m_Contact - b.GetPosition(actor)).GetLength() > 80.f)
            {
                auto& engine = b.m_ScriptEngine;
                const bool driving = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor);
                int waiting = 0;
                for (const auto& [ped, state] : b.m_Peds.m_State)
                    if (state.leader == actor && b.IsPedValid(ped) && !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped) &&
                        (!driving || !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, m_nTestVehicle)))
                        ++waiting;
                if (waiting && driving)
                    return;
                if (waiting)
                {
                    const auto here = b.GetPosition(actor);
                    m_nTestVehicle = FindEscortVehicle(b, here, waiting);
                    if (m_nTestVehicle < 0)
                        return;
                    // Collect the real car and drive it back to the pickup.
                    // Never warp a passenger or mark a seat occupied ourselves.
                    if ((b.GetPosition(m_nTestVehicle, true) - here).GetLength() > 16.f)
                        pickup = here + CVector{4.f, 0.f, 0.f};
                    m_bEnterTestVehicle = true;
                    m_Output << "TEST escort vehicle=" << m_nTestVehicle << " waiting=" << waiting << "\n";
                }
            }
            if (!m_Contact && !m_bEnterTestVehicle && TestCombat(now))
                return;
            if (m_bEnterTestVehicle &&
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, m_nTestVehicle))
            {
                m_Output << "TEST enter marked car " << m_nTestVehicle << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, actor, m_nTestVehicle);
                if (pickup && b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, actor, m_nTestVehicle))
                    b.PlaceVehicle(m_nTestVehicle, *pickup);
                m_bEnterTestVehicle = false;
                m_nNextTravel = now + 3000;
            }
            else if (m_Contact)
            {
                auto p = *m_Contact;
                m_Contact.reset();
                const bool driving = b.IsVehicleValid(m_nTestVehicle) &&
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, actor, m_nTestVehicle);
                m_Output << "TEST approach mission marker " << p.x << "," << p.y << "," << p.z
                         << " driving=" << driving << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
                if (driving)
                    b.PlaceVehicle(m_nTestVehicle, p);
                else
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, actor, p.x, p.y, p.z);
                m_nNextTravel = now + 2000;
            }
            return;
        }
        auto& g = m_pScripts->m_VM.m_aScriptSpace;
        auto now = m_pScripts->m_VM.m_nClock;
        if (m_nPhase != g[5368].AsInt())
        {
            m_nPhase = g[5368].AsInt();
            m_nEntered = now;
            m_Output << "PHASE " << m_nPhase << " ms=" << now << " control=" << b.m_bHandedOff << "\n"
                     << std::flush;
        }
        auto elapsed = now - m_nEntered;
        auto once = [&](unsigned id) { return m_Captures.insert(id).second; };
        auto snap = [&](unsigned id)
        {
            if (once(id))
                VcsSnapshot(id);
        };
        if (now >= m_nReportAt && b.m_Player.m_bSpawned)
        {
            m_nReportAt = now + 1500;
            auto p = b.GetPosition(b.m_Player.m_nActor);
            m_Output << "CHECK " << now << " phase=" << m_nPhase << " player=" << p.x << "," << p.y << "," << p.z
                     << " control=" << b.m_bHandedOff << " current=" << g[2513].AsInt();
            for (int idx : {5403, 5615, 5394, 5448, 5468})
                if (b.IsVehicleValid(g[idx].AsInt()))
                {
                    auto v = b.GetPosition(g[idx].AsInt(), true);
                    m_Output << " $" << idx << "=" << v.x << "," << v.y << "," << v.z;
                }
            m_Output << "\n" << std::flush;
        }
        if (!m_bRequestedSkip && now >= 2700)
        {
            ProcessKey(VK_BACK);
            m_bRequestedSkip = true;
        }
        if (m_nPhase == 10 && now >= 2200)
            snap(410010);
        int bike = g[5403].AsInt();
        if (m_nPhase == 15 && b.m_bHandedOff && b.IsVehicleValid(bike))
        {
            if (elapsed >= 900)
                snap(410015);
            if (elapsed >= 1800 && once(15))
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, b.m_Player.m_nActor, bike);
        }
        if (m_nPhase == 20 && b.IsVehicleValid(bike))
        {
            if (elapsed >= 1400)
                snap(410020);
            if (elapsed >= 2000 && once(200))
            {
                CVector target{g[5374].AsFloat(), g[5378].AsFloat(), g[5382].AsFloat()};
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, target.x, target.y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, target.x, target.y, target.z);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, bike, target.x, target.y + 14.f,
                                                target.z);
                b.m_Camera.Aim(b.m_ScriptEngine, {target + CVector{5.f, 16.f, 4.f}, target});
            }
            if (elapsed >= 3100 && once(201))
            {
                TraceMarkers(m_Output, m_nPhase, g[5373].AsInt());
                snap(410021);
            }
            if (elapsed >= 3800 && once(20))
            {
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                float x = g[5374].AsFloat(), y = g[5378].AsFloat(), z = g[5382].AsFloat();
                m_Output << "TEST airport " << x << "," << y << "," << z << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, x, y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, x, y, z);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, bike, x, y, z);
            }
        }
        if ((m_nPhase == 15 || m_nPhase == 30 || m_nPhase == 60 || m_nPhase == 70 || m_nPhase == 80 ||
             m_nPhase == 88 || m_nPhase == 999) &&
            // The entry arrow is frustum culled until the camera faces the door at phase 88.
            elapsed >= (m_nPhase == 88 ? 2650 : 1300) && once(3000 + m_nPhase))
            TraceMarkers(m_Output, m_nPhase, g[5386].AsInt());
        if (m_nPhase == 70 || m_nPhase == 80 || m_nPhase == 88)
        {
            if (elapsed >= 1900 && once(4000 + m_nPhase))
            {
                const int n = m_nPhase == 70 ? 5375 : m_nPhase == 80 ? 5376 : 5377;
                const CVector target{g[n].AsFloat(), g[n + 4].AsFloat(), g[n + 8].AsFloat()};
                const auto offset = m_nPhase == 70   ? CVector{-7.f, -5.f, 3.f}
                                    : m_nPhase == 80 ? CVector{-20.f, 0.f, 7.f}
                                                     : CVector{-6.f, 4.f, 1.6f};
                b.m_Camera.Aim(b.m_ScriptEngine, {target + offset, target});
            }
            if (elapsed >= 2700)
                snap(411000 + m_nPhase);
            if (elapsed >= 3100 && once(5000 + m_nPhase))
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
        }
        swimTest = b.m_bHandedOff && m_nPhase == 60 && elapsed > 1500 && elapsed < 8500;
        if (swimTest && once(60))
        {
            m_Output << "TEST swim toward objective\n" << std::flush;
        }
        // Test-only travel shortcut. Never alter the VM, IF result, timer, or instruction pointer.
        if (b.m_bHandedOff && elapsed > 3500 &&
            (m_nPhase == 60 || m_nPhase == 70 || m_nPhase == 80 || m_nPhase == 88) &&
            (m_nPhase != 60 || elapsed > 9000) && once(1000 + m_nPhase))
        {
            int n = m_nPhase <= 70 ? 5375 : m_nPhase == 80 ? 5376 : 5377;
            float x = g[n].AsFloat(), y = g[n + 4].AsFloat(), z = g[n + 8].AsFloat();
            // Leave the water outside the gate, then enter at the actual radar point.
            if (m_nPhase == 60)
                y += 10.f;
            m_Output << "TEST travel " << x << "," << y << "," << z << "\n" << std::flush;
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS, b.m_Player.m_nActor);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, x, y);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, x, y, z);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor, x, y, z);
        }
        if (m_nPhase == 999)
        {
            if (CGenericGameStorage::Probe(" -vcs-save-store"))
            {
                if (elapsed > 4500 && once(59991))
                {
                    b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-pass");
                    for (auto& [id, point] : b.m_SavePickups)
                        if (b.m_nArea == point.area)
                        {
                            auto at = point.at;
                            m_Output << "SAVE TEST approaching id=" << id << "\n" << std::flush;
                            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                            at.x - 2.5f, at.y, at.z - 1.f);
                            break;
                        }
                }
                if (elapsed > 5500 && once(59992))
                    snap(650010);
                if (elapsed > 6500 && once(59993))
                    for (auto& [id, point] : b.m_SavePickups)
                        if (b.m_nArea == point.area)
                        {
                            auto at = point.at;
                            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                            at.x, at.y, at.z - 1.f);
                            break;
                        }
                return;
            }
            if (elapsed > 500)
                snap(419999);
            if (elapsed > 4200 && once(4999))
            {
                b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-pass");
                snap(419998);
            }
            if (elapsed > 6000 && b.m_nArea && once(5999))
            {
                auto p = b.GetPosition(b.m_Player.m_nActor);
                for (const auto& gate : b.m_EntryExitMgr.m_Gates)
                    if (gate.from == b.m_nArea && (gate.entry - p).GetLength() < 40.f)
                    {
                        m_Output << "TEST exit through " << gate.name << "\n" << std::flush;
                        b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                        gate.entry.x, gate.entry.y, gate.entry.z);
                        break;
                    }
            }
            if (elapsed > 10000 && once(6999))
            {
                b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-exit");
                TraceMarkers(m_Output, m_nPhase, g[5386].AsInt());
                snap(419997);
            }
            if (elapsed > 10600 && once(7001))
                snap(419996);
            if (elapsed > 14300 && once(7003))
                snap(419993);
            if (elapsed > 11200 && once(7002))
            {
                snap(419995);
                m_Output << "TEST radar hidden hud=" << b.m_bHudHidden << " radar=" << b.m_bRadarHidden
                         << " interior=" << b.m_bInteriorRadarHidden << "\n" << std::flush;
                if (CFileMgr::HasArgument(" -vcs-map-test"))
                {
                    host::setup::mapProbe = 1;
                    host::setup::menu[0x33] = 1;
                }
            }
            // During free roam, visit the closest SCM-created street pickup for
            // the pistol. Only the native pickup system can supply ammunition.
            const bool campaign = CFileMgr::HasArgument(" -vcs-campaign-test");
            if (elapsed > 11500 && !b.m_nArea && m_Contact && !m_TestAmmoPickups.empty() &&
                (once(7998) || (campaign && elapsed > 13600 && once(7997))))
            {
                auto pos = b.GetPosition(b.m_Player.m_nActor);
                float nearest = std::numeric_limits<float>::max();
                std::optional<CVector> pickup;
                int pickupId = -1;
                for (auto [id, point] : m_TestAmmoPickups)
                {
                    float distance = (point - pos).GetLength();
                    if (b.m_StreetPickups.contains(id) && distance < nearest)
                    {
                        nearest = distance;
                        pickupId = id;
                        pickup = point;
                    }
                }
                if (pickup)
                {
                    auto p = *pickup;
                    m_TestAmmoPickups.erase(pickupId);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, b.m_Player.m_nActor,
                                                      p.x, p.y, p.z);
                    m_Output << "TEST approach SCM pickup " << p.x << "," << p.y << "," << p.z << "\n" << std::flush;
                }
            }
            if (elapsed > (campaign ? 15700 : 13600) && !b.m_nArea && m_Contact && once(7999))
            {
                auto p = *m_Contact;
                m_Contact.reset();
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, b.m_Player.m_nActor, 22,
                                                tScriptOutput{0});
                m_Output << "TEST inventory before contact ammo=" << b.m_ScriptEngine.GetResult() << "\n";
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
                m_Output << "TEST approach SCM contact " << p.x << "," << p.y << "," << p.z << "\n" << std::flush;
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor, p.x, p.y, p.z);
            }
        }
        if (m_nPhase >= 30 && m_nPhase <= 90 && elapsed < 80000 && elapsed % 3000 >= 1500)
            snap(410000 + m_nPhase * 100 + unsigned(elapsed / 3000));
    }
} // namespace vcs

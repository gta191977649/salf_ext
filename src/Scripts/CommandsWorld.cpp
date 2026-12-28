#include "Platform/SA/Addresses.h"
#include "Platform/SA/FxSystem.h"
#include "World/World.h"
#include "Core/FileMgr.h"
namespace vcs
{
    bool CWorld::ProcessWorldCommands(CRunningScript& t, const tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };

        switch (d.op)
        {
        case COMMAND_UNKNOWN_COMMAND_71DF:
        {
            // 0x2D5558 tests the live shortcut taxi, not the destination
            // flag. The PS2 service requests model 0xB7 at 0x24D848.
            const int model = m_ModelInfo.GetModelId(0xB7);
            bool present = false;
            if (model >= 0 && m_TaxiDestination)
                for (const auto& [car, owner] : m_Vehicles.m_Cars.Entries())
                {
                    if (!IsVehicleValid(car) || m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car))
                        continue;
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, car, tScriptOutput{0});
                    if (m_ScriptEngine.GetResult() != model)
                        continue;
                    const auto pos = GetPosition(car, true);
                    present = std::any_of(m_TaxiStarts.begin(), m_TaxiStarts.end(),
                        [&](const auto& stop) { return (stop.position - pos).GetLength() < 3.f; });
                    if (present)
                        break;
                }
            test(present);
            break;
        }
        case COMMAND_SET_FREE_RESPRAYS:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_FREE_RESPRAYS, h != 0 ? 1 : 0);
            break;
        case COMMAND_SET_WEATHER_EXTRA_COLOUR_LIGHT_DIRECTION:
        {
            // US 0x1E3390 normalises the extra-colour light independently
            // of the moving outdoor sun. The zero vector defaults to +X.
            const auto dir = xyz(0);
            const float length = dir.GetLength();
            if (!std::isfinite(length))
                return false;
            m_Weather.m_ExtraLight = length > 0.f ? dir * (1.f / length) : CVector{1.f, 0.f, 0.f};
            break;
        }
        case COMMAND_UNKNOWN_RADAR_COMMAND_0628_04BB:
            // 00115430 releases the entity marker references and clears all
            // 75 PS2 radar traces. Never touch unrelated SA traces or spheres.
            for (int id : m_Markers.ClearBlips())
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, id);
            break;
        case COMMAND_REMOVE_PARTICLE_EFFECTS_IN_AREA:
        {
            // Expire particles in world space. FxEmitterBP owns removal and
            // the free list, including when emitters share a blueprint.
            const auto aabbMin = xyz(0), aabbMax = xyz(3);
            const auto inside = [](float x, float a, float b) { return x >= std::min(a,b) && x <= std::max(a,b); };
            for (auto system : *reinterpret_cast<sa::tFxSystem*(*)[17]>(sa::addr::FxSystems))
            {
                auto bp = system ? system->blueprint : nullptr;
                if (!bp || !bp->primitives)
                    continue;
                for (unsigned i = 0; i < bp->count; ++i)
                {
                    const auto prim = bp->primitives[i];
                    if (!prim)
                        continue;
                    auto p = prim->head;
                    for (unsigned j = 0; p && j < prim->count; ++j, p = p->next)
                    {
                        if (p->system == system && inside(p->position.x, aabbMin.x, aabbMax.x) &&
                            inside(p->position.y, aabbMin.y, aabbMax.y) && inside(p->position.z, aabbMin.z, aabbMax.z))
                            p->elapsed = p->life;
                    }
                }
            }
            break;
        }
        case COMMAND_DISPLAY_2_FLOAT_VALUES:
            // SLUS-21590 00333E48 is a retail debug stub. The decoder has
            // already consumed the four operands, including the display point.
            m_Scripts.m_Log << "SCM_FLOATS " << I(0) << "," << I(1) << " " << F(2) << "," << F(3) << "\n";
            break;
        case COMMAND_UNKNOWN_COMMAND_27D4:
        case COMMAND_NOP_CAR_VCS_041E:
            // 00333E60 returns immediately. 00334050 reads one input only.
            break;
        case COMMAND_CALC_SCREEN_COORDS:
        {
            using Project = bool(__cdecl*)(const CVector&, CVector*, float*, float*, bool, bool);
            CVector screen{};
            float sx{}, sy{};
            const int width = *reinterpret_cast<int*>(sa::addr::ScreenWidth);
            const int height = *reinterpret_cast<int*>(sa::addr::ScreenHeight);
            if (width <= 0 || height <= 0 || !a[3].ptr || !a[4].ptr)
                return false;
            reinterpret_cast<Project>(sa::addr::CalcScreenCoors)(xyz(0), &screen, &sx, &sy, true, true);
            // 00391888 maps the PS2 512x448 raster to 384x272 script units.
            a[3].Set(SCRIPT_VAR::FromFloat(screen.x * 384.f / width));
            a[4].Set(SCRIPT_VAR::FromFloat(screen.y * 272.f / height));
            break;
        }
        case COMMAND_IS_BUTTON_PRESSED:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_BUTTON_PRESSED, h, I(1)));
            break;
        case COMMAND_POINT_CAMERA_AT_PLAYER:
            if (!(IsPedValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CHAR, h, I(1), I(2));
            break;
        case COMMAND_POINT_CAMERA_AT_CAR:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CAR, h, I(1), I(2));
            break;
        case COMMAND_GET_CLOSEST_STRAIGHT_ROAD:
        case COMMAND_GET_CLOSEST_CAR_NODE:
        case COMMAND_GET_CLOSEST_CAR_NODE_WITH_HEADING:
        case COMMAND_GET_NTH_CLOSEST_CHAR_NODE:
        case COMMAND_GET_NTH_CLOSEST_CAR_NODE:
        {
            const bool pair = d.op == COMMAND_GET_CLOSEST_STRAIGHT_ROAD;
            const bool pedestrian = d.op == COMMAND_GET_NTH_CLOSEST_CHAR_NODE;
            const bool nth = pedestrian || d.op == COMMAND_GET_NTH_CLOSEST_CAR_NODE;
            const bool heading = d.op == COMMAND_GET_CLOSEST_CAR_NODE_WITH_HEADING;
            const size_t output = pair ? 5 : nth ? 4 : 3;
            const size_t count = pair ? 7 : heading ? 4 : 3;
            if (a.size() != output + count || (nth && I(3) < 0))
                return false;
            for (size_t i = output; i < a.size(); ++i)
                if (!a[i].ptr)
                    return false;
            auto point = ResolveScriptGround(xyz(0));
            // SLUS-21590 0x36D0BC and 0x36D1F4 convert a one-based rank to a skip count.
            const unsigned rank = nth && I(3) > 0 ? unsigned(I(3) - 1) : 0;
            auto setPoint = [&](size_t n, CVector p)
            {
                a[n].Set(SCRIPT_VAR::FromFloat(p.x));
                a[n + 1].Set(SCRIPT_VAR::FromFloat(p.y));
                a[n + 2].Set(SCRIPT_VAR::FromFloat(p.z));
            };
            if (pedestrian)
            {
                setPoint(output, m_PathFind.FindPedNode(point, rank));
                break;
            }
            auto road = m_PathFind.FindRoad(point, rank, pair ? F(3) : 0.f, pair ? F(4) : 10000.f);
            setPoint(output, road.first);
            if (pair)
                setPoint(output + 3, road.second);
            if (pair || heading)
                a.back().Set(SCRIPT_VAR::FromFloat(road.heading));
            break;
        }
        case COMMAND_IS_POINT_OBSCURED_BY_A_MISSION_ENTITY:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_POINT_OBSCURED_BY_A_MISSION_ENTITY, F(0), F(1), F(2), F(3), F(4), F(5)));
            break;
        case COMMAND_CREATE_RANDOM_CAR_FOR_CAR_PARK:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CAR_FOR_CAR_PARK, F(0), F(1), F(2), F(3));
            break;
        case COMMAND_SET_CAMERA_IN_FRONT_OF_PLAYER:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_IN_FRONT_OF_PLAYER);
            break;
        case COMMAND_GET_POSITION_OF_ANALOGUE_STICKS:
            if (!(a[1].ptr && a[2].ptr && a[3].ptr && a[4].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_POSITION_OF_ANALOGUE_STICKS, h, tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2}, tScriptOutput{3});
            a[1].Set(m_ScriptEngine.GetResult(0));
            a[2].Set(m_ScriptEngine.GetResult(1));
            a[3].Set(m_ScriptEngine.GetResult(2));
            a[4].Set(m_ScriptEngine.GetResult(3));
            break;
        case COMMAND_GET_ANGLE_BETWEEN_2D_VECTORS:
            if (!(a[4].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_ANGLE_BETWEEN_2D_VECTORS, F(0), F(1), F(2), F(3), tScriptOutput{0});
            a[4].Set(SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case COMMAND_GET_DOT_PRODUCT_OF_2D_VECTORS:
            a.at(4).Set(SCRIPT_VAR::FromFloat(F(0) * F(2) + F(1) * F(3)));
            break;
        case COMMAND_GET_DOT_PRODUCT_OF_3D_VECTORS:
            a.at(6).Set(SCRIPT_VAR::FromFloat(F(0) * F(3) + F(1) * F(4) + F(2) * F(5)));
            break;
        case COMMAND_SAVE_FLOAT_TO_DEBUG_FILE:
            // SLUS 00333D48 consumes one float and returns. Keep diagnostics in the local trace.
            m_Scripts.m_Log << "SCM_FLOAT " << F(0) << "\n";
            break;
        case COMMAND_SAVE_NEWLINE_TO_DEBUG_FILE:
            m_Scripts.m_Log << "\n" << std::flush;
            break;
        case COMMAND_REGISTER_OUTFIT_CHANGED:
            // SLUS 001851C8 increments a single statistic.
            ++m_Player.m_nOutfitChanges;
            break;
        case COMMAND_ADD_AMMO_TO_CHAR:
        {
            const int weapon = CWeapon::Resolve(m_ScriptEngine, I(1));
            if (!IsPedValid(h) || weapon < 0)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_AMMO_TO_CHAR, h, weapon, I(2));
            break;
        }
        case COMMAND_IS_CHAR_FIGHTING:
        {
            auto actor = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            auto tasks = actor ? *reinterpret_cast<void**>(actor + sa::addr::PedIntelligence) : nullptr;
            test(tasks && reinterpret_cast<void*(__thiscall*)(void*)>(sa::addr::GetTaskFighting)(tasks));
            break;
        }
        case COMMAND_GET_CHAR_HEALTH:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, h, tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_IS_MODEL_AVAILABLE:
            test(m_ModelInfo.GetModelId(h) >= 0);
            break;
        case COMMAND_GET_DISTANCE_BETWEEN_COORDS_3D:
            a[6].Set(SCRIPT_VAR::FromFloat((xyz(0) - xyz(3)).GetLength()));
            break;
        case COMMAND_UNKNOWN_WORLD_STREAMING_CHECK_COMMAND_6292:
            test(*reinterpret_cast<int*>(sa::addr::StreamingQueue) < 6 &&
                 !*reinterpret_cast<int*>(sa::addr::ChannelStatus) &&
                 !*reinterpret_cast<int*>(sa::addr::ChannelStatus + sa::addr::ChannelStride));
            break;
        case COMMAND_UNKNOWN_VEHICLE_COMMAND_6C1A:
        {
            auto vehicle = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            test(vehicle && (vehicle[sa::addr::VehicleControlFlags + 2] & 2));
            break;
        }
        case COMMAND_UNKNOWN_COMMAND_8850:
            m_nWorldMode = h;
            break;
        case COMMAND_UNKNOWN_COMMAND_6717:
            m_fWorldTimer = h ? 0.f : -1.f;
            break;
        case COMMAND_UNKNOWN_CAMERA_COMMAND_7432:
            m_bCameraFlag = h != 0;
            break;
        case COMMAND_UNKNOWN_RADAR_COMMAND_0628_04BD:
            if (h)
                m_RadarAnchor = GetPosition(m_Player.m_nActor);
            else
                m_RadarAnchor.reset();
            break;
        case COMMAND_UNKNOWN_RADAR_SET_COORDS_COMMAND_6295:
            // 0x2D60D0 writes the same reference position as 04BD. Empire
            // rooms use the site coordinates instead of the interior player.
            m_RadarAnchor = xyz(0);
            break;
        case COMMAND_UNKNOWN_RADAR_SET_COORDS_COMMAND_0472:
            m_RadarOrigin = xyz(0);
            break;
        case COMMAND_CHANGE_CAR_COLOUR_SET:
        case COMMAND_CHANGE_CAR_SCRIPT_COLOUR_SET:
        case COMMAND_CHANGE_CHAR_COLOUR_SET:
        {
            const bool car = d.op != COMMAND_CHANGE_CHAR_COLOUR_SET;
            if (car ? !IsVehicleValid(h) : !IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(car ? sa::COMMAND_GET_CAR_MODEL : sa::COMMAND_GET_CHAR_MODEL, h, tScriptOutput{0});
            const int model = m_ScriptEngine.GetResult();
            const auto& palette = d.op == COMMAND_CHANGE_CAR_COLOUR_SET ? m_ModelInfo.m_CarColours : m_ModelInfo.m_Colours;
            auto colours = palette.find({model, I(1)});
            if (colours == palette.end() && d.op == COMMAND_CHANGE_CAR_COLOUR_SET)
            {
                // A missing variation falls back to a random valid pair for this model.
                auto first = palette.lower_bound({model, 0});
                auto last = palette.lower_bound({model + 1, 0});
                if (first != last)
                    colours = std::next(first, std::rand() % std::distance(first, last));
            }
            if (colours == palette.end())
                return false;
            if (car)
            {
                auto first = m_ModelInfo.CarColour(colours->second[0]);
                auto second = m_ModelInfo.CarColour(colours->second[1]);
                if (first < 0 || second < 0)
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_CAR_COLOUR, h, first, second);
                m_Scripts.m_Log << "CAR_COLOUR model=" << model << " set=" << I(1) << " slots=" << first << "," << second << "\n";
            }
            else
            {
                if (!palette.contains({model, 0}))
                    return false;
                m_Peds.m_State[h].colourSet = I(1);
                m_Scripts.m_Log << "PED_COLOUR actor=" << h << " model=" << model << " set=" << I(1) << "\n";
            }
            break;
        }
        case COMMAND_CREATE_SINGLE_PARTICLE:
        case COMMAND_ADD_MOVING_PARTICLE_EFFECT:
        {
            // The shared SA emitters accept individual particles without allocating
            // a long-lived effect or damaging a ped near a purely visual flame.
            constexpr int Smoke = 9, Sparks = 11;
            bool fire = d.op == COMMAND_CREATE_SINGLE_PARTICLE && h == 13;
            bool smoke = d.op == COMMAND_CREATE_SINGLE_PARTICLE && h == 58;
            bool moving = d.op == COMMAND_ADD_MOVING_PARTICLE_EFFECT && h == 18;
            if (!fire && !smoke && !moving)
                return false;
            auto system = reinterpret_cast<void**>(sa::addr::FxSystems)[smoke ? Smoke : Sparks];
            if (!system)
                return false;
            auto at = xyz(1), velocity = xyz(4);
            const float size = std::clamp(F(7), .01f, 20.f);
            struct tMultiplier { float r, g, b, a, size, rotation, life; };
            tMultiplier mult = smoke ? tMultiplier{.17f, .15f, .14f, .84f, size, 1.f, 1.f} :
                                       tMultiplier{1.f, .49f, .08f, 1.f, size, 1.f, .65f};
            if (moving)
            {
                mult.r = I(8) / 255.f;
                mult.g = I(9) / 255.f;
                mult.b = I(10) / 255.f;
                mult.a = F(11);
            }
            using Emit = void(__thiscall*)(void*, const CVector&, const CVector&, float, const tMultiplier&,
                                           float, float, float, bool);
            reinterpret_cast<Emit>(sa::addr::AddParticle)(system, at, velocity, 0.f, mult, -1.f, 1.2f, .6f, false);
            break;
        }
        case COMMAND_SET_ONSCREEN_COUNTER_COLOUR:
        case COMMAND_SET_ONSCREEN_COUNTER_BACKGROUND_COLOUR:
        {
            auto& field = d.op == COMMAND_SET_ONSCREEN_COUNTER_COLOUR ?
                          m_CounterStyle.colour : m_CounterStyle.background;
            field = {u8(h), u8(I(1)), u8(I(2)), u8(I(3))};
            break;
        }
        case COMMAND_DISPLAY_ONSCREEN_COUNTER_WITH_STRING_AND_MAX_NUMBER:
        case COMMAND_DISPLAY_ONSCREEN_COUNTER_WITH_STRING:
        case COMMAND_DISPLAY_NTH_ONSCREEN_COUNTER_WITH_STRING:
        {
            const int slot = d.op == COMMAND_DISPLAY_NTH_ONSCREEN_COUNTER_WITH_STRING ? I(2) : 0;
            const auto& vars = m_Scripts.m_VM.m_aScriptSpace;
            if (unsigned(a[0].index) >= vars.size() || a[0].ptr != &vars[a[0].index] || unsigned(slot) >= 4)
                return false;
            auto label = m_CutsceneMgr.m_Messages.find(a.back().val.str);
            if (label == m_CutsceneMgr.m_Messages.end())
                return false;
            std::erase_if(m_Counters, [slot](const auto& it) { return it.second.slot == slot; });
            auto& counter = m_Counters[a[0].index] = m_CounterStyle;
            if (d.op == COMMAND_DISPLAY_ONSCREEN_COUNTER_WITH_STRING_AND_MAX_NUMBER)
                counter.maximum = I(1);
            counter.type = d.op == COMMAND_DISPLAY_ONSCREEN_COUNTER_WITH_STRING_AND_MAX_NUMBER ? I(2) : I(1);
            counter.slot = slot;
            counter.text = label->second;
            break;
        }
        case COMMAND_SET_TEXT_SCALE:
            m_TextStyle.sx = F(0);
            m_TextStyle.sy = F(1);
            break;
        case COMMAND_SET_TEXT_CENTRE:
            m_TextStyle.centred = h != 0;
            break;
        case COMMAND_SET_TEXT_WRAPX:
            m_TextStyle.wrap = F(0);
            break;
        case COMMAND_SET_TEXT_COLOUR:
            m_TextStyle.colour = {u8(h), u8(I(1)), u8(I(2)), u8(I(3))};
            break;
        case COMMAND_DISPLAY_TEXT:
        case COMMAND_DISPLAY_TEXT_WITH_NUMBER:
        case COMMAND_DISPLAY_TEXT_WITH_2_NUMBERS:
        {
            const auto it = m_CutsceneMgr.m_Messages.find(a[2].val.str);
            if (it == m_CutsceneMgr.m_Messages.end() || m_DisplayText.size() >= 96)
                return false;
            auto& line = m_DisplayText.emplace_back(m_TextStyle);
            line.x = F(0);
            line.y = F(1);
            line.text = it->second;
            for (size_t i = 3; i < a.size(); ++i)
                if (auto pos = line.text.find("~1~"); pos != std::string::npos)
                    line.text.replace(pos, 3, std::to_string(I(i)));
            break;
        }
        case COMMAND_CLEAR_ONSCREEN_COUNTER:
            if (!a[0].ptr)
                return false;
            m_Counters.erase(a[0].index);
            break;
        case COMMAND_IS_POINT_ON_SCREEN:
        {
            auto p = xyz(0);
            if (p.z == -100.f || p.z <= -250.f)
                p.z = Ground(p, "visibility");
            test(reinterpret_cast<bool(__thiscall*)(void*, const CVector&, float)>(sa::addr::IsSphereVisible)(
                reinterpret_cast<void*>(sa::addr::TheCamera), p, F(3)));
            break;
        }
        case COMMAND_SWITCH_RUBBISH:
            return m_Rubbish.SetVisibility(h != 0);
        case COMMAND_UNKNOWN_PAD_COMMAND_52A7:
            test((*reinterpret_cast<const uint16_t*>(sa::addr::ControlsDisabled) & 0x20) != 0);
            break;
        case COMMAND_IS_THIS_VEHICLE_A_BIKE:
        case COMMAND_IS_THIS_VEHICLE_A_HELI:
        case COMMAND_IS_BOAT:
        case COMMAND_IS_CAR_ARMED_WITH_ANY_BOMB:
        {
            auto vehicle = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!vehicle)
            {
                test(false);
                break;
            }
            int type = *reinterpret_cast<int*>(vehicle + sa::addr::VehicleType);
            if (d.op == COMMAND_IS_CAR_ARMED_WITH_ANY_BOMB)
                test((vehicle[sa::addr::VehicleBombFlags] & 7) != 0);
            else if (d.op == COMMAND_IS_THIS_VEHICLE_A_BIKE)
                test(type == 9 || type == 10);
            else if (d.op == COMMAND_IS_THIS_VEHICLE_A_HELI)
                test(type == 3 || type == 7);
            else
                test(type == 5);
            break;
        }
        case COMMAND_SET_RESTART_MISSION_TAXI_START:
            // The US script registers up to sixteen independent pickup sites.
            if (m_TaxiStarts.size() < 16)
                m_TaxiStarts.push_back({xyz(0), F(3)});
            break;
        case COMMAND_SET_RESTART_MISSION_TAXI_DESTINATION:
            m_TaxiDestination = tTaxiStop{xyz(0), F(3)};
            break;
        case COMMAND_CLEAR_TAXI_SHORTCUT:
            m_TaxiDestination.reset();
            break;
        case COMMAND_SET_CLOCK_EVENT:
            // The PS2 scheduler keeps the active event unless explicitly cleared.
            if (!m_ClockEvent.event || !I(2))
                m_ClockEvent = {u8(h), u8(I(1)), uint16_t(I(2)), false};
            break;
        case COMMAND_SWITCH_WORLD_PROCESSING:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_WORLD_PROCESSING, int(!h));
            break;
        case COMMAND_USE_TEXT_COMMANDS:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_USE_TEXT_COMMANDS, h);
            break;
        case COMMAND_IS_DEVELOPER_FLAG_ACTIVE:
            test(CFileMgr::HasArgument(" -vcs-developer"));
            break;
        case COMMAND_IS_WANTED_LEVEL_GREATER:
            if (h != m_Player.m_nActor)
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_WANTED_LEVEL_GREATER, m_Player.m_nPlayer, I(1)));
            break;
        case COMMAND_HAS_PLAYER_BEEN_ARRESTED:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ARRESTED, h));
            break;
        case COMMAND_IS_CHAR_HEALTH_GREATER:
        case COMMAND_IS_ARMOUR_HEALTH_GREATER:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_IS_CHAR_HEALTH_GREATER ? sa::COMMAND_GET_CHAR_HEALTH :
                                          sa::COMMAND_GET_CHAR_ARMOUR, h, tScriptOutput{0});
            test(m_ScriptEngine.GetResult() > I(1));
            break;
        case COMMAND_IS_CHAR_ON_FOOT:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_FOOT, h));
            break;
        case COMMAND_IS_CURRENT_CHAR_WEAPON:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, h, tScriptOutput{0});
            test(CWeapon::ToScript(m_ScriptEngine.GetResult(), -1) == I(1));
            break;
        case COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA:
        {
            int model = I(4) < 0 ? -1 : m_ModelInfo.GetModelId(I(4));
            if ((model < 0 && I(4) >= 0) || !a[5].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA, F(0), F(1), F(2), F(3),
                                          model, tScriptOutput{0});
            int car = m_ScriptEngine.GetResult();
            if (car >= 0 && !m_Vehicles.m_Cars.Contains(car))
                m_Vehicles.m_Cars.Register(car, t.m_nOwnerId);
            a[5].Set(car);
            break;
        }
        case COMMAND_LOAD_SCENE:
        {
            auto p = xyz(0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, p.z);
            break;
        }
        case COMMAND_SET_AREA_VISIBLE:
        {
            // SLUS-21590 0x1E31A8 stores a mode, not an IPL area identifier.
            // Only world transitions and cutscene assets select the SA area.
            m_nVisibilityMode = h;
            m_Scripts.m_Log << "VISIBILITY mode=" << m_nVisibilityMode << " area="
                            << (m_CutsceneMgr.m_bPlaying ? m_CutsceneMgr.m_nSceneArea : m_nArea) << "\n";
            break;
        }
        case COMMAND_SWITCH_ROADS_ON:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_ROADS_ON, F(0), F(1), F(2), F(3), F(4), F(5));
            break;
        case COMMAND_SWITCH_PED_ROADS_ON:
        case COMMAND_CLEAR_AREA_OF_CARS:
        case COMMAND_CLEAR_AREA_OF_CHARS:
        {
            const auto op = d.op == COMMAND_SWITCH_PED_ROADS_ON ? sa::COMMAND_SWITCH_PED_ROADS_ON :
                            d.op == COMMAND_CLEAR_AREA_OF_CARS ? sa::COMMAND_CLEAR_AREA_OF_CARS :
                                                                sa::COMMAND_CLEAR_AREA_OF_CHARS;
            m_ScriptEngine.ExecuteCommand(op, F(0), F(1), F(2), F(3), F(4), F(5));
            break;
        }
        case COMMAND_FREEZE_CAR_POSITION:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, h, I(1));
            break;
        case COMMAND_IS_PLAYER_SHOOTING_IN_AREA:
            if (h != m_Player.m_nActor || !IsPedValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING_IN_AREA, h, F(1), F(2), F(3), F(4), I(5)));
            break;
        case COMMAND_IS_CHAR_TARGETTING_CHAR:
            if (h != m_Player.m_nActor || !IsPedValid(h))
                return false;
            test(IsPedValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_TARGETTING_CHAR, m_Player.m_nPlayer, I(1)));
            break;
        case COMMAND_IS_CHAR_TOUCHING_VEHICLE:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_TOUCHING_VEHICLE, h, I(1)));
            break;
        case COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CHAR:
        case COMMAND_HAS_CAR_BEEN_DAMAGED_BY_CHAR:
        {
            bool ped = d.op == COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CHAR;
            test((ped ? IsPedValid(h) : IsVehicleValid(h)) && IsPedValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(ped ? sa::COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CHAR :
                                                     sa::COMMAND_HAS_CAR_BEEN_DAMAGED_BY_CHAR, h, I(1)));
            break;
        }
        case COMMAND_SWITCH_STREAMING:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_STREAMING, h);
            break;
        case COMMAND_SET_RADAR_ZOOM:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_RADAR_ZOOM, h);
            break;
        case COMMAND_UNKNOWN_RADAR_COMMAND_1835:
        {
            if (!m_Player.m_bSpawned || !std::isfinite(F(0)))
                return false;
            const auto centre = m_RadarAnchor.value_or(GetPosition(m_Player.m_nActor));
            const auto count = m_Markers.MarkExteriorBlips(centre, F(0));
            m_Scripts.m_Log << "RADAR exterior radius=" << F(0) << " marked=" << count << "\n";
            break;
        }
        case COMMAND_UNKNOWN_COMMAND_5721:
        {
            // SLUS-21590 0x2D5BB0 passes XYZ, a boolean and the island to 0x3AE8F8.
            const auto at = xyz(0);
            if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z))
                return false;
            m_SaveLocation = {at, I(3) != 0, I(4)};
            m_Scripts.m_Log << "SAVE location=" << at.x << "," << at.y << "," << at.z
                            << " flag=" << m_SaveLocation.flag << " level=" << m_SaveLocation.level << "\n";
            break;
        }
        case COMMAND_SWITCH_EMERGENCY_SERVICES:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_EMERGENCY_SERVICES, h);
            break;
        case COMMAND_SWITCH_ROADS_OFF:
        case COMMAND_SWITCH_PED_ROADS_OFF:
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_SWITCH_ROADS_OFF ? sa::COMMAND_SWITCH_ROADS_OFF :
                                          sa::COMMAND_SWITCH_PED_ROADS_OFF, F(0), F(1), F(2), F(3), F(4), F(5));
            break;
        case COMMAND_ADD_HOSPITAL_RESTART:
        case COMMAND_ADD_POLICE_RESTART:
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_ADD_HOSPITAL_RESTART ? sa::COMMAND_ADD_HOSPITAL_RESTART :
                                          sa::COMMAND_ADD_POLICE_RESTART, F(0), F(1), F(2), F(3), 0);
            break;
        case COMMAND_SET_TOTAL_NUMBER_OF_MISSIONS:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TOTAL_NUMBER_OF_MISSIONS, h);
            break;
        case COMMAND_SET_PROGRESS_TOTAL:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PROGRESS_TOTAL, h);
            break;
        case COMMAND_GET_PROGRESS_PERCENTAGE:
        case COMMAND_READ_KILL_FRENZY_STATUS:
            if (!a[0].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_GET_PROGRESS_PERCENTAGE ?
                    sa::COMMAND_GET_PROGRESS_PERCENTAGE : sa::COMMAND_READ_KILL_FRENZY_STATUS, tScriptOutput{0});
            a[0].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_ARE_ANY_CAR_CHEATS_ACTIVATED:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_ARE_ANY_CAR_CHEATS_ACTIVATED));
            break;
        case COMMAND_GET_NUM_OF_MODELS_KILLED_BY_PLAYER:
        {
            int model = m_ModelInfo.GetModelId(h);
            if (!a[1].ptr || model < 0 || !m_Player.m_bSpawned)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_NUM_OF_MODELS_KILLED_BY_PLAYER, m_Player.m_nPlayer,
                                          model, tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        }
        case COMMAND_RESET_NUM_OF_MODELS_KILLED_BY_PLAYER:
            if (!m_Player.m_bSpawned)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESET_NUM_OF_MODELS_KILLED_BY_PLAYER, m_Player.m_nPlayer);
            break;
        case COMMAND_IS_CHAR_IN_MODEL:
        {
            int model = m_ModelInfo.GetModelId(I(1));
            if (model < 400)
                return false;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_MODEL, h, model));
            break;
        }
        case COMMAND_IS_CHAR_IN_ANY_BOAT:
        case COMMAND_IS_CHAR_SITTING_IN_ANY_CAR:
        case COMMAND_IS_CHAR_IN_FLYING_VEHICLE:
        {
            auto op = d.op == COMMAND_IS_CHAR_IN_ANY_BOAT ? sa::COMMAND_IS_CHAR_IN_ANY_BOAT :
                      d.op == COMMAND_IS_CHAR_IN_FLYING_VEHICLE ? sa::COMMAND_IS_CHAR_IN_FLYING_VEHICLE :
                                                                 sa::COMMAND_IS_CHAR_SITTING_IN_ANY_CAR;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(op, h));
            break;
        }
        case COMMAND_IS_AREA_OCCUPIED:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_AREA_OCCUPIED, F(0), F(1), F(2), F(3), F(4), F(5),
                                                I(6), I(7), I(8), I(9), I(10)));
            break;
        case COMMAND_ADD_SET_PIECE:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SET_PIECE, h, F(1), F(2), F(3), F(4), F(5), F(6),
                                          F(7), F(8), F(9), F(10), F(11), F(12));
            break;
        case COMMAND_GET_WHEELIE_STATS:
            if (!m_Player.m_bSpawned || h != m_Player.m_nActor || a.size() != 7 ||
                !std::all_of(a.begin() + 1, a.end(), [](auto& arg) { return arg.ptr != nullptr; }))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_WHEELIE_STATS, m_Player.m_nPlayer, tScriptOutput{0},
                                          tScriptOutput{1}, tScriptOutput{2}, tScriptOutput{3}, tScriptOutput{4},
                                          tScriptOutput{5});
            for (unsigned i = 1; i <= 6; i++)
                a[i].Set(m_ScriptEngine.GetResult(i - 1));
            break;
        case COMMAND_DECLARE_MISSION_FLAG:
            if (!a[0].ptr || a[0].type < 0xcd)
                return false;
            m_nMissionFlag = a[0].index;
            break;
        case COMMAND_CREATE_MONEY_PICKUP:
        {
            if (!a.at(4).ptr)
                return false;
            auto at = ResolveScriptGround(xyz(0));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_MONEY_PICKUP, at.x, at.y, at.z, I(3), 0,
                                          tScriptOutput{0});
            const int pickup = m_ScriptEngine.GetResult();
            Require(pickup > 0, "cash pickup allocation");
            a[4].Set(pickup);
            m_Pickups.Register(pickup, t.m_nOwnerId);
            m_StreetPickups.erase(pickup);
            break;
        }
        case COMMAND_CREATE_PICKUP:
        case COMMAND_CREATE_PICKUP_WITH_AMMO:
        {
            const bool ammo = d.op == COMMAND_CREATE_PICKUP_WITH_AMMO;
            const int model = m_ModelInfo.GetModelId(h), type = I(1);
            if (!a.back().ptr || model < 0 || (type != 11 && type != 3))
                return false;
            auto at = xyz(ammo ? 3 : 2);
            // VCS street pickups use type 11. On SA this is PICKUP_ON_STREET (2).
            int kind = type == 11 ? 2 : 3;
            if (ammo)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP_WITH_AMMO, model, kind, I(2),
                                              at.x, at.y, at.z, tScriptOutput{0});
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP, model, kind, at.x, at.y, at.z,
                                              tScriptOutput{0});
            int id = m_ScriptEngine.GetResult();
            Require(id > 0, "pickup allocation");
            a.back().Set(id);
            m_Pickups.Register(id, t.m_nOwnerId);
            if (kind == 2)
                m_StreetPickups.insert(id);
            else
                m_StreetPickups.erase(id);
            if (h == m_ModelInfo.m_nSaveModel)
            {
                m_SavePickups[id] = {at, m_nArea};
                m_Scripts.m_Log << "SAVE pickup id=" << id << " area=" << m_nArea << " pos=" << at.x << ","
                                << at.y << "," << at.z << "\n" << std::flush;
            }
            break;
        }
        case COMMAND_HAS_PICKUP_BEEN_COLLECTED:
        case COMMAND_REMOVE_PICKUP:
        {
            bool collected = false;
            if (d.op == COMMAND_HAS_PICKUP_BEEN_COLLECTED)
            {
                collected = m_Pickups.Contains(h) &&
                            m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_PICKUP_BEEN_COLLECTED, h);
                test(collected);
                if (!collected || m_StreetPickups.contains(h))
                    break;
            }
            else if (m_Pickups.Contains(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_PICKUP, h);
            m_Pickups.Remove(h);
            m_StreetPickups.erase(h);
            if (m_SavePickups.erase(h))
                m_Scripts.m_Log << "SAVE pickup event=" << (collected ? "collected" : "removed") << " id=" << h
                                << "\n" << std::flush;
            break;
        }
        case COMMAND_ACTIVATE_SAVE_MENU:
            m_bSavePending = true;
            m_Scripts.m_Log << "SAVE activate " << Describe(t, d) << "\n" << std::flush;
            break;
        case COMMAND_HAS_SAVE_GAME_FINISHED:
            test(!m_bSavePending);
            break;
        case COMMAND_GET_CHAR_WEAPON_IN_SLOT:
        {
            if (!IsPedValid(h) || I(1) < 1 || I(1) > 13)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_WEAPON_IN_SLOT, h, I(1), tScriptOutput{0},
                                          tScriptOutput{1}, tScriptOutput{2});
            int id = m_ScriptEngine.GetResult(), mid = m_ScriptEngine.GetResult(2), source = 0;
            if (id)
                for (auto& [key, m] : m_ModelInfo.m_Models)
                    if (m == mid && key > 0)
                    {
                        source = key;
                        break;
                    }
            int weapon = id ? CWeapon::ToScript(id, mid) : 0;
            if (weapon < 0)
                return false;
            a[2].Set(weapon);
            a[3].Set(id ? m_ScriptEngine.GetResult(1) : 0);
            a[4].Set(source);
            break;
        }
        case COMMAND_FREEZE_CHAR_POSITION:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CHAR_POSITION, h, I(1));
            break;
        case COMMAND_GET_CHAR_ARMOUR:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, h, tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_ADD_ARMOUR_TO_CHAR:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_ARMOUR_TO_CHAR, h, I(1));
            break;
        case COMMAND_REGISTER_MISSION_GIVEN:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REGISTER_MISSION_GIVEN);
            break;
        case COMMAND_FREEZE_TIME:
            m_bFreezeClock = h != 0;
            break;
        case COMMAND_SET_EXTRA_COLOURS:
            if (h < 0 || h >= 24)
                return false;
            m_Weather.Palette(h, I(1) != 0);
            break;
        case COMMAND_CLEAR_EXTRA_COLOURS:
            m_Weather.Palette(-1, h != 0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_EXTRA_COLOURS, h);
            break;
        case COMMAND_SET_OBJECT_VELOCITY:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_VELOCITY, h, F(1), F(2), F(3));
            break;
        case COMMAND_SET_OBJECT_COLLISION:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COLLISION, h, I(1));
            break;
        case COMMAND_CLEAR_AREA:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_AREA, F(0), F(1), F(2), F(3), I(4));
            break;
        case COMMAND_REMOVE_ALL_CHAR_WEAPONS:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ALL_CHAR_WEAPONS, h);
            break;
        case COMMAND_HAS_CHAR_GOT_WEAPON:
        {
            if (!IsPedValid(h))
                return false;
            int w = CWeapon::Resolve(m_ScriptEngine, I(1));
            if (w < 0)
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_GOT_WEAPON, h, w));
            break;
        }
        case COMMAND_GET_HASH_KEY:
            // SLUS-21590 0x21B7A0 receives the hash already compiled into SCM.
            a.at(1).Set(h);
            break;
        case COMMAND_GET_EMPIRE_FROM_BUILDING:
        case COMMAND_UNKNOWN_EMPIRE_COMMAND_6726:
        case COMMAND_UNKNOWN_EMPIRE_COMMAND_8382:
        case COMMAND_UNKNOWN_EMPIRE_COMMAND_9726:
        case COMMAND_UNKNOWN_EMPIRE_COMMAND_83F8:
            return m_Buildings.ProcessCommand(d, m_States);
        case COMMAND_UNKNOWN_ENABLE_BUILDING_SWAP_FOR_MODEL:
            return SetSwap(u32(h), I(1));
        case COMMAND_UNKNOWN_COMMAND_7395:
        case COMMAND_UNKNOWN_GET_COORDS_COMMAND_8316:
        {
            const auto state = m_States.find(u32(h));
            auto it = state == m_States.end() ? m_Rooms.end() : m_Rooms.find(*state);
            if (it == m_Rooms.end())
            {
                // The original building query (0x23D1F0) returns zero bounds on
                // a miss, including the unset transient key after a save load.
                a[1].Set(SCRIPT_VAR::FromFloat(0.f));
                if (d.op == COMMAND_UNKNOWN_GET_COORDS_COMMAND_8316)
                {
                    a[2].Set(SCRIPT_VAR::FromFloat(0.f));
                    a[3].Set(SCRIPT_VAR::FromFloat(0.f));
                }
                break;
            }
            const auto& room = it->second;
            if (d.op == COMMAND_UNKNOWN_COMMAND_7395)
                a[1].Set(SCRIPT_VAR::FromFloat(room.radius));
            else
            {
                a[1].Set(SCRIPT_VAR::FromFloat(room.center.x));
                a[2].Set(SCRIPT_VAR::FromFloat(room.center.y));
                a[3].Set(SCRIPT_VAR::FromFloat(room.center.z));
            }
            break;
        }
        case COMMAND_GET_GROUND_Z_FOR_3D_COORD:
        {
            bool hit = false;
            u8* surface = nullptr;
            float z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(F(0), F(1), F(2) + 1.f, &hit, &surface);
            if (!hit)
                return false;
            a[3].Set(SCRIPT_VAR::FromFloat(z));
            break;
        }
        case COMMAND_GET_GAME_TIMER:
            a[0].Set((i32)m_Scripts.m_VM.m_nClock);
            break;
        case COMMAND_GET_PAD_STATE:
        {
            if (h == 0)
            {
                a[1].Set(int(*reinterpret_cast<const int16_t*>(sa::addr::PadState + 0x1c) != 0));
                break;
            }
            // 0377 uses VCS action ids, distinct from the physical buttons of 007F.
            if (h == 38 || h == 39 || h == 42 || h == 43)
            {
                auto pad = reinterpret_cast<const int16_t*>(sa::addr::PadState);
                if (h == 42 || h == 43)
                    a[1].Set(int(pad[h == 42 ? 16 : 17] != 0));
                else
                {
                    // SLUS 0x286C08/48 combines stick and D-pad press edges.
                    auto down = [h](const int16_t* state)
                    {
                        return h == 38 ? state[10] != 0 || state[0] < -15 :
                                         state[11] != 0 || state[0] > 15;
                    };
                    a[1].Set(int(down(pad) && !down(pad + 24)));
                }
                break;
            }
            if (h != 44)
                return false;
            // Expose pad edges, including a release between successive skip requests.
            m_bPadRead = true;
            a[1].Set(m_bPadPressed ? 255 : 0);
            if (m_bPadPressed && m_bSkipPending)
            {
                m_bSkipPending = false;
                m_Scripts.m_Log << "SKIP pad44 " << Describe(t, d) << "\n" << std::flush;
            }
            break;
        }
        case COMMAND_REQUEST_MODEL_NAME:
        {
            int source = m_ModelInfo.FindModel(a[0].val.str);
            int model = source >= 0 ? m_ModelInfo.GetModelId(source) : -1;
            if (model < 0 || !a[1].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            a[1].Set(source);
            m_Scripts.m_Log << "MODEL name=" << a[0].val.str << " vcs=" << source << " sa=" << model << "\n"
                            << std::flush;
            break;
        }
        case COMMAND_REQUEST_MODEL:
        case COMMAND_HAS_MODEL_LOADED:
        case COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED:
        {
            int id = m_ModelInfo.GetModelId(h);
            if (id < 0)
                return false;
            if (d.op == COMMAND_HAS_MODEL_LOADED)
                test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id));
            else if (d.op == COMMAND_REQUEST_MODEL)
            {
                m_Scripts.m_Log << "MODEL request " << h << " => " << id << "\n" << std::flush;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, id);
            }
            else if (id != 9)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, id);
            break;
        }
        case COMMAND_SET_CHAR_AMMO:
        case COMMAND_GET_AMMO_IN_CHAR_WEAPON:
        case COMMAND_SET_CURRENT_CHAR_WEAPON:
        case COMMAND_GIVE_WEAPON_TO_CHAR:
        {
            if (!IsPedValid(h))
                return false;
            if (d.op == COMMAND_GIVE_WEAPON_TO_CHAR && !I(1))
                break;
            int w = CWeapon::Resolve(m_ScriptEngine, I(1));
            if (w < 0)
                return false;
            if (d.op == COMMAND_GET_AMMO_IN_CHAR_WEAPON)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, h, w, tScriptOutput{0});
                a[2].Set(m_ScriptEngine.GetResult());
            }
            else if (d.op == COMMAND_SET_CHAR_AMMO)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AMMO, h, w, I(2));
            else if (d.op == COMMAND_SET_CURRENT_CHAR_WEAPON)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, h, w);
            else
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, h, w, std::min(9999, I(2)));
                CWeapon::ApplyModel(h, I(1));
            }
            break;
        }
        case COMMAND_STORE_CAR_CHAR_IS_IN:
        case COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE:
        {
            if (!IsPedValid(h) || !a[1].ptr)
                return false;
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h))
            {
                a[1].Set(-1);
                break;
            }
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_STORE_CAR_CHAR_IS_IN
                                              ? sa::COMMAND_STORE_CAR_CHAR_IS_IN
                                              : sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE,
                                          h, tScriptOutput{0});
            // Parked vehicles created by SA do not pass through CREATE_CAR.
            // Retain the pool reference without transferring an existing owner.
            const int car = m_ScriptEngine.GetResult();
            if (car >= 0 && !m_Vehicles.m_Cars.Contains(car) &&
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car))
                m_Vehicles.m_Cars.Register(car, d.op == COMMAND_STORE_CAR_CHAR_IS_IN && t.m_bMissionScoped
                                                   ? t.m_nOwnerId : 0);
            a[1].Set(car);
            break;
        }
        case COMMAND_GET_DISTANCE_BETWEEN_COORDS_2D:
            a[4].Set(SCRIPT_VAR::FromFloat(std::hypot(F(0) - F(2), F(1) - F(3))));
            break;
        case COMMAND_IS_CHAR_ON_ANY_BIKE:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_ANY_BIKE, h));
            break;
        case COMMAND_IS_PLAYER_CONTROL_ON:
            if (h != m_Player.m_nActor)
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, m_Player.m_nPlayer));
            break;
        case COMMAND_IS_CHAR_IN_CONTROL:
        {
            // SLUS-21590 0x4178C8 resolves a ped handle, including mission NPCs.
            auto actor = IsPedValid(h) ? reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            test(actor && reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::IsPedInControl)(actor));
            break;
        }
        case COMMAND_IS_CHAR_IN_WATER:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_WATER, h));
            break;
        case COMMAND_GET_CHAR_HEADING:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, h, tScriptOutput{0});
            a[1].Set(SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case COMMAND_STORE_WANTED_LEVEL:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, m_Player.m_nPlayer, tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_ALTER_WANTED_LEVEL_NO_DROP:
        case COMMAND_ALTER_WANTED_LEVEL:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_ALTER_WANTED_LEVEL ? sa::COMMAND_ALTER_WANTED_LEVEL :
                                                                             sa::COMMAND_ALTER_WANTED_LEVEL_NO_DROP,
                                          m_Player.m_nPlayer, I(1));
            break;
        case COMMAND_SET_WANTED_MULTIPLIER:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_WANTED_MULTIPLIER, F(0));
            break;
        case COMMAND_LOAD_ALL_MODELS_NOW:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            break;
        case COMMAND_GET_CAR_COORDINATES:
        {
            if (!IsVehicleValid(h))
                return false;
            auto v = GetPosition(h, true);
            a[1].Set(SCRIPT_VAR::FromFloat(v.x));
            a[2].Set(SCRIPT_VAR::FromFloat(v.y));
            a[3].Set(SCRIPT_VAR::FromFloat(v.z));
            break;
        }
        case COMMAND_GET_OBJECT_COORDINATES:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, h, tScriptOutput{0},
                                          tScriptOutput{1}, tScriptOutput{2});
            for (int i = 0; i < 3; i++)
                a[i + 1].Set(SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
            break;
        case COMMAND_SET_OBJECT_COORDINATES:
            if (!IsObjectValid(h))
                return false;
            if (HasExplicitHeight(xyz(1)))
                PlaceDeep(NativeEntity::Object, h, xyz(1));
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COORDINATES, h, F(1), F(2), F(3));
            break;
        case COMMAND_SET_CHAR_COORDINATES_NO_OFFSET:
            if (!IsPedValid(h))
                return false;
            if (HasExplicitHeight(xyz(1)))
                PlaceDeep(NativeEntity::Ped, h, xyz(1), false);
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, h, F(1), F(2), F(3));
            break;
        case COMMAND_SET_CAR_COORDINATES:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Routes[h].here = ResolveScriptGround(xyz(1));
            PlaceVehicle(h, m_Vehicles.m_Routes[h].here);
            break;
        case COMMAND_GET_CHAR_COORDINATES:
        {
            if (!IsPedValid(h))
                return false;
            auto p = GetPosition(h);
            a[1].Set(SCRIPT_VAR::FromFloat(p.x));
            a[2].Set(SCRIPT_VAR::FromFloat(p.y));
            a[3].Set(SCRIPT_VAR::FromFloat(p.z));
            break;
        }
        case COMMAND_DOES_CHAR_EXIST:
            test(IsPedValid(h));
            break;
        case COMMAND_DOES_VEHICLE_EXIST:
            test(IsVehicleValid(h));
            break;
        case COMMAND_IS_CHAR_DEAD:
            test(!IsPedValid(h) || m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, h));
            break;
        case COMMAND_IS_CHAR_STILL_ALIVE:
            test(IsPedValid(h) && !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, h));
            break;
        case COMMAND_IS_CHAR_IN_CAR:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, h, I(1)));
            break;
        case COMMAND_IS_CHAR_IN_ANY_CAR:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h));
            break;
        case COMMAND_SET_CAMERA_BEHIND_PLAYER:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            break;
        case COMMAND_IS_CAR_STILL_ALIVE:
            test(IsVehicleValid(h) && !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h));
            break;
        case COMMAND_SET_CHAR_HEADING:
            if (IsPedValid(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, F(1));
            else
                return false;
            break;
        case COMMAND_SET_CHAR_COORDINATES:
        case COMMAND_WARP_CHAR_FROM_CAR_TO_COORD:
            if (!IsPedValid(h))
                return false;
            if (h == m_Player.m_nActor)
            {
                CVector at{F(1), F(2), F(3)};
                if (int area = GetActiveArea(at); area != m_nArea)
                    SelectArea(area, at);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COLLISION, h, 1);
                // SLUS-21590 0x412B54 and 0x416AD8 use the same ground sentinels.
                // Stream before resolving either placement or a vehicle exit.
                at = ResolveScriptGround(at);
                Ground(at, "destination");
                PlacePed(h, at, d.op == COMMAND_WARP_CHAR_FROM_CAR_TO_COORD);
                const auto placed = GetPosition(m_Player.m_nActor);
                m_EntryExitMgr.OnScriptPlacement(placed);
                Ground(placed, "placed");
            }
            else
            {
                PlacePed(h, ResolveScriptGround(xyz(1)), d.op == COMMAND_WARP_CHAR_FROM_CAR_TO_COORD);
            }
            break;
        case COMMAND_SET_CHAR_VISIBLE:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, h, I(1));
            break;
        case COMMAND_SET_EVERYONE_IGNORE_PLAYER:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_EVERYONE_IGNORE_PLAYER, m_Player.m_nPlayer, I(1));
            break;
        case COMMAND_SET_POLICE_IGNORE_PLAYER:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_POLICE_IGNORE_PLAYER, m_Player.m_nPlayer, I(1));
            break;
        case COMMAND_SET_CHAR_HEALTH:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, h, I(1));
            break;
        case COMMAND_SET_CAR_DENSITY_MULTIPLIER:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_DENSITY_MULTIPLIER, F(0));
            break;
        case COMMAND_SET_PED_DENSITY_MULTIPLIER:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PED_DENSITY_MULTIPLIER, F(0));
            break;
        case COMMAND_SET_TIME_OF_DAY:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, h, I(1));
            break;
        case COMMAND_SWITCH_WIDESCREEN:
            m_bHudHidden = h;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_WIDESCREEN, h);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, !h);
            UpdateRadar();
            break;
        case COMMAND_DISPLAY_RADAR:
            m_bRadarHidden = !h;
            UpdateRadar();
            break;
        case COMMAND_SET_RADAR_DISPLAY_MODE:
            // Interior mode (1) and shop menu mode (2) both suppress the SA map.
            if (h < 0 || h > 2)
                return false;
            m_bInteriorRadarHidden = h != 0;
            UpdateRadar();
            break;
        case COMMAND_RESTORE_CAMERA:
        case COMMAND_RESTORE_CAMERA_JUMPCUT:
            m_Camera.m_nDuration = 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            break;
        default:
            return m_Zones.ProcessCommand(*this, t, d) || ProcessExtendedCommands(t, d);
        }
        return true;
    }
} // namespace vcs

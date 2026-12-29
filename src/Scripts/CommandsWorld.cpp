#include "Platform/SA/Addresses.h"
#include "Game/VCS/ScriptCommands.h"
#include "Platform/SA/FxSystem.h"
#include "World/World.h"
#include "Renderer/Coronas.h"
#include "Core/FileMgr.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    static int CreateInteriorPickup(CVector at, int model, u8 type, int quantity)
    {
        // The SA opcode handlers treat Z <= -100 as an outdoor ground query.
        // Use their native allocator with the original explicit indoor height.
        using Generate = int(__cdecl*)(CVector, unsigned, u8, unsigned, unsigned, bool, const char*);
        return reinterpret_cast<Generate>(sa::addr::GenerateNewPickup)(at, model, type, quantity, 0, false, nullptr);
    }

    bool CWorld::ProcessWorldCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };
        auto pickupAt = [&](int i)
        {
            // SLUS 0x2D7BA4, 0x2D7DC8 and 0x2D7F14 add half a unit only to ground queries.
            auto at = xyz(i);
            if (at.z == -100.f || at.z <= -250.f)
            {
                at = ResolveScriptGround(at);
                at.z += .5f;
            }
            return at;
        };

        switch (d.op)
        {
        case COMMAND_DRAW_CORONA_WITH_EXPLOSION:
        case COMMAND_ADD_PED_STATIC_SHADOW:
        {
            // SLUS-21590 0x21BC50 traces a 130-unit ray against buildings.
            const auto start = xyz(0);
            const auto delta = xyz(3) - start;
            const auto length = delta.GetLength();
            const bool light = d.op == COMMAND_DRAW_CORONA_WITH_EXPLOSION;
            if (!std::isfinite(length) || (!light && I(8) != 0))
                return false;
            if (!light && length <= .0001f)
                break;
            struct tHit
            {
                CVector pos;
                u8 rest[32];
            } hit{};
            void* building = nullptr;
            auto trace = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, tHit*, void**,
                bool, bool, bool, bool, bool, bool, bool, bool)>(sa::addr::ProcessLineOfSight);
            if (light)
            {
                // SLUS 0x21B3C0 uses the explosion *texture* for an additive
                // projected light. Neither the ray nor the corona causes damage.
                const auto flags = I(12);
                const float radius = F(11) * 2.f;
                if (!std::isfinite(radius) || !std::isfinite(F(10)))
                    return false;
                const auto r = u8(I(6)), g = u8(I(7)), b = u8(I(8)), alpha = u8(I(9));
                CVector at = start;
                if (!(flags & 2) && length > .0001f &&
                    trace(start, start + delta * (130.f / length), &hit, &building, true, false, false, false,
                          false, false, false, false))
                {
                    if (!m_pExplosionShadow)
                        return false;
                    at = hit.pos;
                    at.z = std::min(start.z, at.z + radius);
                    // Submit for this frame so no static cache outlives vcparticle.txd.
                    using Store = void(__cdecl*)(u8, void*, const CVector&, float, float, float, float,
                                                int16_t, u8, u8, u8, float, bool, float, void*, bool);
                    reinterpret_cast<Store>(sa::addr::StoreShadow)(2, m_pExplosionShadow, at, radius, 0.f,
                        0.f, -radius, alpha, r, g, b, 12.f, false, 1.f, nullptr, true);
                }
                using Point = void(__cdecl*)(u8, CVector, CVector, float, float, float, float, u8, bool, void*);
                reinterpret_cast<Point>(sa::addr::AddPointLight)(1, at, {0.f, 0.f, -1.f}, radius,
                    r / 255.f, g / 255.f, b / 255.f, 1, true, nullptr);
                if (!(flags & 1))
                {
                    const u32 key = d.next + u32(int(F(3)) + int(F(4)) + int(F(5)) + int(F(11)));
                    return CCoronas::RegisterScriptLight(key, start, F(10) * 3.f, m_apCoronaTextures[0],
                                                        0, r, g, b, alpha, 50.f);
                }
                break;
            }
            auto* texture = *reinterpret_cast<void**>(sa::addr::ShadowPedTexture);
            if (!texture || !trace(start, start + delta * (130.f / length), &hit, &building,
                                   true, false, false, false, false, false, false, false))
                break;
            const float size = 2.f * F(7);
            hit.pos.z = std::min(start.z, hit.pos.z + size);
            using Project = bool(__cdecl*)(u32, u8, void*, const CVector&, float, float, float, float,
                                            int16_t, u8, u8, u8, float, float, float, bool, float);
            const u32 key = d.next + u32(int(F(3)) + int(F(4)) + int(F(5)) + int(F(7)));
            reinterpret_cast<Project>(sa::addr::StoreStaticShadow)(key, 1, texture, hit.pos, size, 0.f, 0.f,
                -size, int16_t(I(6)), 0, 0, 0, 12.f, 1.f, 120.f, false, 0.f);
            break;
        }
        case COMMAND_CREATE_FLYING_PROJECTILE_SHOT_BY_CAR:
        case COMMAND_CREATE_FLYING_PROJECTILE_SHOT_BY_CHAR:
        {
            // SLUS 0x3114D8 and 0x311820 resolve the source from different pools.
            constexpr int vcsRocket = 18;
            const bool byPed = d.op == COMMAND_CREATE_FLYING_PROJECTILE_SHOT_BY_CHAR;
            if (h != vcsRocket || I(9) != 0 || !a.at(10).ptr ||
                !(byPed ? IsPedValid(I(8)) : IsVehicleValid(I(8))) || (byPed && !std::isfinite(F(7))))
                return false;
            const auto from = ResolveScriptGround(xyz(1));
            const auto to = ResolveScriptGround(xyz(4));
            const int slot = CWeapon::FireRocket(I(8), byPed, F(7), from, to);
            if (slot < 0)
                return false;
            a[10].Set(slot);
            break;
        }
        case COMMAND_UNKNOWN_WORLD_BULLET_COMMAND_7281:
            // SLUS-21590 0x21BF10 stores a byte consumed by CBulletInfo at
            // 0x3C1D98. On a building hit, weapon 30/31 loses its live flag.
            m_bStopRifleBulletsAtBuildings = static_cast<u8>(h) != 0;
            m_nBulletRuleOwner = m_bStopRifleBulletsAtBuildings ? t.m_nOwnerId : 0;
            break;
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
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, car, sa::tScriptOutput{0});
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
            a[3].Set(scm::SCRIPT_VAR::FromFloat(screen.x * 384.f / width));
            a[4].Set(scm::SCRIPT_VAR::FromFloat(screen.y * 272.f / height));
            break;
        }
        case COMMAND_SET_DRUNK_INPUT_DELAY:
        {
            // SLUS 0x2D3C50 selects pad zero using the player ped. SA 0x53F910
            // stores an index into a ten-sample steering history, not a time.
            if (!m_Player.m_bSpawned || h != m_Player.m_nActor || unsigned(I(1)) >= sa::addr::SteeringHistorySize)
                return false;
            auto& delay = *reinterpret_cast<int*>(sa::addr::PadState + sa::addr::DrunkDrivingBufferUsed);
            if (m_nPreviousSteeringDelay < 0)
                m_nPreviousSteeringDelay = delay;
            m_nSteeringDelayOwner = t.m_nOwnerId;
            delay = I(1);
            break;
        }
        case COMMAND_IS_BUTTON_PRESSED:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_BUTTON_PRESSED, h, I(1)));
            break;
        case COMMAND_POINT_CAMERA_AT_PLAYER:
            if (!(IsPedValid(h)))
                return false;
            m_Camera.CancelPan();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CHAR, h, I(1), I(2));
            break;
        case COMMAND_POINT_CAMERA_AT_CAR:
            if (!(IsVehicleValid(h)))
                return false;
            m_Camera.CancelPan();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CAR, h, I(1), I(2));
            break;
        case COMMAND_GET_CLOSEST_STRAIGHT_ROAD:
        case COMMAND_GET_CLOSEST_WATER_NODE:
        case COMMAND_GET_CLOSEST_CAR_NODE:
        case COMMAND_GET_CLOSEST_CAR_NODE_WITH_HEADING:
        case COMMAND_GET_CLOSEST_CHAR_NODE:
        case COMMAND_GET_NTH_CLOSEST_CHAR_NODE:
        case COMMAND_GET_NTH_CLOSEST_CAR_NODE:
        {
            const bool pair = d.op == COMMAND_GET_CLOSEST_STRAIGHT_ROAD;
            const bool pedestrian = d.op == COMMAND_GET_CLOSEST_CHAR_NODE || d.op == COMMAND_GET_NTH_CLOSEST_CHAR_NODE;
            const bool nth = d.op == COMMAND_GET_NTH_CLOSEST_CHAR_NODE || d.op == COMMAND_GET_NTH_CLOSEST_CAR_NODE;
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
                a[n].Set(scm::SCRIPT_VAR::FromFloat(p.x));
                a[n + 1].Set(scm::SCRIPT_VAR::FromFloat(p.y));
                a[n + 2].Set(scm::SCRIPT_VAR::FromFloat(p.z));
            };
            if (d.op == COMMAND_GET_CLOSEST_WATER_NODE)
            {
                setPoint(output, m_PathFind.FindWaterNode(point));
                break;
            }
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
                a.back().Set(scm::SCRIPT_VAR::FromFloat(road.heading));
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
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_POSITION_OF_ANALOGUE_STICKS, h, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2}, sa::tScriptOutput{3});
            a[1].Set(m_ScriptEngine.GetResult(0));
            a[2].Set(m_ScriptEngine.GetResult(1));
            a[3].Set(m_ScriptEngine.GetResult(2));
            a[4].Set(m_ScriptEngine.GetResult(3));
            break;
        case COMMAND_GET_ANGLE_BETWEEN_2D_VECTORS:
            if (!(a[4].ptr))
                return false;
            a[4].Set(scm::SCRIPT_VAR::FromFloat(CVector{F(0), F(1)}.GetAngleBetweenPoints2D({F(2), F(3)})));
            break;
        case COMMAND_GET_DOT_PRODUCT_OF_2D_VECTORS:
            a.at(4).Set(scm::SCRIPT_VAR::FromFloat(F(0) * F(2) + F(1) * F(3)));
            break;
        case COMMAND_GET_DOT_PRODUCT_OF_3D_VECTORS:
            a.at(6).Set(scm::SCRIPT_VAR::FromFloat(F(0) * F(3) + F(1) * F(4) + F(2) * F(5)));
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
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, h, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_IS_MODEL_AVAILABLE:
            test(m_ModelInfo.GetModelId(h) >= 0);
            break;
        case COMMAND_GET_DISTANCE_BETWEEN_COORDS_3D:
            a[6].Set(scm::SCRIPT_VAR::FromFloat((xyz(0) - xyz(3)).GetLength()));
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
        case COMMAND_IS_EXPLOSION_IN_AREA:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_EXPLOSION_IN_AREA, h,
                                               std::min(F(1), F(4)), std::min(F(2), F(5)), std::min(F(3), F(6)),
                                               std::max(F(1), F(4)), std::max(F(2), F(5)), std::max(F(3), F(6))));
            break;
        case COMMAND_GET_CAR_COLOUR_SET:
            if (!IsVehicleValid(h))
                return false;
            // 003D8748 returns a signed variation index. Unassigned custom colours have no variation.
            a[1].Set(m_Vehicles.m_Routes[h].colourSet);
            break;
        case COMMAND_GET_NUMBER_OF_CHAR_COLOUR_SETS_2:
        {
            if (a.size() != 2 || !a[1].ptr || !IsPedValid(h))
                return false;
            // SLUS 41D900 reads the ped model's variation count at +0x47.
            // The US installer reserves one all-white row for zero sets.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, h, sa::tScriptOutput{0});
            const int model = m_ScriptEngine.GetResult();
            const auto& palette = m_ModelInfo.m_Colours;
            const auto first = palette.lower_bound({model, 0}), last = palette.lower_bound({model + 1, 0});
            if (first == last)
                return false;
            const int count = int(std::distance(first, last));
            const bool fallback = count == 1 &&
                std::ranges::all_of(first->second, [](u32 value) { return value == 0xffffff; });
            a[1].Set(fallback ? 0 : count);
            break;
        }
        case COMMAND_GET_CHAR_COLOUR_SET:
            if (!IsPedValid(h))
                return false;
            a[1].Set(int(m_Peds.m_State[h].colourSet));
            break;
        case COMMAND_CHANGE_CAR_COLOUR_SET:
        case COMMAND_CHANGE_CAR_SCRIPT_COLOUR_SET:
        case COMMAND_CHANGE_CHAR_COLOUR_SET:
        {
            const bool car = d.op != COMMAND_CHANGE_CHAR_COLOUR_SET;
            if (car ? !IsVehicleValid(h) : !IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(car ? sa::COMMAND_GET_CAR_MODEL : sa::COMMAND_GET_CHAR_MODEL, h, sa::tScriptOutput{0});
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
                m_Vehicles.m_Routes[h].colourSet = colours->first.second;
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
            constexpr int Smoke = 9, Spark = 10, SparkSmall = 11, WaterSplash = 14;
            const bool single = d.op == COMMAND_CREATE_SINGLE_PARTICLE;
            const bool fire = single && h == 13;
            const bool smoke = single && h == 58;
            // Moving effects use a separate table. SLUS-21590 0x4AD450
            // maps 8 to CAR_SPLASH (44) and 18 to FLAME (13).
            const bool splash = d.op == COMMAND_ADD_MOVING_PARTICLE_EFFECT && h == 8;
            const bool flame = d.op == COMMAND_ADD_MOVING_PARTICLE_EFFECT && h == 18;
            const bool moving = splash || flame;
            // US GAME.DTZ 0x3B3660, stride 132. Read the script size
            // override in world units. Zero selects the preset radius (+28).
            struct tPreset
            {
                int id, slot;
                float radius;
                u8 r, g, b;
            };
            constexpr tPreset presets[] = {
                {0, Spark, .005f, 255, 128, 64},        // SPARK
                {1, SparkSmall, .005f, 255, 255, 128},  // SPARK_SMALL
                {19, Smoke, .01f, 100, 100, 100},       // CIGARETTE_SMOKE
                {20, Smoke, .15f, 32, 32, 32},          // SMOKE
                {23, Smoke, .5f, 100, 100, 110},        // TEARGAS
                {24, Smoke, .15f, 152, 230, 244},       // GARAGEPAINT_SPRAY
                {28, Smoke, .5f, 64, 64, 64},           // STEAM
                {54, SparkSmall, .01f, 255, 255, 128},  // HELI_ATTACK
                {78, WaterSplash, 1.f, 230, 230, 255},  // HELI_WATER_DROP
            };
            const tPreset* preset = nullptr;
            if (single)
                for (const auto& entry : presets)
                    if (entry.id == h)
                        preset = &entry;
            if (single && h == 80) // AUDIENCE_FLASH
            {
                const auto at = xyz(1);
                if (!std::isfinite(at.GetLength()) || !std::isfinite(F(7)))
                    return false;
                const u32 key = d.next ^ std::bit_cast<u32>(at.x) ^ std::rotl(std::bit_cast<u32>(at.y), 13);
                return CCoronas::RegisterScriptLight(key, at, F(7) == 0.f ? .5f : F(7), m_apCoronaTextures[0],
                                                    0, 240, 240, 255, 255, 100.f);
            }
            if (!fire && !smoke && !moving && !preset)
                return false;
            const int slot = preset ? preset->slot : splash ? WaterSplash : smoke ? Smoke : SparkSmall;
            auto system = reinterpret_cast<void**>(sa::addr::FxSystems)[slot];
            if (!system)
                return false;
            auto at = xyz(1), velocity = xyz(4);
            if (!std::isfinite(at.GetLength()) || !std::isfinite(velocity.GetLength()) || !std::isfinite(F(7)))
                return false;
            const float radius = preset ? preset->radius : smoke ? .05f : .8f;
            const float size = !moving && F(7) == 0.f ? radius : std::clamp(F(7), .001f, 20.f);
            struct tMultiplier { float r, g, b, a, size, rotation, life; };
            tMultiplier mult = smoke ? tMultiplier{.17f, .15f, .14f, .84f, size, 1.f, 1.f} :
                                       tMultiplier{1.f, .49f, .08f, 1.f, size, 1.f, .65f};
            if (preset)
            {
                mult = {preset->r / 255.f, preset->g / 255.f, preset->b / 255.f, 1.f, size, 1.f, 1.f};
                velocity = velocity * 30.f; // PS2 displacement per tick to SA units per second.
            }
            // SLUS 0x11D0A0 only overrides RGB for emitter 17. The last
            // operand of 0231 is an emitter lifetime in ms, not an alpha.
            if (splash)
                mult = {1.f, 1.f, 1.f, 1.f, size, 1.f, 1.f};
            using Emit = void(__thiscall*)(void*, const CVector&, const CVector&, float, const tMultiplier&,
                                           float, float, float, bool);
            reinterpret_cast<Emit>(sa::addr::AddParticle)(system, at, velocity, 0.f, mult, -1.f, 1.2f, .6f, false);
            break;
        }
        case COMMAND_SAVE_INT_TO_DEBUG_FILE:
            m_Scripts.m_Log << "SCM debug int=" << h << "\n";
            break;
        case COMMAND_DISPLAY_FLOAT_VALUE:
        case COMMAND_DISPLAY_3_FLOAT_VALUES:
            m_Scripts.m_Log << "SCM debug " << Describe(t, d) << "\n";
            break;
        case COMMAND_DISPLAY_ONSCREEN_TIMER_WITH_STRING:
        case COMMAND_CLEAR_ONSCREEN_TIMER:
        {
            const auto& vars = m_Scripts.m_VM.m_aScriptSpace;
            if (unsigned(a[0].index) >= vars.size() || a[0].ptr != &vars[a[0].index])
                return false;
            if (d.op == COMMAND_CLEAR_ONSCREEN_TIMER)
            {
                if (m_OnscreenTimer.index == a[0].index)
                    m_OnscreenTimer = {};
                break;
            }
            const auto& messages = m_CutsceneMgr.m_Messages;
            auto label = messages.find(a[2].val.str);
            if (label == messages.end())
                return false;
            // SLUS-21590 0x3DF6C0 normalizes nonzero to countdown.
            // 0x3963A4 adds the time step only when that flag is clear.
            m_OnscreenTimer = {a[0].index, I(1) != 0, t.m_nOwnerId, label->second};
            break;
        }
        case COMMAND_DISPLAY_ONSCREEN_COUNTER_WITH_TWO_NUMBERS_PLACE:
        {
            const auto& vars = m_Scripts.m_VM.m_aScriptSpace;
            for (int i : {0, 1})
                if (unsigned(a[i].index) >= vars.size() || a[i].ptr != &vars[a[i].index])
                    return false;
            const int slot = I(3);
            const auto& messages = m_CutsceneMgr.m_Messages;
            auto place = messages.find(a[4].val.str), label = messages.find(a[5].val.str);
            if (unsigned(slot) >= 4 || place == messages.end() || label == messages.end())
                return false;
            std::erase_if(m_Counters, [slot](const auto& entry) { return entry.second.slot == slot; });
            auto& counter = m_Counters[a[0].index] = m_CounterStyle;
            counter.owner = t.m_nOwnerId;
            counter.type = I(2);
            counter.slot = slot;
            counter.maximumIndex = a[1].index;
            counter.text = place->second + " " + label->second;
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
            counter.owner = t.m_nOwnerId;
            counter.text = label->second;
            break;
        }
        case COMMAND_UNKNOWN_COMMAND_1382:
        {
            // SLUS 0x11D540 writes one standalone scalar at 0x489EC4. The US
            // executable has no direct reader. Keep the value available for
            // inspection and isolate it from CTimer, ped and car densities.
            m_fScriptScale0556 = h ? .1f : 1.f;
            m_nScriptScaleOwner = h ? t.m_nOwnerId : 0;
            m_Scripts.m_Log << "SCM scale 0556=" << m_fScriptScale0556 << " owner=" << m_nScriptScaleOwner << "\n";
            break;
        }
        case COMMAND_SWITCH_SECURITY_CAMERA:
        {
            // SLUS 0x4056D0 switches the pre-HUD pass at 0x21F3BC.
            if (!h)
                RestoreSecurityCamera();
            else
            {
                auto& active = *reinterpret_cast<bool*>(sa::addr::CCTV);
                if (m_nPreviousCCTV < 0)
                    m_nPreviousCCTV = int(active);
                m_nCCTVOwner = t.m_nOwnerId;
                m_bSecurityCamera = true;
                active = false;
            }
            break;
        }
        case COMMAND_SET_TEXT_BACKGROUND:
            m_TextStyle.background = h != 0;
            break;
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
        case COMMAND_DISPLAY_TEXT_WITHOUT_HIGHLIGHTING:
        case COMMAND_DISPLAY_TEXT_WITH_NUMBER:
        case COMMAND_DISPLAY_TEXT_WITH_2_NUMBERS:
        {
            const auto& labels = d.op == COMMAND_DISPLAY_TEXT_WITHOUT_HIGHLIGHTING
                                     ? m_CutsceneMgr.m_GameText : m_CutsceneMgr.m_Messages;
            const auto it = labels.find(a[2].val.str);
            if (it == labels.end() || m_DisplayText.size() >= 96)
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
        case COMMAND_DISABLE_SPLASH_SCREEN_WHEN_MOVING_BETWEEN_LEVELS:
            m_nDisableSplashOwner = h ? t.m_nOwnerId : 0;
            break;
        case COMMAND_DELETE_PERMANENT_CORONA:
            m_Markers.DeleteCorona(h);
            break;
        case COMMAND_CREATE_PERMANENT_CORONA:
        case COMMAND_DRAW_CORONA:
        {
            const bool persistent = d.op == COMMAND_CREATE_PERMANENT_CORONA;
            if (a.size() != (persistent ? 10u : 9u) || !(persistent ? a[9].ptr : a[0].ptr) ||
                unsigned(I(4)) >= m_apCoronaTextures.size() || unsigned(I(5)) > 2 || !std::isfinite(F(3)) ||
                !m_apCoronaTextures[I(4)])
                return false;
            auto at = ResolveScriptGround(xyz(0));
            if (persistent)
            {
                a[9].Set(m_Markers.CreateCorona({t.m_nOwnerId, at, F(3), u8(I(4)), u8(I(5)),
                                                u8(I(6)), u8(I(7)), u8(I(8))}));
                break;
            }
            // 405250 keys single-frame lights by the source variable.
            if (F(2) == -100.f || F(2) <= -250.f)
                at.z += .1f;
            return CCoronas::RegisterScriptLight(reinterpret_cast<uintptr_t>(a[0].ptr), at, F(3),
                                                 m_apCoronaTextures[I(4)], u8(I(5)), u8(I(6)), u8(I(7)), u8(I(8)));
        }
        case COMMAND_SWITCH_DOLLAR_PARTICLE:
            if (!m_DollarParticle.SetEnabled(h != 0, m_pDollarRaster))
                return false;
            m_nDollarOwner = h ? t.m_nOwnerId : 0;
            break;
        case COMMAND_UNKNOWN_COMMAND_3842:
            // SLUS 0x11D488 takes an unsigned count, two vectors and spread.
            return m_DollarParticle.Emit(static_cast<u8>(h), xyz(1), xyz(4), F(7));
        case COMMAND_SWITCH_RUBBISH:
            return m_Rubbish.SetVisibility(h != 0);
        case COMMAND_UNKNOWN_PAD_COMMAND_52A7:
            test((*reinterpret_cast<const uint16_t*>(sa::addr::ControlsDisabled) & 0x20) != 0);
            break;
        case COMMAND_IS_THIS_VEHICLE_A_PLANE:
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
            else if (d.op == COMMAND_IS_THIS_VEHICLE_A_PLANE)
                test(type == 4 || type == 8);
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
            test(CFileMgr::HasArgument(" -stories-developer"));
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
                                          sa::COMMAND_GET_CHAR_ARMOUR, h, sa::tScriptOutput{0});
            test(m_ScriptEngine.GetResult() > I(1));
            break;
        case COMMAND_IS_CHAR_ON_FOOT:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_FOOT, h));
            break;
        case COMMAND_IS_CURRENT_CHAR_WEAPON:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, h, sa::tScriptOutput{0});
            test(CWeapon::ToScript(m_ScriptEngine.GetResult(), -1) == I(1));
            break;
        case COMMAND_IS_PLAYER_USING_FIRST_PERSON_CAMERA:
            // SLUS 0x37C568 tests weapon camera modes, independent of zoom.
            if (h != m_Player.m_nActor)
                return false;
            test(reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::Using1stPersonWeaponMode)(
                reinterpret_cast<void*>(sa::addr::TheCamera)));
            break;
        case COMMAND_IS_CHAR_HOLDING_SNIPER:
        {
            if (!IsPedValid(h))
                return false;
            // SLUS 0x2D5D50 requires the scoped camera as well as an active rifle.
            const int index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3)
                return false;
            const auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, h, sa::tScriptOutput{0});
            const int weapon = CWeapon::ToScript(m_ScriptEngine.GetResult(), -1);
            test(mode == 7 && (weapon == 30 || weapon == 31));
            break;
        }
        case COMMAND_IS_LINE_OF_SIGHT_CLEAR:
        {
            // SLUS 0x391C24 calls ProcessLineOfSight with the see-through flag
            // first in SCM. Its predicate is a hit (fraction < 1 at 0x19189C).
            // 8555 applies the script NOT bit to that result exactly once.
            const auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool,
                bool, bool, bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
            test(!clear(xyz(0), xyz(3), I(7), I(8), I(9), I(10), I(11), I(6), false));
            break;
        }
        case COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA:
        {
            int model = I(4) < 0 ? -1 : m_ModelInfo.GetModelId(I(4));
            if ((model < 0 && I(4) >= 0) || !a[5].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA, F(0), F(1), F(2), F(3),
                                          model, sa::tScriptOutput{0});
            int car = m_ScriptEngine.GetResult();
            // The SA pool marks VCS traffic as script-created. Its native
            // random-car query cannot promote those cars to mission ownership.
            if (car <= 0 || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car))
                car = m_Population.FindCar(*this, F(0), F(1), F(2), F(3), model, false, true);
            if (car > 0 && !m_Vehicles.m_Cars.Contains(car))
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
        case COMMAND_SWITCH_PED_ROADS_ON:
        case COMMAND_SWITCH_ROADS_OFF:
        case COMMAND_SWITCH_PED_ROADS_OFF:
            m_PathFind.SwitchRoads({F(0), F(1), F(2)}, {F(3), F(4), F(5)},
                                   d.op == COMMAND_SWITCH_PED_ROADS_ON || d.op == COMMAND_SWITCH_PED_ROADS_OFF,
                                   d.op == COMMAND_SWITCH_ROADS_OFF || d.op == COMMAND_SWITCH_PED_ROADS_OFF);
            break;
        case COMMAND_CLEAR_AREA_OF_CARS:
        case COMMAND_CLEAR_AREA_OF_CHARS:
        {
            m_Population.ClearArea(*this, {F(0), F(1), F(2)}, {F(3), F(4), F(5)},
                                   d.op == COMMAND_CLEAR_AREA_OF_CARS);
            const auto op = d.op == COMMAND_CLEAR_AREA_OF_CARS ? sa::COMMAND_CLEAR_AREA_OF_CARS
                                                               : sa::COMMAND_CLEAR_AREA_OF_CHARS;
            m_ScriptEngine.ExecuteCommand(op, F(0), F(1), F(2), F(3), F(4), F(5));
            break;
        }
        case COMMAND_FREEZE_CAR_POSITION:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, h, I(1));
            break;
        case COMMAND_IS_PLAYER_SHOOTING_IN_AREA:
            // Despite the command name, SLUS-21590 004158B0 looks up a ped
            // handle. 003A61B0 accepts both orders of each pair of bounds.
            if (!IsPedValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING_IN_AREA, h,
                                               std::min(F(1), F(3)), std::min(F(2), F(4)),
                                               std::max(F(1), F(3)), std::max(F(2), F(4)), I(5)));
            break;
        case COMMAND_IS_CHAR_TARGETTING_CHAR:
        case COMMAND_GET_CHAR_CHAR_IS_TARGETTING:
        {
            // SLUS-21590 0x41C1B0 returns only ped references, even when aiming at a vehicle.
            auto actor = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            if (!actor)
                return false;
            int target = -1;
            auto intel = *reinterpret_cast<void**>(actor + sa::addr::PedIntelligence);
            auto gun = intel ? reinterpret_cast<u8*(__thiscall*)(void*)>(sa::addr::GetTaskUseGun)(intel) : nullptr;
            auto entity = gun ? *reinterpret_cast<u8**>(gun + sa::addr::UseGunTarget) : nullptr;
            if (entity && (entity[sa::addr::EntityTypeOffset] & 7) == 3)
                target = reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::GetPedReference)(entity);
            if (!entity && h == m_Player.m_nActor)
            {
                for (const auto& [ped, owner] : m_Peds.m_Peds.Entries())
                    if (ped != h && IsPedValid(ped) &&
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_TARGETTING_CHAR, m_Player.m_nPlayer, ped))
                    {
                        target = ped;
                        break;
                    }
            }
            if (d.op == COMMAND_GET_CHAR_CHAR_IS_TARGETTING)
                a[1].Set(target);
            else
                test(target >= 0 && target == I(1) && IsPedValid(target));
            break;
        }
        case COMMAND_IS_CHAR_TOUCHING_OBJECT:
            // Both commands test the occupied vehicle when the ped is seated.
            test(IsPedValid(h) && IsObjectValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_TOUCHING_OBJECT, h, I(1)));
            break;
        case COMMAND_IS_CHAR_TOUCHING_VEHICLE:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_TOUCHING_VEHICLE, h, I(1)));
            break;
        case COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CAR:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CAR, h, I(1)));
            break;
        case COMMAND_HAS_CAR_BEEN_DAMAGED_BY_CAR:
            test(IsVehicleValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CAR_BEEN_DAMAGED_BY_CAR, h, I(1)));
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
            m_Population.m_bServices = h != 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_EMERGENCY_SERVICES, h);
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
                    sa::COMMAND_GET_PROGRESS_PERCENTAGE : sa::COMMAND_READ_KILL_FRENZY_STATUS, sa::tScriptOutput{0});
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
                                          model, sa::tScriptOutput{0});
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
        {
            // SLUS 0x390A60 checks buildings on the sorted diagonal. Its
            // subsequent cube search explicitly excludes buildings. A large
            // map sector's bounding sphere can cover an entire navigable bay.
            const auto a = xyz(0), b = xyz(3);
            if (!std::isfinite(a.GetLength()) || !std::isfinite(b.GetLength()))
                return false;
            const CVector low{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
            const CVector high{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
            using Clear = bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool, bool, bool, bool);
            using Query = void(__cdecl*)(const CVector&, const CVector&, int16_t*, int16_t, void**,
                                          bool, bool, bool, bool, bool);
            const bool blocked = I(6) == 1 && !reinterpret_cast<Clear>(sa::addr::GetIsLineOfSightClear)(
                low, high, true, false, false, false, false, false, false);
            int16_t count = 0;
            void* found = nullptr;
            if (I(7) || I(8) || I(9) || I(10))
                reinterpret_cast<Query>(sa::addr::FindObjectsIntersectingCube)(
                    low, high, &count, 1, &found, false, I(7) != 0, I(8) != 0, I(9) != 0, I(10) != 0);
            test(blocked || count > 0);
            break;
        }
        case COMMAND_ADD_SET_PIECE:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SET_PIECE, h, F(1), F(2), F(3), F(4), F(5), F(6),
                                          F(7), F(8), F(9), F(10), F(11), F(12));
            break;
        case COMMAND_GET_WHEELIE_STATS:
            if (!m_Player.m_bSpawned || h != m_Player.m_nActor || a.size() != 7 ||
                !std::all_of(a.begin() + 1, a.end(), [](auto& arg) { return arg.ptr != nullptr; }))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_WHEELIE_STATS, m_Player.m_nPlayer, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2}, sa::tScriptOutput{3}, sa::tScriptOutput{4},
                                          sa::tScriptOutput{5});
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
            auto at = pickupAt(0);
            int pickup;
            if (HasExplicitHeight(at))
            {
                constexpr u8 money = 8;
                pickup = CreateInteriorPickup(at, *reinterpret_cast<const uint16_t*>(sa::addr::MoneyPickupModel),
                                              money, I(3));
            }
            else
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_MONEY_PICKUP, at.x, at.y, at.z, I(3), 0,
                                              sa::tScriptOutput{0});
                pickup = m_ScriptEngine.GetResult();
            }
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
            const int model = m_ModelInfo.GetPickupModel(h), type = I(1);
            if (!a.back().ptr || model < 0 || (type != 11 && type != 3))
                return false;
            auto at = pickupAt(ammo ? 3 : 2);
            // VCS street pickups use type 11. On SA this is PICKUP_ON_STREET (2).
            int kind = type == 11 ? 2 : 3;
            int id;
            if (HasExplicitHeight(at))
                id = CreateInteriorPickup(at, model, u8(kind), ammo ? I(2) : 0);
            else
            {
                if (ammo)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP_WITH_AMMO, model, kind, I(2),
                                                  at.x, at.y, at.z, sa::tScriptOutput{0});
                else
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP, model, kind, at.x, at.y, at.z,
                                                  sa::tScriptOutput{0});
                id = m_ScriptEngine.GetResult();
            }
            Require(id > 0, "pickup allocation");
            a.back().Set(id);
            m_Pickups.Register(id, t.m_nOwnerId);
            if (kind == 2)
                m_StreetPickups.insert(id);
            else
                m_StreetPickups.erase(id);
            if (model == m_ModelInfo.GetModelId(m_ModelInfo.m_nSaveModel))
            {
                m_SavePickups[id] = {at, m_nArea};
                m_Scripts.m_Log << "SAVE pickup id=" << id << " area=" << m_nArea << " pos=" << at.x << ","
                                << at.y << "," << at.z << "\n" << std::flush;
            }
            break;
        }
        case COMMAND_IS_ANY_PICKUP_AT_COORDS:
        {
            // VCS 0x2D8054 checks type and strict 3D distance, even while
            // waiting for regeneration. SA 048C lacks the radius operand.
            struct tPickup
            {
                u8 header[0x10];
                int16_t x, y, z;
                uint16_t money, model, reference;
                u8 type, flags, padding[2];
            };
            static_assert(sizeof(tPickup) == 0x20 && offsetof(tPickup, type) == 0x1C);
            const auto entries = reinterpret_cast<const tPickup*>(sa::addr::PickupArray);
            const auto center = xyz(0);
            const float radius = F(3);
            test(std::any_of(entries, entries + sa::addr::PickupCount, [&](const tPickup& item)
            {
                const CVector point{item.x / 8.f, item.y / 8.f, item.z / 8.f};
                return item.type != 0 && (point - center).GetLength() < radius;
            }));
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
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_WEAPON_IN_SLOT, h, I(1), sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2});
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
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, h, sa::tScriptOutput{0});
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
        case COMMAND_UNKNOWN_PAD_COMMAND_7421:
            m_Player.m_fPadParamCC = F(0);
            m_Player.m_fPadParamD0 = F(1);
            break;
        case COMMAND_UNKNOWN_PLAYER_SET_COMMAND_1631:
        {
            if (h != m_Player.m_nActor || !IsPedValid(h))
                return false;
            auto& flags = m_Peds.m_State[h].playerFlags;
            constexpr uint64_t mask = uint64_t(1) << 52;
            flags = (flags & ~mask) | (I(1) & 1 ? mask : 0);
            break;
        }
        case COMMAND_UNKNOWN_PLAYER_SET_DRUNK_DELAY:
        {
            // SLUS 0x167C08 slows CTimer separately from CPad's input delay.
            const auto level = static_cast<u8>(h);
            m_Weather.SetDrunkEffect(level);
            if (m_fPreviousTimeScale < 0.f)
                m_fPreviousTimeScale = *reinterpret_cast<const float*>(sa::addr::TimeScale);
            m_nTimeScaleOwner = t.m_nOwnerId;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_SCALE, level ? .7f : 1.f);
            break;
        }
        case COMMAND_SET_TIME_SCALE:
            if (!std::isfinite(F(0)) || F(0) < 0.f)
                return false;
            if (m_fPreviousTimeScale < 0.f)
                m_fPreviousTimeScale = *reinterpret_cast<const float*>(sa::addr::TimeScale);
            m_nTimeScaleOwner = t.m_nOwnerId;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_SCALE, F(0));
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
                a[1].Set(scm::SCRIPT_VAR::FromFloat(0.f));
                if (d.op == COMMAND_UNKNOWN_GET_COORDS_COMMAND_8316)
                {
                    a[2].Set(scm::SCRIPT_VAR::FromFloat(0.f));
                    a[3].Set(scm::SCRIPT_VAR::FromFloat(0.f));
                }
                break;
            }
            const auto& room = it->second;
            if (d.op == COMMAND_UNKNOWN_COMMAND_7395)
                a[1].Set(scm::SCRIPT_VAR::FromFloat(room.radius));
            else
            {
                a[1].Set(scm::SCRIPT_VAR::FromFloat(room.center.x));
                a[2].Set(scm::SCRIPT_VAR::FromFloat(room.center.y));
                a[3].Set(scm::SCRIPT_VAR::FromFloat(room.center.z));
            }
            break;
        }
        case COMMAND_GET_GROUND_Z_FOR_3D_COORD:
        {
            if (!a.at(3).ptr)
                return false;
            // 01BB passes the original height to 0x1967F8. Like SA, it returns
            // zero on a miss. The script stores the float, not the hit flag.
            const float z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(F(0), F(1), F(2), nullptr, nullptr);
            a[3].Set(scm::SCRIPT_VAR::FromFloat(z));
            break;
        }
        case COMMAND_GET_NUMBER_OF_DAYS_PASSED:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_INT_STAT, sa::addr::StatDaysPassed, sa::tScriptOutput{0});
            a[0].Set(m_ScriptEngine.GetResult());
            break;
        case COMMAND_SET_LARGEST_EARNING_FROM_EMPIRE_BUILDING:
            // 0x18627C uses an unsigned maximum. Payment itself is a separate SCM instruction.
            m_Player.m_nLargestEmpireEarning = std::max(m_Player.m_nLargestEmpireEarning, u32(h));
            break;
        case COMMAND_ADD_MONEY_EARNT_FROM_EMPIRE_BUILDING:
            m_Player.m_nEmpireEarnings += u32(h);
            break;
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
            if (h == 15)
            {
                // SLUS 0x285F40 tests the primary vehicle fire edge and respects the control lock.
                // SA returns 2 for the alternate binding. The VCS script expects a boolean.
                const auto pressed = reinterpret_cast<short(__thiscall*)(void*)>(sa::addr::CarGunJustDown)(
                    reinterpret_cast<void*>(sa::addr::PadState));
                a[1].Set(int(pressed != 0));
                break;
            }
            if (h >= 38 && h <= 43)
            {
                auto pad = reinterpret_cast<const int16_t*>(sa::addr::PadState);
                if (h == 42 || h == 43)
                    a[1].Set(int(pad[h == 42 ? 16 : 17] != 0));
                else
                {
                    // SLUS 0x286C08..0x286D04 combines independent stick and D-pad edges.
                    // SA orders physical buttons up, down, left, right.
                    const auto old = pad + 24;
                    const int button = h < 40 ? h - 28 : h - 32;
                    const int axis = h < 40 ? 0 : 1;
                    const bool stick = h == 39 ? pad[axis] >= 26 && old[axis] <= 20 :
                                       h == 41 ? pad[axis] >= 16 && old[axis] <= 5 :
                                                 pad[axis] < -15 && old[axis] >= -5;
                    a[1].Set(int(stick || (pad[button] && !old[button])));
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
            if (t.m_bMissionScoped)
                m_MissionModels[model].insert(t.m_nOwnerId);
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
                if (t.m_bMissionScoped)
                    m_MissionModels[id].insert(t.m_nOwnerId);
            }
            else
                ReleaseMissionModel(id, t.m_nOwnerId);
            break;
        }
        case COMMAND_UNKNOWN_PLAYER_COMMAND_832D:
            return IsPedValid(m_Player.m_nActor) && CWeapon::SetActiveClip(m_Player.m_nActor, h);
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
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, h, w, sa::tScriptOutput{0});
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
            // SA 00D9 returns its global stored vehicle, which is only updated
            // for SA mission-cleanup threads. The VCS VM owns cleanup itself.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, h, sa::tScriptOutput{0});
            // Parked vehicles created by SA do not pass through CREATE_CAR.
            // Retain the pool reference without transferring an existing owner.
            const int car = m_ScriptEngine.GetResult();
            if (car < 0 || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car))
                return false;
            if (!m_Vehicles.m_Cars.Contains(car))
                m_Vehicles.m_Cars.Register(car, d.op == COMMAND_STORE_CAR_CHAR_IS_IN && t.m_bMissionScoped
                                                   ? t.m_nOwnerId : 0);
            a[1].Set(car);
            break;
        }
        case COMMAND_GET_DISTANCE_BETWEEN_COORDS_2D:
            a[4].Set(scm::SCRIPT_VAR::FromFloat(std::hypot(F(0) - F(2), F(1) - F(3))));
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
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, h, sa::tScriptOutput{0});
            a[1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case COMMAND_STORE_WANTED_LEVEL:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, m_Player.m_nPlayer, sa::tScriptOutput{0});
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
            a[1].Set(scm::SCRIPT_VAR::FromFloat(v.x));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(v.y));
            a[3].Set(scm::SCRIPT_VAR::FromFloat(v.z));
            break;
        }
        case COMMAND_GET_OBJECT_COORDINATES:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, h, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2});
            for (int i = 0; i < 3; i++)
                a[i + 1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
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
        case COMMAND_SET_CAR_COORDINATES_NO_OFFSET:
        case COMMAND_SET_CAR_COORDINATES:
        {
            if (!IsVehicleValid(h))
                return false;
            auto& route = m_Vehicles.m_Routes[h];
            const auto position = ResolveScriptGround(xyz(1));
            PlaceVehicle(h, position, d.op == COMMAND_SET_CAR_COORDINATES);
            if (route.flight)
                route.flight->velocity = {};
            // Scene cuts can reposition a moving car far along the same route.
            // The next GO_TO can repeat the old destination and keep this task.
            const bool moved = (position - route.here).GetLength() > 1.f;
            route.here = position;
            if (moved && route.moving && !route.cruising)
                route.Rebuild(*this, h);
            break;
        }
        case COMMAND_GET_CHAR_COORDINATES:
        {
            if (!IsPedValid(h))
                return false;
            auto p = GetPosition(h);
            a[1].Set(scm::SCRIPT_VAR::FromFloat(p.x));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(p.y));
            a[3].Set(scm::SCRIPT_VAR::FromFloat(p.z));
            break;
        }
        case COMMAND_DOES_CHAR_EXIST:
            test(IsPedValid(h));
            break;
        case COMMAND_DOES_VEHICLE_EXIST:
            test(IsVehicleValid(h));
            break;
        case COMMAND_EXPLODE_CHAR_HEAD:
            if (!IsPedValid(h))
                return false;
            // SLUS 0x416548 applies sniper damage to the head. Let SA evaluate damage and death.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_EXPLODE_CHAR_HEAD, h);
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
                const auto at = xyz(1);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, h, GetActiveArea(at));
                PlacePed(h, ResolveScriptGround(at), d.op == COMMAND_WARP_CHAR_FROM_CAR_TO_COORD);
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
            m_Population.m_bIgnorePolice = I(1) != 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_POLICE_IGNORE_PLAYER, m_Player.m_nPlayer, I(1));
            break;
        case COMMAND_SET_CHAR_HEALTH:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, h, I(1));
            break;
        case COMMAND_SET_CAR_DENSITY_MULTIPLIER:
            m_Population.m_fCarDensity = F(0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_DENSITY_MULTIPLIER, F(0));
            break;
        case COMMAND_SET_PED_DENSITY_MULTIPLIER:
            m_Population.m_fPedDensity = F(0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PED_DENSITY_MULTIPLIER, F(0));
            break;
        case COMMAND_SET_TIME_OF_DAY:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, h, I(1));
            break;
        case COMMAND_APPLY_BRAKES_TO_PLAYERS_CAR:
            // SLUS 0x2D3228 addresses pad zero, even when SCM passes a ped handle.
            m_nBrakeOwner = I(1) ? t.m_nOwnerId : 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_APPLY_BRAKES_TO_PLAYERS_CAR, m_Player.m_nPlayer, int(I(1) != 0));
            break;
        case COMMAND_SET_WANTS_TO_DRAW_HUD:
            m_nHiddenHudOwner = h ? 0 : t.m_nOwnerId;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, int(h != 0));
            break;
        case COMMAND_GET_ACTIVE_CAMERA_COORDINATES:
        {
            const auto p = CCoronas::CameraPosition();
            a[0].Set(scm::SCRIPT_VAR::FromFloat(p.x));
            a[1].Set(scm::SCRIPT_VAR::FromFloat(p.y));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(p.z));
            break;
        }
        case COMMAND_ALLOW_PAUSE_IN_WIDESCREEN:
            m_Hud.m_Empire.AllowPause(t.m_nOwnerId, h != 0);
            break;
        case COMMAND_UNKNOWN_COMMAND_83E5:
            // SLUS 0x31C850 draws help while the surrounding HUD is hidden.
            m_Hud.m_Empire.m_nHelpOwner = h ? t.m_nOwnerId : 0;
            break;
        case COMMAND_SWITCH_WIDESCREEN:
            m_bHudHidden = h;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_WIDESCREEN, h);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, int(!h && !m_nHiddenHudOwner));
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
            m_Camera.CancelPan();
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_RESTORE_CAMERA ? sa::COMMAND_RESTORE_CAMERA
                                                                        : sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            break;
        default:
            return m_Zones.ProcessCommand(*this, t, d) || ProcessExtendedCommands(t, d);
        }
        return true;
    }
} // namespace stories

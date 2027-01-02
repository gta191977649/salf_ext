#include "Platform/SA/Pickup.h"
#include "Platform/SA/Pad.h"
#include "Entities/Boat.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/FxSystem.h"
#include "World/World.h"
#include "Renderer/Coronas.h"
#include "Core/FileMgr.h"
#include "Core/GameResources.h"
namespace stories
{
    static int CreateNativePickup(CVector at, int model, u8 type, int quantity, unsigned daily = 0)
    {
        // The SA opcode handlers treat Z <= -100 as an outdoor ground query.
        // Use their native allocator with the original explicit indoor height.
        using Generate = int(__cdecl*)(CVector, unsigned, u8, unsigned, unsigned, bool, const char*);
        return reinterpret_cast<Generate>(sa::addr::GenerateNewPickup)(at, model, type, quantity, daily, false,
                                                                       nullptr);
    }

    void CWorld::ProcessParticleEmitters()
    {
        const auto now = m_Scripts.m_VM.m_nClock;
        std::erase_if(m_ParticleEmitters, [now](const auto& item) { return now >= item.end; });
        for (auto& item : m_ParticleEmitters)
        {
            if (now < item.next)
                continue;
            using enum tParticleEmitter::eType;
            const bool rocket = item.type == RocketTrail;
            const bool flash = rocket && item.next == item.start;
            const bool flame = item.type == SmallFire || flash;
            item.next = now + (item.type == DarkSmoke ? 100 : item.type == DryIce || item.type == SmokeTrail ? 33 : 67);
            auto* system = reinterpret_cast<void**>(sa::addr::FxSystems)[flame ? 11 : 9];
            if (!system)
                continue;
            struct tMultiplier
            {
                float r, g, b, a, size, rotation, life;
            };
            using Emit = void(__thiscall*)(void*, const CVector&, const CVector&, float, const tMultiplier&, float,
                                           float, float, bool);
            auto at = item.origin;
            auto velocity = item.velocity;
            tMultiplier mult{.17f, .15f, .14f, .84f, item.size, 1.f, 1.f};
            if (flame)
            {
                mult = {1.f, .49f, .08f, 1.f, item.size, 1.f, .65f};
                if (!flash)
                    velocity = {0.f, 0.f, 1.2f};
            }
            else if (rocket)
            {
                // Follow the leading flash. SA shared particles do not expose
                // a persistent particle pointer, so integrate its initial speed.
                at = at + velocity * (float(now - item.start) * .001f);
                velocity = velocity * -.8f;
                mult.size *= 1.5f;
            }
            else if (item.type == DarkSmoke)
            {
                mult.r = mult.g = mult.b = 16.f / 255.f;
                velocity.z += .65f;
            }
            else if (item.type == DryIce)
            {
                mult = {.85f, .87f, .9f, .64f, item.size, 1.f, 1.f};
                velocity = {};
            }
            else
                mult = {item.colour.x, item.colour.y, item.colour.z, 1.f, item.size, 1.f, 1.f};
            reinterpret_cast<Emit>(sa::addr::AddParticle)(system, at, velocity, 0.f, mult, -1.f, 1.2f, .6f, false);
        }
    }

    bool CWorld::ProcessWorldCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };
        auto resolveWeapon = [&](int id) { return CWeapon::Resolve(m_ScriptEngine, m_ModelInfo, id); };
        auto refreshFrozenHeight = [&]
        {
            const auto it = m_Peds.m_State.find(h);
            if (it != m_Peds.m_State.end() && it->second.frozenHeight)
                it->second.frozenHeight = GetPosition(h).z;
        };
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

        switch (d.operation)
        {
        case scm::eOperation::RegisterHitmanKilled:
            ++m_Player.m_nHitmenKilled;
            break;
        case scm::eOperation::SetIndustrialPassed:
            m_Player.m_nIndustrialPassed = h;
            break;
        case scm::eOperation::SetCommercialPassed:
            m_Player.m_nCommercialPassed = h;
            break;
        case scm::eOperation::SetSuburbanPassed:
            m_Player.m_nSuburbanPassed = h;
            break;
        case scm::eOperation::RegisterMaxSecondsOnCarnageLeft:
            m_Player.m_nMaxCarnageSecondsLeft = std::max(m_Player.m_nMaxCarnageSecondsLeft, h);
            break;
        case scm::eOperation::SetAllowedCollisionForLevel:
            if (!IsLcs() || I(0) < 0 || I(0) > 3 || I(1) < 0 || I(1) > 3)
                return false;
            m_AllowedCollision = {I(0), I(1)};
            m_nAllowedCollisionOwner = I(0) || I(1) ? t.m_nOwnerId : 0;
            break;
        case scm::eOperation::RequestCollision:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, F(0), F(1));
            break;
        case scm::eOperation::IsCharDucking:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DUCKING, h));
            break;
        case scm::eOperation::IsCharDrowningInWater:
        {
            // The SA script entry at 0521 is unused. Read CPed::bIsDrowning,
            // distinct from the flag that controls whether drowning is allowed.
            const auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            test(ped && (*reinterpret_cast<const u32*>(ped + sa::addr::PedSecondaryFlags) & sa::addr::PedDrowning));
            break;
        }
        case scm::eOperation::ClearCharLastWeaponDamage:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_LAST_WEAPON_DAMAGE, h);
            break;
        case scm::eOperation::SetLoadCollisionForCharFlag:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_LOAD_COLLISION_FOR_CHAR_FLAG, h, I(1));
            break;
        case scm::eOperation::SetLoadCollisionForCarFlag:
        case scm::eOperation::SetCanResprayCar:
        case scm::eOperation::MarkCarAsConvoyCar:
        case scm::eOperation::FreezeCarPositionAndDontLoadCollision:
        {
            if (!IsVehicleValid(h))
                return false;
            const auto op = d.operation == scm::eOperation::SetLoadCollisionForCarFlag
                                ? sa::COMMAND_SET_LOAD_COLLISION_FOR_CAR_FLAG
                            : d.operation == scm::eOperation::SetCanResprayCar ? sa::COMMAND_SET_CAN_RESPRAY_CAR
                            : d.operation == scm::eOperation::MarkCarAsConvoyCar ? sa::COMMAND_MARK_CAR_AS_CONVOY_CAR
                                                                                : sa::COMMAND_FREEZE_CAR_POSITION_AND_DONT_LOAD_COLLISION;
            m_ScriptEngine.ExecuteCommand(op, h, I(1));
            break;
        }
        case scm::eOperation::HasObjectBeenDamagedByWeapon:
        {
            const int weapon = I(1) < 0 ? I(1) : CWeapon::DamageType(I(1), IsLcs());
            if (weapon < 0 && I(1) >= 0)
                return false;
            test(IsObjectValid(h) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_OBJECT_BEEN_DAMAGED_BY_WEAPON, h, weapon));
            break;
        }
        case scm::eOperation::ClearObjectLastWeaponDamage:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_OBJECT_LAST_WEAPON_DAMAGE, h);
            break;
        case scm::eOperation::SetObjectRenderedDamaged:
        {
            if (!IsObjectValid(h))
                return false;
            auto object = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
            if (!object)
                return false;
            *reinterpret_cast<u32*>(object + sa::addr::EntityFlagsOffset) |= sa::addr::RenderDamaged;
            break;
        }
        case scm::eOperation::ForceRandomPedType:
            if (h != -1 && (h < 7 || h > 15))
                return false;
            m_Population.m_nForcedPedType = h;
            break;
        case scm::eOperation::DrawCoronaWithExplosion:
        case scm::eOperation::AddPedStaticShadow:
        {
            // SLUS-21590 0x21BC50 traces a 130-unit ray against buildings.
            const auto start = xyz(0);
            const auto delta = xyz(3) - start;
            const auto length = delta.GetLength();
            const bool light = d.operation == scm::eOperation::DrawCoronaWithExplosion;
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
            auto trace =
                reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, tHit*, void**, bool, bool, bool,
                                                bool, bool, bool, bool, bool)>(sa::addr::ProcessLineOfSight);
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
                    using Store = void(__cdecl*)(u8, void*, const CVector&, float, float, float, float, int16_t,
                                                 u8, u8, u8, float, bool, float, void*, bool);
                    reinterpret_cast<Store>(sa::addr::StoreShadow)(2, m_pExplosionShadow, at, radius, 0.f, 0.f,
                                                                   -radius, alpha, r, g, b, 12.f, false, 1.f,
                                                                   nullptr, true);
                }
                using Point = void(__cdecl*)(u8, CVector, CVector, float, float, float, float, u8, bool, void*);
                reinterpret_cast<Point>(sa::addr::AddPointLight)(1, at, {0.f, 0.f, -1.f}, radius, r / 255.f,
                                                                 g / 255.f, b / 255.f, 1, true, nullptr);
                if (!(flags & 1))
                {
                    const u32 key = d.next + u32(int(F(3)) + int(F(4)) + int(F(5)) + int(F(11)));
                    return CCoronas::RegisterScriptLight(key, start, F(10) * 3.f, m_apCoronaTextures[0], 0, r, g,
                                                         b, alpha, 50.f);
                }
                break;
            }
            auto* texture = *reinterpret_cast<void**>(sa::addr::ShadowPedTexture);
            if (!texture || !trace(start, start + delta * (130.f / length), &hit, &building, true, false, false,
                                   false, false, false, false, false))
                break;
            const float size = 2.f * F(7);
            hit.pos.z = std::min(start.z, hit.pos.z + size);
            using Project = bool(__cdecl*)(u32, u8, void*, const CVector&, float, float, float, float, int16_t, u8,
                                           u8, u8, float, float, float, bool, float);
            const u32 key = d.next + u32(int(F(3)) + int(F(4)) + int(F(5)) + int(F(7)));
            reinterpret_cast<Project>(sa::addr::StoreStaticShadow)(key, 1, texture, hit.pos, size, 0.f, 0.f, -size,
                                                                   int16_t(I(6)), 0, 0, 0, 12.f, 1.f, 120.f, false,
                                                                   0.f);
            break;
        }
        case scm::eOperation::CreateFlyingProjectileShotByCar:
        case scm::eOperation::CreateFlyingProjectileShotByChar:
        {
            // SLUS 0x3114D8 and 0x311820 resolve the source from different pools.
            constexpr int vcsRocket = 18;
            const bool byPed = d.operation == scm::eOperation::CreateFlyingProjectileShotByChar;
            if (h != vcsRocket || I(9) != 0 || !a.at(10).ptr ||
                !(byPed ? IsPedValid(I(8)) : IsVehicleValid(I(8))) || (byPed && !std::isfinite(F(7))))
                return false;
            const auto from = ResolveScriptGround(xyz(1));
            const auto to = ResolveScriptGround(xyz(4));
            const int slot = CWeapon::FireRocket(m_ModelInfo, h, I(8), byPed, F(7), from, to);
            if (slot < 0)
                return false;
            a[10].Set(slot);
            break;
        }
        case scm::eOperation::UnknownWorldBulletCommand7281:
            // SLUS-21590 0x21BF10 stores a byte consumed by CBulletInfo at
            // 0x3C1D98. On a building hit, weapon 30/31 loses its live flag.
            m_bStopRifleBulletsAtBuildings = static_cast<u8>(h) != 0;
            m_nBulletRuleOwner = m_bStopRifleBulletsAtBuildings ? t.m_nOwnerId : 0;
            break;
        case scm::eOperation::UnknownCommand71df:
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
                    present = std::any_of(m_TaxiStarts.begin(), m_TaxiStarts.end(), [&](const auto& stop)
                                          { return (stop.position - pos).GetLength() < 3.f; });
                    if (present)
                        break;
                }
            test(present);
            break;
        }
        case scm::eOperation::SetFreeResprays:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_FREE_RESPRAYS, h != 0 ? 1 : 0);
            break;
        case scm::eOperation::UnknownRadarCommand062804bb:
            // 00115430 releases the entity marker references and clears all
            // 75 PS2 radar traces. Never touch unrelated SA traces or spheres.
            for (int id : m_Markers.ClearBlips())
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, id);
            break;
        case scm::eOperation::RemoveParticleEffectsInArea:
        {
            // Expire particles in world space. FxEmitterBP owns removal and
            // the free list, including when emitters share a blueprint.
            const auto aabbMin = xyz(0), aabbMax = xyz(3);
            const auto inside = [](float x, float a, float b)
            { return x >= std::min(a, b) && x <= std::max(a, b); };
            std::erase_if(m_ParticleEmitters, [&](const auto& item)
                          {
                              return inside(item.origin.x, aabbMin.x, aabbMax.x) &&
                                     inside(item.origin.y, aabbMin.y, aabbMax.y) &&
                                     inside(item.origin.z, aabbMin.z, aabbMax.z);
                          });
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
                            inside(p->position.y, aabbMin.y, aabbMax.y) &&
                            inside(p->position.z, aabbMin.z, aabbMax.z))
                            p->elapsed = p->life;
                    }
                }
            }
            break;
        }
        case scm::eOperation::Display2FloatValues:
            // SLUS-21590 00333E48 is a retail debug stub. The decoder has
            // already consumed the four operands, including the display point.
            m_Scripts.m_Log << "SCM_FLOATS " << I(0) << "," << I(1) << " " << F(2) << "," << F(3) << "\n";
            break;
        case scm::eOperation::UnknownCommand27d4:
        case scm::eOperation::NopCarVcs041e:
            // 00333E60 returns immediately. 00334050 reads one input only.
            break;
        case scm::eOperation::CalcScreenCoords:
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
        case scm::eOperation::SetDrunkInputDelay:
        {
            // SLUS 0x2D3C50 selects pad zero using the player ped. SA 0x53F910
            // stores an index into a ten-sample steering history, not a time.
            if (!IsScriptPlayer(h) || unsigned(I(1)) >= sa::addr::SteeringHistorySize)
                return false;
            auto& delay = *reinterpret_cast<int*>(sa::addr::PadState + sa::addr::DrunkDrivingBufferUsed);
            if (m_nPreviousSteeringDelay < 0)
                m_nPreviousSteeringDelay = delay;
            m_nSteeringDelayOwner = t.m_nOwnerId;
            delay = I(1);
            break;
        }
        case scm::eOperation::IsButtonPressed:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_BUTTON_PRESSED, h, I(1)));
            break;
        case scm::eOperation::PointCameraAtPlayer:
            if (!IsScriptPlayer(h))
                return false;
            // A fixed shot follows the player's physical carrier. SA otherwise
            // alternates its target between the seated ped and the vehicle.
            if (I(1) == 15 && I(2) == 2 &&
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_Player.m_nActor))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, m_Player.m_nActor,
                                              sa::tScriptOutput{0});
                const int car = m_ScriptEngine.GetResult();
                const auto cam = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
                if (car > 0 && m_Camera.m_nFixedVehicle == car && cam < 3 &&
                    *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + cam * sa::addr::CamSize) == 15)
                {
                    // SetCamPositionForFixedMode writes to CCamera. SA only
                    // copies it to CCam on a switch. Keep an ongoing shot
                    // moving without restarting the camera each frame.
                    m_Camera.SampleVehicle(car, GetPosition(car, true), m_Scripts.m_VM.m_nClock);
                    const auto offset = cam * sa::addr::CamSize;
                    *reinterpret_cast<CVector*>(sa::addr::CamFixedSource + offset) =
                        *reinterpret_cast<const CVector*>(sa::addr::FixedSource);
                    *reinterpret_cast<CVector*>(sa::addr::CamFixedUpOffset + offset) =
                        *reinterpret_cast<const CVector*>(sa::addr::FixedUpOffset);
                    break;
                }
                if (car > 0)
                {
                    m_Camera.CancelPan();
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CAR, car, I(1), I(2));
                    m_Camera.SampleVehicle(car, GetPosition(car, true), m_Scripts.m_VM.m_nClock);
                    break;
                }
            }
            m_Camera.CancelPan();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CHAR, m_Player.m_nActor, I(1), I(2));
            break;
        case scm::eOperation::PointCameraAtCar:
            if (!(IsVehicleValid(h)))
                return false;
            m_Camera.CancelPan();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_CAR, h, I(1), I(2));
            break;
        case scm::eOperation::GetClosestStraightRoad:
        case scm::eOperation::GetClosestWaterNode:
        case scm::eOperation::GetClosestCarNode:
        case scm::eOperation::GetClosestCarNodeWithHeading:
        case scm::eOperation::GetClosestCharNode:
        case scm::eOperation::GetNthClosestCharNode:
        case scm::eOperation::GetNthClosestCarNode:
        {
            const bool pair = d.operation == scm::eOperation::GetClosestStraightRoad;
            const bool pedestrian = d.operation == scm::eOperation::GetClosestCharNode ||
                                    d.operation == scm::eOperation::GetNthClosestCharNode;
            const bool nth = d.operation == scm::eOperation::GetNthClosestCharNode ||
                             d.operation == scm::eOperation::GetNthClosestCarNode;
            const bool heading = d.operation == scm::eOperation::GetClosestCarNodeWithHeading;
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
            if (d.operation == scm::eOperation::GetClosestWaterNode)
            {
                setPoint(output, m_PathFind.FindWaterNode(point));
                break;
            }
            if (pedestrian)
            {
                // SLUS-21423 0x25EC44 uses an 800 m limit and excludes disabled and water nodes.
                setPoint(output, m_PathFind.FindPedNode(point, rank, IsLcs() && !nth));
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
        case scm::eOperation::IsPointObscuredByAMissionEntity:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_POINT_OBSCURED_BY_A_MISSION_ENTITY, F(0), F(1), F(2),
                                               F(3), F(4), F(5)));
            break;
        case scm::eOperation::CreateRandomCarForCarPark:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CAR_FOR_CAR_PARK, F(0), F(1), F(2), F(3));
            break;
        case scm::eOperation::SetCameraInFrontOfPlayer:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_IN_FRONT_OF_PLAYER);
            break;
        case scm::eOperation::GetPositionOfAnalogueSticks:
            if (!(a[1].ptr && a[2].ptr && a[3].ptr && a[4].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_POSITION_OF_ANALOGUE_STICKS, h, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2}, sa::tScriptOutput{3});
            a[1].Set(m_ScriptEngine.GetResult(0));
            a[2].Set(m_ScriptEngine.GetResult(1));
            a[3].Set(m_ScriptEngine.GetResult(2));
            a[4].Set(m_ScriptEngine.GetResult(3));
            break;
        case scm::eOperation::GetAngleBetween2dVectors:
            if (!(a[4].ptr))
                return false;
            a[4].Set(scm::SCRIPT_VAR::FromFloat(CVector{F(0), F(1)}.GetAngleBetweenPoints2D({F(2), F(3)})));
            break;
        case scm::eOperation::GetDotProductOf2dVectors:
            a.at(4).Set(scm::SCRIPT_VAR::FromFloat(F(0) * F(2) + F(1) * F(3)));
            break;
        case scm::eOperation::GetDotProductOf3dVectors:
            a.at(6).Set(scm::SCRIPT_VAR::FromFloat(F(0) * F(3) + F(1) * F(4) + F(2) * F(5)));
            break;
        case scm::eOperation::SaveFloatToDebugFile:
            // SLUS 00333D48 consumes one float and returns. Keep diagnostics in the local trace.
            m_Scripts.m_Log << "SCM_FLOAT " << F(0) << "\n";
            break;
        case scm::eOperation::SaveNewlineToDebugFile:
            m_Scripts.m_Log << "\n" << std::flush;
            break;
        case scm::eOperation::RegisterOutfitChanged:
            // SLUS 001851C8 increments a single statistic.
            ++m_Player.m_nOutfitChanges;
            break;
        case scm::eOperation::AddAmmoToChar:
        {
            const int weapon = resolveWeapon(I(1));
            if (!IsPedValid(h) || weapon < 0)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_AMMO_TO_CHAR, h, weapon, I(2));
            if (weapon > 0)
                m_ModelInfo.RecordWeapon(h, weapon, I(1));
            break;
        }
        case scm::eOperation::IsCharFighting:
        {
            auto actor = IsPedValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            auto tasks = actor ? *reinterpret_cast<void**>(actor + sa::addr::PedIntelligence) : nullptr;
            test(tasks && reinterpret_cast<void*(__thiscall*)(void*)>(sa::addr::GetTaskFighting)(tasks));
            break;
        }
        case scm::eOperation::GetCharHealth:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, h, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::IsModelAvailable:
            test(m_ModelInfo.GetModelId(h) >= 0);
            break;
        case scm::eOperation::GetDistanceBetweenCoords3d:
            a[6].Set(scm::SCRIPT_VAR::FromFloat((xyz(0) - xyz(3)).GetLength()));
            break;
        case scm::eOperation::UnknownWorldStreamingCheckCommand6292:
            test(*reinterpret_cast<int*>(sa::addr::StreamingQueue) < 6 &&
                 !*reinterpret_cast<int*>(sa::addr::ChannelStatus) &&
                 !*reinterpret_cast<int*>(sa::addr::ChannelStatus + sa::addr::ChannelStride));
            break;
        case scm::eOperation::UnknownVehicleCommand6c1a:
        {
            auto vehicle =
                IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            test(vehicle && (vehicle[sa::addr::VehicleControlFlags + 2] & 2));
            break;
        }
        case scm::eOperation::UnknownCommand8850:
            m_nWorldMode = h;
            break;
        case scm::eOperation::UnknownCommand6717:
            m_fWorldTimer = h ? 0.f : -1.f;
            break;
        case scm::eOperation::UnknownCameraCommand7432:
            m_bCameraFlag = h != 0;
            break;
        case scm::eOperation::UnknownRadarCommand062804bd:
            if (h)
                m_RadarAnchor = GetPosition(m_Player.m_nActor);
            else
                m_RadarAnchor.reset();
            break;
        case scm::eOperation::UnknownRadarSetCoordsCommand6295:
            // 0x2D60D0 writes the same reference position as 04BD. Empire
            // rooms use the site coordinates instead of the interior player.
            m_RadarAnchor = xyz(0);
            break;
        case scm::eOperation::UnknownRadarSetCoordsCommand0472:
            m_RadarOrigin = xyz(0);
            break;
        case scm::eOperation::IsSniperBulletInArea:
        {
            struct tColLine
            {
                CVector start;
                float startSize;
                CVector end;
                float endSize;
            };
            struct tBox
            {
                CVector low, high;
            };
            static_assert(sizeof(tColLine) == 0x20 && sizeof(tBox) == 0x18);
            const tColLine line{*reinterpret_cast<const CVector*>(sa::addr::SniperStart), 0.f,
                                *reinterpret_cast<const CVector*>(sa::addr::SniperEnd), 0.f};
            const tBox box{{std::min(F(0), F(3)), std::min(F(1), F(4)), std::min(F(2), F(5))},
                           {std::max(F(0), F(3)), std::max(F(1), F(4)), std::max(F(2), F(5))}};
            using tIntersect = bool(__cdecl*)(const tColLine&, const tBox&);
            test(m_bSniperTrace && reinterpret_cast<tIntersect>(sa::addr::TestLineBox)(line, box));
            break;
        }
        case scm::eOperation::IsExplosionInArea:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_EXPLOSION_IN_AREA, h, std::min(F(1), F(4)),
                                               std::min(F(2), F(5)), std::min(F(3), F(6)), std::max(F(1), F(4)),
                                               std::max(F(2), F(5)), std::max(F(3), F(6))));
            break;
        case scm::eOperation::GetCarColourSet:
            if (!IsVehicleValid(h))
                return false;
            // 003D8748 returns a signed variation index. Unassigned custom colours have no variation.
            a[1].Set(m_Vehicles.m_Routes[h].colourSet);
            break;
        case scm::eOperation::GetNumberOfCharColourSets2:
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
            const bool fallback =
                count == 1 && std::ranges::all_of(first->second, [](u32 value) { return value == 0xffffff; });
            a[1].Set(fallback ? 0 : count);
            break;
        }
        case scm::eOperation::GetCharColourSet:
            if (!IsPedValid(h))
                return false;
            a[1].Set(int(m_Peds.m_State[h].colourSet));
            break;
        case scm::eOperation::ChangeCarColourSet:
        case scm::eOperation::ChangeCarScriptColourSet:
        case scm::eOperation::ChangeCharColourSet:
        {
            const bool car = d.operation != scm::eOperation::ChangeCharColourSet;
            if (car ? !IsVehicleValid(h) : !IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(car ? sa::COMMAND_GET_CAR_MODEL : sa::COMMAND_GET_CHAR_MODEL, h,
                                          sa::tScriptOutput{0});
            const int model = m_ScriptEngine.GetResult();
            const auto& palette = d.operation == scm::eOperation::ChangeCarColourSet ? m_ModelInfo.m_CarColours
                                                                                     : m_ModelInfo.m_Colours;
            auto colours = palette.find({model, I(1)});
            if (colours == palette.end() && d.operation == scm::eOperation::ChangeCarColourSet)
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
                m_Scripts.m_Log << "CAR_COLOUR model=" << model << " set=" << I(1) << " slots=" << first << ","
                                << second << "\n";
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
        case scm::eOperation::CreateSingleParticle:
        case scm::eOperation::AddMovingParticleEffect:
        {
            // The shared SA emitters accept individual particles without allocating
            // a long-lived effect or damaging a ped near a purely visual flame.
            constexpr int Smoke = 9, Spark = 10, SparkSmall = 11, WaterSplash = 14;
            const bool single = d.operation == scm::eOperation::CreateSingleParticle;
            // LCS particle objects use a different ID table from individual particles.
            using enum tParticleEmitter::eType;
            const auto type = static_cast<tParticleEmitter::eType>(h);
            if (IsLcs() && !single && (type == DarkSmoke || type == SmallFire || type == DryIce ||
                                       type == SmokeTrail || type == RocketTrail))
            {
                auto at = xyz(1);
                const auto velocity = xyz(4);
                if (!std::isfinite(at.GetLength()) || !std::isfinite(velocity.GetLength()) ||
                    !std::isfinite(F(7)) || I(11) < 0)
                    return false;
                const uint64_t now = m_Scripts.m_VM.m_nClock;
                const auto end = I(11) ? now + I(11) : UINT64_MAX;
                if (at.z <= -100.f)
                    at.z = reinterpret_cast<float(__cdecl*)(float, float)>(sa::addr::FindGroundZForCoord)(at.x, at.y);
                CVector colour{};
                if (type == SmokeTrail)
                    colour = CVector{float(u8(I(8))), float(u8(I(9))), float(u8(I(10)))} * (1.f / 255.f);
                m_ParticleEmitters.push_back(
                    {at, velocity * 30.f, F(7) > 0.f ? F(7) : 1.f, type, colour, now, now, end});
                ProcessParticleEmitters();
                break;
            }
            const bool fire = single && h == 13;
            const bool smoke = single && h == 58;
            // Moving effects use a separate table. SLUS-21590 0x4AD450
            // maps 8 to CAR_SPLASH (44) and 18 to FLAME (13).
            const bool splash = d.operation == scm::eOperation::AddMovingParticleEffect && h == 8;
            const bool flame = d.operation == scm::eOperation::AddMovingParticleEffect && h == 18;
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
                {0, Spark, .005f, 255, 128, 64},       // SPARK
                {1, SparkSmall, .005f, 255, 255, 128}, // SPARK_SMALL
                {19, Smoke, .01f, 100, 100, 100},      // CIGARETTE_SMOKE
                {20, Smoke, .15f, 32, 32, 32},         // SMOKE
                {23, Smoke, .5f, 100, 100, 110},       // TEARGAS
                {24, Smoke, .15f, 152, 230, 244},      // GARAGEPAINT_SPRAY
                {28, Smoke, .5f, 64, 64, 64},          // STEAM
                {54, SparkSmall, .01f, 255, 255, 128}, // HELI_ATTACK
                {78, WaterSplash, 1.f, 230, 230, 255}, // HELI_WATER_DROP
            };
            // LCS PARTICLE_BLOOD_SMALL maps to Fx_c::m_Blood (slot 0).
            // The texture supplies the colour and SCM supplies the size.
            constexpr tPreset smallBlood{7, 0, .01f, 255, 255, 255};
            const tPreset* preset = !IsVcs() && single && h == smallBlood.id ? &smallBlood : nullptr;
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
                return CCoronas::RegisterScriptLight(key, at, F(7) == 0.f ? .5f : F(7), m_apCoronaTextures[0], 0,
                                                     240, 240, 255, 255, 100.f);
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
            struct tMultiplier
            {
                float r, g, b, a, size, rotation, life;
            };
            tMultiplier mult = smoke ? tMultiplier{.17f, .15f, .14f, .84f, size, 1.f, 1.f}
                                     : tMultiplier{1.f, .49f, .08f, 1.f, size, 1.f, .65f};
            if (preset)
            {
                mult = {preset->r / 255.f, preset->g / 255.f, preset->b / 255.f, 1.f, size, 1.f, 1.f};
                velocity = velocity * 30.f; // PS2 displacement per tick to SA units per second.
            }
            // SLUS 0x11D0A0 only overrides RGB for emitter 17. The last
            // operand of 0231 is an emitter lifetime in ms, not an alpha.
            if (splash)
                mult = {1.f, 1.f, 1.f, 1.f, size, 1.f, 1.f};
            using Emit = void(__thiscall*)(void*, const CVector&, const CVector&, float, const tMultiplier&, float,
                                           float, float, bool);
            reinterpret_cast<Emit>(sa::addr::AddParticle)(system, at, velocity, 0.f, mult, -1.f, 1.2f, .6f, false);
            break;
        }
        case scm::eOperation::SaveIntToDebugFile:
            m_Scripts.m_Log << "SCM debug int=" << h << "\n";
            break;
        case scm::eOperation::DisplayFloatValue:
        case scm::eOperation::Display3FloatValues:
            m_Scripts.m_Log << "SCM debug " << Describe(t, d) << "\n";
            break;
        case scm::eOperation::FreezeOnscreenTimer:
            m_OnscreenTimer.Freeze(t.m_nOwnerId, h != 0);
            break;
        case scm::eOperation::DisplayOnscreenTimer:
        case scm::eOperation::DisplayOnscreenTimerWithString:
        case scm::eOperation::ClearOnscreenTimer:
        {
            const auto& vars = m_Scripts.m_VM.m_aScriptSpace;
            if (unsigned(a[0].index) >= vars.size() || a[0].ptr != &vars[a[0].index])
                return false;
            if (d.operation == scm::eOperation::ClearOnscreenTimer)
            {
                if (m_OnscreenTimer.index == a[0].index)
                    m_OnscreenTimer.Clear();
                break;
            }
            if (d.operation == scm::eOperation::DisplayOnscreenTimer)
            {
                m_OnscreenTimer.Start(a[0].index, I(1) != 0, t.m_nOwnerId, {}, std::exchange(m_NextCounterColours, {}));
                break;
            }
            const auto& messages = m_CutsceneMgr.m_Messages;
            auto label = messages.find(a[2].val.str);
            if (label == messages.end())
                return false;
            // SLUS-21590 0x3DF6C0 normalizes nonzero to countdown.
            // 0x3963A4 adds the time step only when that flag is clear.
            m_OnscreenTimer.Start(a[0].index, I(1) != 0, t.m_nOwnerId, label->second,
                                  std::exchange(m_NextCounterColours, {}));
            break;
        }
        case scm::eOperation::DisplayOnscreenCounterWithTwoNumbersPlace:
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
            auto& counter = m_Counters[a[0].index] = {};
            counter.colours = std::exchange(m_NextCounterColours, {});
            counter.owner = t.m_nOwnerId;
            counter.type = I(2);
            counter.slot = slot;
            counter.maximumIndex = a[1].index;
            counter.text = place->second + " " + label->second;
            break;
        }
        case scm::eOperation::SetOnscreenCounterDisplayMoneyValue:
            if (!m_Counters.contains(a[0].index) ||
                a[0].ptr != &m_Scripts.m_VM.m_aScriptSpace.at(a[0].index))
                return false;
            m_Counters.at(a[0].index).money = I(1) != 0;
            break;
        case scm::eOperation::SetOnscreenCounterColour:
        case scm::eOperation::SetOnscreenCounterBackgroundColour:
        {
            auto& field = d.operation == scm::eOperation::SetOnscreenCounterColour
                              ? m_NextCounterColours.colour
                              : m_NextCounterColours.background;
            field = std::array{u8(h), u8(I(1)), u8(I(2)), u8(I(3))};
            break;
        }
        case scm::eOperation::DisplayOnscreenCounterWithStringAndMaxNumber:
        case scm::eOperation::DisplayOnscreenCounterWithString:
        case scm::eOperation::DisplayNthOnscreenCounterWithString:
        {
            const int slot = d.operation == scm::eOperation::DisplayNthOnscreenCounterWithString ? I(2) : 0;
            const auto& vars = m_Scripts.m_VM.m_aScriptSpace;
            if (unsigned(a[0].index) >= vars.size() || a[0].ptr != &vars[a[0].index] || unsigned(slot) >= 4)
                return false;
            auto label = m_CutsceneMgr.m_Messages.find(a.back().val.str);
            if (label == m_CutsceneMgr.m_Messages.end())
                return false;
            std::erase_if(m_Counters, [slot](const auto& it) { return it.second.slot == slot; });
            auto& counter = m_Counters[a[0].index] = {};
            counter.colours = std::exchange(m_NextCounterColours, {});
            if (d.operation == scm::eOperation::DisplayOnscreenCounterWithStringAndMaxNumber)
                counter.maximum = I(1);
            counter.type =
                d.operation == scm::eOperation::DisplayOnscreenCounterWithStringAndMaxNumber ? I(2) : I(1);
            counter.slot = slot;
            counter.owner = t.m_nOwnerId;
            counter.text = label->second;
            break;
        }
        case scm::eOperation::UnknownCommand1382:
        {
            // SLUS 0x11D540 writes one standalone scalar at 0x489EC4. The US
            // executable has no direct reader. Keep the value available for
            // inspection and isolate it from CTimer, ped and car densities.
            m_fScriptScale0556 = h ? .1f : 1.f;
            m_nScriptScaleOwner = h ? t.m_nOwnerId : 0;
            m_Scripts.m_Log << "SCM scale 0556=" << m_fScriptScale0556 << " owner=" << m_nScriptScaleOwner << "\n";
            break;
        }
        case scm::eOperation::SwitchSecurityCamera:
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
        case scm::eOperation::SetTextBackground:
            m_TextStyle.SetFlag(tScriptText::Background, h != 0);
            break;
        case scm::eOperation::SetTextProportional:
            m_TextStyle.SetFlag(tScriptText::FixedWidth, h == 0);
            break;
        case scm::eOperation::SetTextScale:
            m_TextStyle.sx = F(0);
            m_TextStyle.sy = F(1);
            break;
        case scm::eOperation::SetTextJustify:
            m_TextStyle.SetFlag(tScriptText::Justify, h != 0);
            break;
        case scm::eOperation::SetTextRightJustify:
            m_TextStyle.SetFlag(tScriptText::Right, h != 0);
            break;
        case scm::eOperation::SetTextCentre:
            m_TextStyle.SetFlag(tScriptText::Centre, h != 0);
            break;
        case scm::eOperation::SetTextCentreSize:
            // 0x3DBD08 sets bit 2, not a float width. Both original draw
            // passes keep this flag independent of alignment and wrapping.
            m_TextStyle.SetFlag(tScriptText::CentreSize, h != 0);
            break;
        case scm::eOperation::SetScriptTextFont:
            // 0x3DDAC0 writes the low byte of the PS2 font index.
            if (u8(h) >= 4)
                return false;
            m_TextStyle.font = u8(h);
            break;
        case scm::eOperation::SetTextWrapx:
            if (!std::isfinite(F(0)))
                return false;
            m_TextStyle.wrap = std::min(F(0), 480.f);
            break;
        case scm::eOperation::SetTextColour:
            m_TextStyle.colour = {u8(h), u8(I(1)), u8(I(2)), u8(I(3))};
            break;
        case scm::eOperation::DisplayText:
        case scm::eOperation::DisplayTextWithoutHighlighting:
        case scm::eOperation::DisplayTextWithNumber:
        case scm::eOperation::DisplayTextWith2Numbers:
        {
            const auto& labels = d.operation == scm::eOperation::DisplayTextWithoutHighlighting
                                     ? m_CutsceneMgr.m_GameText
                                     : m_CutsceneMgr.m_Messages;
            const auto it = labels.find(a[2].val.str);
            if (it == labels.end() || m_DisplayText.size() >= 96)
                return false;
            // SLUS 0x255A64 initializes each line independently. A right-aligned
            // time or score must not change the alignment of the next caption.
            auto& line = m_DisplayText.emplace_back(std::exchange(m_TextStyle, tScriptText{}));
            line.x = F(0);
            line.y = F(1);
            line.text = it->second;
            for (size_t i = 3; i < a.size(); ++i)
                if (auto pos = line.text.find("~1~"); pos != std::string::npos)
                    line.text.replace(pos, 3, std::to_string(I(i)));
            break;
        }
        case scm::eOperation::ClearOnscreenCounter:
            if (!a[0].ptr)
                return false;
            m_Counters.erase(a[0].index);
            break;
        case scm::eOperation::IsPointOnScreen:
        {
            auto p = xyz(0);
            if (p.z == -100.f || p.z <= -250.f)
                p.z = Ground(p, "visibility");
            test(reinterpret_cast<bool(__thiscall*)(void*, const CVector&, float)>(sa::addr::IsSphereVisible)(
                reinterpret_cast<void*>(sa::addr::TheCamera), p, F(3)));
            break;
        }
        case scm::eOperation::DisableSplashScreenWhenMovingBetweenLevels:
            m_nDisableSplashOwner = h ? t.m_nOwnerId : 0;
            break;
        case scm::eOperation::DeletePermanentCorona:
            m_Markers.DeleteCorona(h);
            break;
        case scm::eOperation::CreatePermanentCorona:
        case scm::eOperation::DrawCorona:
        {
            const bool persistent = d.operation == scm::eOperation::CreatePermanentCorona;
            if (a.size() != (persistent ? 10u : 9u) || !(persistent ? a[9].ptr : a[0].ptr) ||
                unsigned(I(4)) >= m_apCoronaTextures.size() || unsigned(I(5)) > 2 || !std::isfinite(F(3)) ||
                !m_apCoronaTextures[I(4)])
                return false;
            auto at = ResolveScriptGround(xyz(0));
            if (persistent)
            {
                a[9].Set(m_Markers.CreateCorona(
                    {t.m_nOwnerId, at, F(3), u8(I(4)), u8(I(5)), u8(I(6)), u8(I(7)), u8(I(8))}));
                break;
            }
            // 405250 keys single-frame lights by the source variable.
            if (F(2) == -100.f || F(2) <= -250.f)
                at.z += .1f;
            return CCoronas::RegisterScriptLight(reinterpret_cast<uintptr_t>(a[0].ptr), at, F(3),
                                                 m_apCoronaTextures[I(4)], u8(I(5)), u8(I(6)), u8(I(7)), u8(I(8)));
        }
        case scm::eOperation::SwitchDollarParticle:
            if (!m_DollarParticle.SetEnabled(h != 0, m_pDollarRaster))
                return false;
            m_nDollarOwner = h ? t.m_nOwnerId : 0;
            break;
        case scm::eOperation::UnknownCommand3842:
            // SLUS 0x11D488 takes an unsigned count, two vectors and spread.
            return m_DollarParticle.Emit(static_cast<u8>(h), xyz(1), xyz(4), F(7));
        case scm::eOperation::SwitchRubbish:
            return m_Rubbish.SetVisibility(h != 0, !IsVcs());
        case scm::eOperation::UnknownPadCommand52a7:
            test((*reinterpret_cast<const uint16_t*>(sa::addr::ControlsDisabled) & 0x20) != 0);
            break;
        case scm::eOperation::IsThisVehicleAPlane:
        case scm::eOperation::IsThisVehicleABike:
        case scm::eOperation::IsThisVehicleAHeli:
        case scm::eOperation::IsBoat:
        case scm::eOperation::IsCarArmedWithAnyBomb:
        {
            auto vehicle =
                IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!vehicle)
            {
                test(false);
                break;
            }
            int type = *reinterpret_cast<int*>(vehicle + sa::addr::VehicleType);
            if (d.operation == scm::eOperation::IsCarArmedWithAnyBomb)
                test((vehicle[sa::addr::VehicleBombFlags] & 7) != 0);
            else if (d.operation == scm::eOperation::IsThisVehicleABike)
                test(type == 9 || type == 10);
            else if (d.operation == scm::eOperation::IsThisVehicleAPlane)
                test(type == 4 || type == 8);
            else if (d.operation == scm::eOperation::IsThisVehicleAHeli)
                test(type == 3 || type == 7);
            else
                test(CBoat::IsBoat(vehicle));
            break;
        }
        case scm::eOperation::TaxiPickup:
        case scm::eOperation::SetRestartMissionTaxiStart:
            // The US script registers up to sixteen independent pickup sites.
            if (m_TaxiStarts.size() < 16)
                m_TaxiStarts.push_back({xyz(0), F(3)});
            if (IsLcs())
                m_Scripts.m_Log << "SESSION taxiPickups=" << m_TaxiStarts.size() << "\n";
            break;
        case scm::eOperation::TaxiDestination:
        case scm::eOperation::SetRestartMissionTaxiDestination:
            m_TaxiDestination = tTaxiStop{xyz(0), F(3)};
            break;
        case scm::eOperation::DoesShortcutTaxiExist:
            test(DoesShortcutTaxiExist());
            break;
        case scm::eOperation::ClearTaxiShortcut:
            ClearShortcutTaxi();
            m_bTaxiRestartPending = false;
            m_TaxiDestination.reset();
            break;
        case scm::eOperation::VcsClearTaxiShortcut:
            m_TaxiDestination.reset();
            break;
        case scm::eOperation::SetClockEvent:
            // The PS2 scheduler keeps the active event unless explicitly cleared.
            if (!m_ClockEvent.event || !I(2))
                m_ClockEvent = {u8(h), u8(I(1)), uint16_t(I(2)), false};
            break;
        case scm::eOperation::VcsSwitchWorldProcessing:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_WORLD_PROCESSING, int(!h));
            break;
        case scm::eOperation::UseTextCommands:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_USE_TEXT_COMMANDS, h);
            break;
        case scm::eOperation::IsDeveloperFlagActive:
            test(m_bDeveloperFlag);
            break;
        case scm::eOperation::SetDeveloperFlag:
            // 0x333FA0 writes the same shared flag read at 0x333F10.
            m_bDeveloperFlag = h != 0;
            break;
        case scm::eOperation::IsWantedLevelGreater:
            if (!IsScriptPlayer(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_WANTED_LEVEL_GREATER, m_Player.m_nPlayer, I(1)));
            break;
        case scm::eOperation::HasPlayerBeenArrested:
            // SLUS 0x2D2D80 resolves the player info record, not an arrest task.
            if (IsVcs())
            {
                if (!m_Player.m_bSpawned || h != m_Player.m_nActor)
                    return false;
                test(IsRestartingAfterArrest());
            }
            else
                test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ARRESTED, h));
            break;
        case scm::eOperation::IsCharHealthGreater:
        case scm::eOperation::IsArmourHealthGreater:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::IsCharHealthGreater
                                              ? sa::COMMAND_GET_CHAR_HEALTH
                                              : sa::COMMAND_GET_CHAR_ARMOUR,
                                          h, sa::tScriptOutput{0});
            test(m_ScriptEngine.GetResult() > I(1));
            break;
        case scm::eOperation::IsCharOnFoot:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_FOOT, h));
            break;
        case scm::eOperation::IsCurrentCharWeapon:
            if (!IsPedValid(h))
                return false;
            test(m_ModelInfo.WeaponSource(h, CurrentWeaponType(h)) == I(1));
            break;
        case scm::eOperation::IsPlayerUsingFirstPersonCamera:
            // LCS takes the player slot. VCS passes the actor handle.
            if (h != (IsLcs() ? m_Player.m_nPlayer : m_Player.m_nActor))
                return false;
            test(reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::Using1stPersonWeaponMode)(
                reinterpret_cast<void*>(sa::addr::TheCamera)));
            break;
        case scm::eOperation::IsCharHoldingSniper:
        {
            if (!IsPedValid(h))
                return false;
            // SLUS 0x2D5D50 requires the scoped camera as well as an active rifle.
            const int index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3)
                return false;
            const auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, h, sa::tScriptOutput{0});
            const int weapon = m_ModelInfo.WeaponSource(h, m_ScriptEngine.GetResult());
            test(mode == 7 && (weapon == 30 || weapon == 31));
            break;
        }
        case scm::eOperation::IsLineOfSightClear:
        {
            // SLUS 0x391C24 calls ProcessLineOfSight with the see-through flag
            // first in SCM. Its predicate is a hit (fraction < 1 at 0x19189C).
            // 8555 applies the script NOT bit to that result exactly once.
            const auto clear =
                reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool, bool, bool,
                                                bool)>(sa::addr::GetIsLineOfSightClear);
            test(!clear(xyz(0), xyz(3), I(7), I(8), I(9), I(10), I(11), I(6), false));
            break;
        }
        case scm::eOperation::GetRandomCarOfTypeInArea:
        {
            int model = I(4) < 0 ? -1 : m_ModelInfo.GetModelId(I(4));
            if ((model < 0 && I(4) >= 0) || !a[5].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA, F(0), F(1), F(2), F(3),
                                          model, sa::tScriptOutput{0});
            int car = m_ScriptEngine.GetResult();
            if (car <= 0 || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car))
                car = -1;
            if (car > 0 && !m_Vehicles.m_Cars.Contains(car))
                m_Vehicles.m_Cars.Register(car, t.m_nOwnerId);
            a[5].Set(car);
            break;
        }
        case scm::eOperation::VcsSetAreaVisible:
        {
            // SLUS-21590 0x1E31A8 stores a mode, not an IPL area identifier.
            // Only world transitions and cutscene assets select the SA area.
            m_nVisibilityMode = h;
            m_Scripts.m_Log << "VISIBILITY mode=" << m_nVisibilityMode
                            << " area=" << (m_CutsceneMgr.m_bPlaying ? m_CutsceneMgr.m_nSceneArea : m_nArea)
                            << "\n";
            break;
        }
        case scm::eOperation::SwitchRoadsOn:
        case scm::eOperation::SwitchPedRoadsOn:
        case scm::eOperation::SwitchRoadsOff:
        case scm::eOperation::SwitchPedRoadsOff:
            m_PathFind.SwitchRoads({F(0), F(1), F(2)}, {F(3), F(4), F(5)},
                                   d.operation == scm::eOperation::SwitchPedRoadsOn ||
                                       d.operation == scm::eOperation::SwitchPedRoadsOff,
                                   d.operation == scm::eOperation::SwitchRoadsOff ||
                                       d.operation == scm::eOperation::SwitchPedRoadsOff);
            m_Population.m_Traffic.SyncClosures(m_PathFind, m_Zones.m_bGenerateBoats);
            break;
        case scm::eOperation::ClearAreaOfCars:
        case scm::eOperation::ClearAreaOfChars:
        {
            const auto op = d.operation == scm::eOperation::ClearAreaOfCars ? sa::COMMAND_CLEAR_AREA_OF_CARS
                                                                            : sa::COMMAND_CLEAR_AREA_OF_CHARS;
            m_ScriptEngine.ExecuteCommand(op, F(0), F(1), F(2), F(3), F(4), F(5));
            break;
        }
        case scm::eOperation::FreezeCarPosition:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, h, I(1));
            break;
        case scm::eOperation::IsPlayerShootingInArea:
        {
            // SLUS-21590 004158B0 takes a ped handle. SLUS-21423 takes a player index.
            if (!IsVcs() && !IsScriptPlayer(h))
                return false;
            const int ped = IsVcs() ? h : m_Player.m_nActor;
            if (!IsPedValid(ped))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING_IN_AREA, ped, std::min(F(1), F(3)),
                                               std::min(F(2), F(4)), std::max(F(1), F(3)), std::max(F(2), F(4)),
                                               I(5)));
            break;
        }
        case scm::eOperation::IsCharTargettingChar:
        case scm::eOperation::GetCharCharIsTargetting:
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
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_TARGETTING_CHAR, m_Player.m_nPlayer,
                                                      ped))
                    {
                        target = ped;
                        break;
                    }
            }
            if (d.operation == scm::eOperation::GetCharCharIsTargetting)
                a[1].Set(target);
            else
                test(target >= 0 && target == I(1) && IsPedValid(target));
            break;
        }
        case scm::eOperation::IsCharTouchingObject:
            // Both commands test the occupied vehicle when the ped is seated.
            test(IsPedValid(h) && IsObjectValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_TOUCHING_OBJECT, h, I(1)));
            break;
        case scm::eOperation::IsCharTouchingVehicle:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_TOUCHING_VEHICLE, h, I(1)));
            break;
        case scm::eOperation::HasCharBeenDamagedByCar:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CAR, h, I(1)));
            break;
        case scm::eOperation::HasCarBeenDamagedByCar:
            test(IsVehicleValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CAR_BEEN_DAMAGED_BY_CAR, h, I(1)));
            break;
        case scm::eOperation::HasCharBeenDamagedByChar:
        case scm::eOperation::HasCarBeenDamagedByChar:
        {
            bool ped = d.operation == scm::eOperation::HasCharBeenDamagedByChar;
            test((ped ? IsPedValid(h) : IsVehicleValid(h)) && IsPedValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(ped ? sa::COMMAND_HAS_CHAR_BEEN_DAMAGED_BY_CHAR
                                                   : sa::COMMAND_HAS_CAR_BEEN_DAMAGED_BY_CHAR,
                                               h, I(1)));
            break;
        }
        case scm::eOperation::SwitchStreaming:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_STREAMING, h);
            break;
        case scm::eOperation::SetRadarZoom:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_RADAR_ZOOM, h);
            break;
        case scm::eOperation::UnknownRadarCommand1835:
        {
            if (!m_Player.m_bSpawned || !std::isfinite(F(0)))
                return false;
            const auto centre = m_RadarAnchor.value_or(GetPosition(m_Player.m_nActor));
            const auto count = m_Markers.MarkExteriorBlips(centre, F(0));
            m_Scripts.m_Log << "RADAR exterior radius=" << F(0) << " marked=" << count << "\n";
            break;
        }
        case scm::eOperation::UnknownCommand5721:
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
        case scm::eOperation::SwitchEmergencyServices:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_EMERGENCY_SERVICES, h);
            break;
        case scm::eOperation::AddHospitalRestart:
        case scm::eOperation::AddPoliceRestart:
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::AddHospitalRestart
                                              ? sa::COMMAND_ADD_HOSPITAL_RESTART
                                              : sa::COMMAND_ADD_POLICE_RESTART,
                                          F(0), F(1), F(2), F(3), 0);
            break;
        case scm::eOperation::StartKillFrenzy:
        {
            using namespace sa::addr;
            const int actor = m_Player.m_nActor;
            if (!IsPedValid(actor) || reinterpret_cast<bool(__cdecl*)()>(FrenzyOnGoing)())
                return false;
            UpdateFrenzy(false);
            const auto& messages = m_CutsceneMgr.m_Messages;
            const auto label = messages.find(a[0].val.str);
            // The original MAIN table has no entry for the empty caption.
            if (label == messages.end() && a[0].val.str != "BLANK")
                return false;
            std::array<int, 4> targets{};
            for (int i = 0; i < 4; ++i)
            {
                const int id = I(i + 4);
                // Both games use negative target categories, not SCM model slots.
                targets[i] = id < 0 ? id : m_ModelInfo.GetModelId(id);
                if (id < -3 || (id >= 0 && targets[i] < 0))
                    return false;
            }
            const int source = I(1);
            const int weapon = source >= 42 ? CWeapon::DamageType(source) : resolveWeapon(source);
            if (weapon < 0)
                return false;
            // SLUS 0x2AA4DC equips the drive-by SMG for damage type 45.
            const int equipped = source == 45 ? 25 : source;
            if (equipped > 0 && equipped < 40)
            {
                const int type = resolveWeapon(equipped);
                if (type < 0)
                    return false;
                const auto* info = reinterpret_cast<const u8*(__cdecl*)(int, int)>(GetWeaponInfo)(type, 1);
                if (!info)
                    return false;
                const int slot = *reinterpret_cast<const int*>(info + WeaponSlot);
                if (const auto* item = m_ModelInfo.m_Elements.Find({eElement::Weapon, actor, slot}))
                    m_InterruptedWeapon = *item;
            }
            m_FrenzyMessage.emplace(label == messages.end() ? "" : label->second);
            using Start = void(__cdecl*)(int, int, uint16_t, int, const char*, int, int, int, bool, bool);
            reinterpret_cast<Start>(StartFrenzy)(weapon, I(2), uint16_t(I(3)), targets[0], m_FrenzyMessage->c_str(),
                                                 targets[1], targets[2], targets[3], I(8) != 0, false);
            if (equipped > 0 && equipped < 40)
                m_ModelInfo.RecordWeapon(actor, CWeapon::ToNative(equipped), equipped);
            break;
        }
        case scm::eOperation::GetProgressPercentage:
        case scm::eOperation::ReadKillFrenzyStatus:
            if (!a[0].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::GetProgressPercentage
                                              ? sa::COMMAND_GET_PROGRESS_PERCENTAGE
                                              : sa::COMMAND_READ_KILL_FRENZY_STATUS,
                                          sa::tScriptOutput{0});
            a[0].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::AreAnyCarCheatsActivated:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_ARE_ANY_CAR_CHEATS_ACTIVATED));
            break;
        case scm::eOperation::GetNumOfModelsKilledByPlayer:
        {
            int model = m_ModelInfo.GetModelId(h);
            if (!a[1].ptr || model < 0 || !m_Player.m_bSpawned)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_NUM_OF_MODELS_KILLED_BY_PLAYER, m_Player.m_nPlayer,
                                          model, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        }
        case scm::eOperation::ResetNumOfModelsKilledByPlayer:
            if (!m_Player.m_bSpawned)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESET_NUM_OF_MODELS_KILLED_BY_PLAYER, m_Player.m_nPlayer);
            break;
        case scm::eOperation::VcsIsCharInModel:
        {
            int model = m_ModelInfo.GetModelId(I(1));
            if (model < 400)
                return false;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_MODEL, h, model));
            break;
        }
        case scm::eOperation::IsCharInAnyBoat:
        case scm::eOperation::IsCharSittingInAnyCar:
        case scm::eOperation::IsCharInFlyingVehicle:
        {
            auto op = d.operation == scm::eOperation::IsCharInAnyBoat ? sa::COMMAND_IS_CHAR_IN_ANY_BOAT
                      : d.operation == scm::eOperation::IsCharInFlyingVehicle
                          ? sa::COMMAND_IS_CHAR_IN_FLYING_VEHICLE
                          : sa::COMMAND_IS_CHAR_SITTING_IN_ANY_CAR;
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(op, h));
            break;
        }
        case scm::eOperation::IsAreaOccupied:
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
            using Query = void(__cdecl*)(const CVector&, const CVector&, int16_t*, int16_t, void**, bool, bool,
                                         bool, bool, bool);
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
        case scm::eOperation::AddSetPiece:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SET_PIECE, h, F(1), F(2), F(3), F(4), F(5), F(6), F(7),
                                          F(8), F(9), F(10), F(11), F(12));
            break;
        case scm::eOperation::GetWheelieStats:
            if (!IsScriptPlayer(h) || a.size() != 7 ||
                !std::all_of(a.begin() + 1, a.end(), [](auto& arg) { return arg.ptr != nullptr; }))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_WHEELIE_STATS, m_Player.m_nPlayer, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2}, sa::tScriptOutput{3},
                                          sa::tScriptOutput{4}, sa::tScriptOutput{5});
            for (unsigned i = 1; i <= 6; i++)
                a[i].Set(m_ScriptEngine.GetResult(i - 1));
            break;
        case scm::eOperation::CreateProtectionPickup:
        {
            const auto model = *reinterpret_cast<const uint16_t*>(sa::addr::RevenuePickupModel);
            if (!a[5].ptr || model == UINT16_MAX || I(3) < 0 || unsigned(I(4)) > UINT16_MAX)
                return false;
            constexpr u8 assetRevenue = 16;
            const auto pickup = CreateNativePickup(pickupAt(0), model, assetRevenue, I(3), I(4));
            if (pickup <= 0)
                return false;
            m_Pickups.Register(pickup, t.m_nOwnerId);
            m_ModelInfo.m_Elements.Bind({eElement::Pickup, pickup}, int(d.op), model);
            a[5].Set(pickup);
            break;
        }
        case scm::eOperation::GetWeaponTypeForPickupInArea:
        {
            if (!a[4].ptr)
                return false;
            const auto at = xyz(0);
            int weapon = -1;
            const auto* pool = reinterpret_cast<const sa::tPickup*>(sa::addr::PickupArray);
            // SLUS-21423 0x250084 scans live pickup objects in ascending order.
            for (unsigned i = 0; i < sa::addr::PickupCount; ++i)
            {
                const auto& p = pool[i];
                const CVector pos{p.x / 8.f, p.y / 8.f, p.z / 8.f};
                if (!p.type || !p.object || (at - pos).GetLength() >= F(3))
                    continue;
                weapon = -1;
                const int model = *reinterpret_cast<const uint16_t*>(p.object + sa::addr::EntityModelOffset);
                for (const auto& [id, source] : m_ModelInfo.m_SourceWeapons)
                    if (source.model >= 0 && (m_ModelInfo.WeaponVisual(id) == model ||
                                              m_ModelInfo.GetPickupModel(source.model) == p.model))
                    {
                        weapon = id;
                        break;
                    }
            }
            a[4].Set(weapon);
            break;
        }
        case scm::eOperation::CreateMoneyPickup:
        {
            if (!a.at(4).ptr)
                return false;
            auto at = pickupAt(0);
            int pickup;
            if (HasExplicitHeight(at))
            {
                constexpr u8 money = 8;
                pickup = CreateNativePickup(at, *reinterpret_cast<const uint16_t*>(sa::addr::MoneyPickupModel),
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
            const int cash = *reinterpret_cast<const uint16_t*>(sa::addr::MoneyPickupModel);
            m_ModelInfo.m_Elements.Bind({eElement::Pickup, pickup}, int(d.op), cash);
            m_StreetPickups.erase(pickup);
            break;
        }
        case scm::eOperation::VcsCreatePickup:
        case scm::eOperation::VcsCreatePickupWithAmmo:
        {
            const bool ammo = d.operation == scm::eOperation::VcsCreatePickupWithAmmo;
            const int model = m_ModelInfo.GetPickupModel(h), type = I(1);
            if (!a.back().ptr || model < 0 || (type != 11 && type != 3))
                return false;
            auto at = pickupAt(ammo ? 3 : 2);
            // VCS street pickups use type 11. On SA this is PICKUP_ON_STREET (2).
            int kind = type == 11 ? 2 : 3;
            int id;
            if (HasExplicitHeight(at))
                id = CreateNativePickup(at, model, u8(kind), ammo ? I(2) : 0);
            else
            {
                if (ammo)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP_WITH_AMMO, model, kind, I(2), at.x,
                                                  at.y, at.z, sa::tScriptOutput{0});
                else
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP, model, kind, at.x, at.y, at.z,
                                                  sa::tScriptOutput{0});
                id = m_ScriptEngine.GetResult();
            }
            Require(id > 0, "pickup allocation");
            a.back().Set(id);
            m_Pickups.Register(id, t.m_nOwnerId);
            m_ModelInfo.m_Elements.Bind({eElement::Pickup, id}, h, model);
            if (kind == 2)
                m_StreetPickups.insert(id);
            else
                m_StreetPickups.erase(id);
            if (model == m_ModelInfo.GetPickupModel(m_ModelInfo.m_nSaveModel))
            {
                m_SavePickups[id] = {at, m_nArea};
                m_Scripts.m_Log << "SAVE pickup id=" << id << " area=" << m_nArea << " pos=" << at.x << "," << at.y
                                << "," << at.z << "\n"
                                << std::flush;
            }
            break;
        }
        case scm::eOperation::IsAnyPickupAtCoords:
        {
            // VCS 0x2D8054 checks type and strict 3D distance, even while
            // waiting for regeneration. SA 048C lacks the radius operand.
            const auto entries = reinterpret_cast<const sa::tPickup*>(sa::addr::PickupArray);
            const auto center = xyz(0);
            const float radius = F(3);
            test(std::any_of(entries, entries + sa::addr::PickupCount,
                             [&](const sa::tPickup& item)
                             {
                                 const CVector point{item.x / 8.f, item.y / 8.f, item.z / 8.f};
                                 return item.type != 0 && (point - center).GetLength() < radius;
                             }));
            break;
        }
        case scm::eOperation::VcsHasPickupBeenCollected:
        case scm::eOperation::VcsRemovePickup:
        {
            bool collected = false;
            if (d.operation == scm::eOperation::VcsHasPickupBeenCollected)
            {
                ObservePickupRewards();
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
                                << "\n"
                                << std::flush;
            break;
        }
        case scm::eOperation::SetAllCarsCanBeDamaged:
            reinterpret_cast<void(__cdecl*)(bool)>(sa::addr::SetAllCarsCanBeDamaged)(h != 0);
            break;
        case scm::eOperation::BurstCarTyre:
        case scm::eOperation::ArmCarWithBomb:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::BurstCarTyre ? sa::COMMAND_BURST_CAR_TYRE
                                                                                      : sa::COMMAND_ARM_CAR_WITH_BOMB,
                                          h, I(1));
            break;
        case scm::eOperation::SetFreeBombShopTo:
            *reinterpret_cast<u8*>(sa::addr::BombsAreFree) = h != 0;
            break;
        case scm::eOperation::DisarmCarBomb:
        {
            // SA 1.0 leaves 059B unused. Stories clears the bomb type and its
            // installer but keeps the detonator and any unrelated vehicle flags.
            auto* car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car)
                return false;
            auto& flags = car[sa::addr::VehicleBombFlags];
            if (flags & 7)
            {
                flags &= ~7u;
                auto& installer = *reinterpret_cast<void**>(car + sa::addr::VehicleBombInstaller);
                if (installer)
                {
                    reinterpret_cast<void(__thiscall*)(void*, void**)>(sa::addr::CleanUpOldReference)(installer,
                                                                                                      &installer);
                    installer = nullptr;
                }
            }
            break;
        }
        case scm::eOperation::IsCarArmedWithBomb:
        {
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            test(car && (car[sa::addr::VehicleBombFlags] & 7) == I(1));
            break;
        }
        case scm::eOperation::GetPickupValue:
        case scm::eOperation::SetPickupValue:
        {
            auto* pickup = m_Pickups.Contains(h) ? sa::tPickup::Resolve(h) : nullptr;
            if (d.operation == scm::eOperation::GetPickupValue)
                a[1].Set(scm::SCRIPT_VAR::FromFloat(pickup ? pickup->revenue : 0.f));
            else if (pickup)
                const_cast<sa::tPickup*>(pickup)->revenue = F(1);
            break;
        }
        case scm::eOperation::ActivateSaveMenu:
            m_bSavePending = true;
            m_Scripts.m_Log << "SAVE activate " << Describe(t, d) << "\n" << std::flush;
            break;
        case scm::eOperation::HasSaveGameFinished:
            test(!m_bSavePending);
            break;
        case scm::eOperation::GetCharWeaponInSlot:
        {
            // Both PS2 commands index ten one-based inventory slots. SA
            // stores SMGs, throwables and heavy weapons in different slots.
            using namespace sa::addr;
            if (!IsPedValid(h) || I(1) < 1 || I(1) > 10)
                return false;
            const auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(GetPed)(h);
            if (!ped)
                return false;
            // LCS CPickups::ModelForWeapon reads weapon.dat even for
            // WEAPONTYPE_UNARMED. Zero is a different model (the player).
            int weapon = 0, ammo = 0, model = IsVcs() ? 0 : m_ModelInfo.m_SourceWeapons.at(0).model;
            for (int slot = 0; slot < 13; ++slot)
            {
                const auto gun = ped + PedWeapons + slot * WeaponSize;
                const int type = *reinterpret_cast<const int*>(gun);
                if (!type)
                    continue;
                const int source = m_ModelInfo.WeaponSource(h, type, slot);
                const auto def = m_ModelInfo.m_SourceWeapons.find(source);
                if (def == m_ModelInfo.m_SourceWeapons.end() || def->second.slot != I(1) - 1)
                    continue;
                weapon = source;
                ammo = *reinterpret_cast<const int*>(gun + WeaponTotalAmmo);
                model = def->second.model;
                if (slot == ped[PedActiveWeaponSlot])
                    break;
            }
            a[2].Set(weapon);
            a[3].Set(ammo);
            a[4].Set(model);
            break;
        }
        case scm::eOperation::FreezeCharPosition:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CHAR_POSITION, h, I(1));
            if (IsLcs())
            {
                auto& height = m_Peds.m_State[h].frozenHeight;
                if (!I(1))
                    height.reset();
                else if (!height)
                    height = GetPosition(h).z;
            }
            break;
        case scm::eOperation::GetCharArmour:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, h, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::AddArmourToChar:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_ARMOUR_TO_CHAR, h, I(1));
            break;
        case scm::eOperation::UnknownPadCommand7421:
            m_Player.m_fPadParamCC = F(0);
            m_Player.m_fPadParamD0 = F(1);
            break;
        case scm::eOperation::UnknownPlayerSetCommand1631:
        {
            if (h != m_Player.m_nActor || !IsPedValid(h))
                return false;
            auto& flags = m_Peds.m_State[h].playerFlags;
            constexpr uint64_t mask = uint64_t(1) << 52;
            flags = (flags & ~mask) | (I(1) & 1 ? mask : 0);
            break;
        }
        case scm::eOperation::UnknownPlayerSetDrunkDelay:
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
        case scm::eOperation::SetTimeScale:
            if (!std::isfinite(F(0)) || F(0) < 0.f)
                return false;
            if (m_fPreviousTimeScale < 0.f)
                m_fPreviousTimeScale = *reinterpret_cast<const float*>(sa::addr::TimeScale);
            m_nTimeScaleOwner = t.m_nOwnerId;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_SCALE, F(0));
            break;
        case scm::eOperation::FreezeTime:
            m_bFreezeClock = h != 0;
            break;
        case scm::eOperation::SetObjectVelocity:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_VELOCITY, h, F(1), F(2), F(3));
            break;
        case scm::eOperation::SetObjectCollision:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COLLISION, h, I(1));
            break;
        case scm::eOperation::ClearArea:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_AREA, F(0), F(1), F(2), F(3), I(4));
            break;
        case scm::eOperation::GetNumberOfWeaponsToReturnToPlayer:
            if (!a[0].ptr || a[0].ptr == &m_Scripts.m_VM.m_Invalid)
                return false;
            a[0].Set(m_PlayerRules.WeaponsToReturn());
            break;
        case scm::eOperation::ReturnPlayerWeapons:
            return m_PlayerRules.ReturnWeapons(*this);
        case scm::eOperation::RemoveAllCharWeapons:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ALL_CHAR_WEAPONS, h);
            m_ModelInfo.m_Elements.ReleaseInventory(h);
            break;
        case scm::eOperation::HasCharGotWeapon:
        {
            if (!IsPedValid(h))
                return false;
            int w = resolveWeapon(I(1));
            if (w < 0)
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CHAR_GOT_WEAPON, h, w) &&
                 m_ModelInfo.WeaponSource(h, w) == I(1));
            break;
        }
        case scm::eOperation::GetHashKey:
            // SLUS-21590 0x21B7A0 receives the hash already compiled into SCM.
            a.at(1).Set(h);
            break;
        case scm::eOperation::GetEmpireFromBuilding:
        case scm::eOperation::UnknownEmpireCommand6726:
        case scm::eOperation::UnknownEmpireCommand8382:
        case scm::eOperation::UnknownEmpireCommand9726:
        case scm::eOperation::UnknownEmpireCommand83f8:
            return m_Buildings.ProcessCommand(d, m_States);
        case scm::eOperation::UnknownEnableBuildingSwapForModel:
            return SetSwap(u32(h), I(1));
        case scm::eOperation::UnknownCommand7395:
        case scm::eOperation::UnknownGetCoordsCommand8316:
        {
            const auto state = m_States.find(u32(h));
            auto it = state == m_States.end() ? m_Rooms.end() : m_Rooms.find(*state);
            if (it == m_Rooms.end())
            {
                // The original building query (0x23D1F0) returns zero bounds on
                // a miss, including the unset transient key after a save load.
                a[1].Set(scm::SCRIPT_VAR::FromFloat(0.f));
                if (d.operation == scm::eOperation::UnknownGetCoordsCommand8316)
                {
                    a[2].Set(scm::SCRIPT_VAR::FromFloat(0.f));
                    a[3].Set(scm::SCRIPT_VAR::FromFloat(0.f));
                }
                break;
            }
            const auto& room = it->second;
            if (d.operation == scm::eOperation::UnknownCommand7395)
                a[1].Set(scm::SCRIPT_VAR::FromFloat(room.radius));
            else
            {
                a[1].Set(scm::SCRIPT_VAR::FromFloat(room.center.x));
                a[2].Set(scm::SCRIPT_VAR::FromFloat(room.center.y));
                a[3].Set(scm::SCRIPT_VAR::FromFloat(room.center.z));
            }
            break;
        }
        case scm::eOperation::GetGroundZFor3dCoord:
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
        case scm::eOperation::GetNumberOfDaysPassed:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_INT_STAT, sa::addr::StatDaysPassed,
                                          sa::tScriptOutput{0});
            a[0].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::SetLargestEarningFromEmpireBuilding:
            // 0x18627C uses an unsigned maximum. Payment itself is a separate SCM instruction.
            m_Player.m_nLargestEmpireEarning = std::max(m_Player.m_nLargestEmpireEarning, u32(h));
            break;
        case scm::eOperation::AddMoneyEarntFromEmpireBuilding:
            m_Player.m_nEmpireEarnings += u32(h);
            break;
        case scm::eOperation::GetGameTimer:
            a[0].Set((i32)m_Scripts.m_VM.m_nClock);
            break;
        case scm::eOperation::GetPadState:
        {
            if (a.size() != 2 || !a[1].ptr || a[1].ptr == &m_Scripts.m_VM.m_Invalid)
                return false;
            if (!IsVcs() && (h == 1 || h == 22))
            {
                const auto read = h == 1 ? sa::addr::GetBrake : sa::addr::GetAccelerate;
                a[1].Set(int(reinterpret_cast<int16_t(__thiscall*)(const void*)>(read)(
                    reinterpret_cast<const void*>(sa::addr::PadState))));
                break;
            }
            if (IsLcs() && (h == 8 || h == 9))
            {
                // SLUS-21423 0x171310 / 0x171388 use the current sample.
                // Unlike VCS there is no first-frame or release suppression.
                const auto pad = sa::tPadSnapshot::Capture();
                const bool locked = *reinterpret_cast<const uint16_t*>(sa::addr::ControlsDisabled) != 0;
                const bool left = pad.current[5] != 0, right = pad.current[7] != 0;
                a[1].Set(int(!locked && left != right && (h == 8 ? left : right)));
                break;
            }
            if (IsLcs() && h == 14)
            {
                // 0x1715F0 returns a boolean for held vehicle fire, including
                // the alternate SA binding. Releasing fire ends the throw.
                const auto held = reinterpret_cast<int16_t(__thiscall*)(const void*)>(sa::addr::GetCarGunFired)(
                    reinterpret_cast<const void*>(sa::addr::PadState));
                a[1].Set(int(held != 0));
                break;
            }
            if (!IsVcs() && h >= 38 && h <= 43)
            {
                a[1].Set(int(sa::tPadSnapshot::Capture().ReadLcsMenu(
                    h, reinterpret_cast<const int16_t*>(sa::addr::NewStandardKeys),
                    reinterpret_cast<const int16_t*>(sa::addr::OldStandardKeys))));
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
            // Both titles poll the held TOGGLE_SUBMISSIONS control until release.
            if (!IsVcs() && h != 0 && (h < 38 || h > 44))
                return false;
            const auto pad = sa::tPadSnapshot::Capture();
            const bool locked = *reinterpret_cast<const uint16_t*>(sa::addr::ControlsDisabled) != 0;
            const auto value = pad.ReadVcsAction(h, locked);
            if (!value)
                return false;
            if (h != 44)
            {
                a[1].Set(*value);
                break;
            }
            // Both Stories games read the Cross edge for action 44.
            // LCS GetSkipCutscene returns the boolean GetCrossJustDown().
            m_bPadRead = true;
            a[1].Set(int(*value || m_bPadPressed));
            if (m_bPadPressed && m_bSkipPending)
            {
                m_bSkipPending = false;
                m_Scripts.m_Log << "SKIP pad44 " << Describe(t, d) << "\n" << std::flush;
            }
            break;
        }
        case scm::eOperation::RequestModelName:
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
        case scm::eOperation::RequestModel:
        case scm::eOperation::HasModelLoaded:
        case scm::eOperation::MarkModelAsNoLongerNeeded:
        {
            int id = ResolveScriptModel(h);
            if (!IsVcs() && id < 0 && h != 0)
            {
                const auto& bindings = CGameResources::Active().m_Bindings;
                int source = h;
                if (h < 0)
                {
                    const auto& name = m_Scripts.m_VM.m_Image.GetModelName(h);
                    // A physical map model can also have a separate script object.
                    // Prefer the slot CREATE_OBJECT uses when both exist.
                    id = m_Buildings.FindBuildingModel(name);
                    source = id >= 0 ? bindings.PlacementSource(id) : m_ModelInfo.Store().FindModel(name);
                }
                if (auto it = bindings.m_WeaponModels.find(source); it != bindings.m_WeaponModels.end())
                    id = it->second;
                else if (auto it = bindings.m_Models.find(source); it != bindings.m_Models.end())
                    id = it->second;
            }
            if (id < 0)
                return false;
            if (d.operation == scm::eOperation::HasModelLoaded)
                test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id));
            else if (d.operation == scm::eOperation::RequestModel)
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
        case scm::eOperation::UnknownPlayerCommand832d:
            return IsPedValid(m_Player.m_nActor) && CWeapon::SetActiveClip(m_Player.m_nActor, h);
        case scm::eOperation::SetCharAmmo:
        case scm::eOperation::GetAmmoInCharWeapon:
        case scm::eOperation::SetCurrentCharWeapon:
        case scm::eOperation::GiveWeaponToChar:
        {
            if (!IsPedValid(h))
                return false;
            if (d.operation == scm::eOperation::GiveWeaponToChar && !I(1))
                break;
            // Inventory queries must not stream every weapon model during a save.
            const int w = d.operation == scm::eOperation::GetAmmoInCharWeapon
                              ? (IsVcs() ? CWeapon::ToNative(I(1)) : CWeapon::FromLiberty(I(1)))
                              : resolveWeapon(I(1));
            if (w < 0)
                return false;
            if (d.operation == scm::eOperation::GetAmmoInCharWeapon)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_AMMO_IN_CHAR_WEAPON, h, w, sa::tScriptOutput{0});
                a[2].Set(m_ModelInfo.WeaponSource(h, w) == I(1) ? m_ScriptEngine.GetResult() : 0);
            }
            else if (d.operation == scm::eOperation::SetCharAmmo)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AMMO, h, w, I(2));
                if (w > 0 && I(2) > 0)
                    m_ModelInfo.RecordWeapon(h, w, I(1));
            }
            else if (d.operation == scm::eOperation::SetCurrentCharWeapon)
            {
                CWeapon::SetCurrent(m_ScriptEngine, h, w);
                if (w > 0 && m_ModelInfo.WeaponSource(h, w) == I(1))
                    m_ModelInfo.RefreshWeapon(h, I(1));
            }
            else
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, h, w, std::min(9999, I(2)));
                if (m_ModelInfo.RecordWeapon(h, w, I(1)) < 0)
                    return false;
                m_ModelInfo.RefreshWeapon(h, I(1));
            }
            break;
        }
        case scm::eOperation::StoreCarCharIsIn:
        case scm::eOperation::StoreCarCharIsInNoSave:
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
                m_Vehicles.m_Cars.Register(
                    car,
                    d.operation == scm::eOperation::StoreCarCharIsIn && t.m_bMissionScoped ? t.m_nOwnerId : 0);
            a[1].Set(car);
            break;
        }
        case scm::eOperation::GetDistanceBetweenCoords2d:
            a[4].Set(scm::SCRIPT_VAR::FromFloat(std::hypot(F(0) - F(2), F(1) - F(3))));
            break;
        case scm::eOperation::IsCharOnAnyBike:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_ANY_BIKE, h));
            break;
        case scm::eOperation::IsPlayerControlOn:
        {
            if (h != m_Player.m_nActor || !IsPedValid(h))
                return false;
            // SLUS-21590 0x2D3A40 reads the player's ped state, health and
            // airborne flags. The driving state (0x37 in 0x418398) is accepted
            // even while 0107 temporarily locks pad input for a button release.
            const auto actor = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!actor)
                return false;
            constexpr int jump = 41, evadeDive = 45, driving = 50, openDoor = 53, exitCar = 61;
            const auto state = *reinterpret_cast<const int*>(actor + sa::addr::PedState);
            const bool transitioning = (state >= jump && state <= evadeDive) ||
                                       (state >= openDoor && state <= exitCar);
            test(state == driving ||
                 (!transitioning && *reinterpret_cast<const float*>(actor + sa::addr::PedHealth) > 0.f &&
                  reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::IsPedInControl)(actor)));
            break;
        }
        case scm::eOperation::IsCharInControl:
        {
            // SLUS-21590 0x4178C8 resolves a ped handle, including mission NPCs.
            auto actor = IsPedValid(h) ? reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(h) : nullptr;
            test(actor && reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::IsPedInControl)(actor));
            break;
        }
        case scm::eOperation::IsCharInWater:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_WATER, h));
            break;
        case scm::eOperation::GetCharHeading:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, h, sa::tScriptOutput{0});
            a[1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case scm::eOperation::VcsStoreWantedLevel:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, m_Player.m_nPlayer,
                                          sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::AlterWantedLevelNoDrop:
        case scm::eOperation::AlterWantedLevel:
            if (!IsScriptPlayer(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::AlterWantedLevel
                                              ? sa::COMMAND_ALTER_WANTED_LEVEL
                                              : sa::COMMAND_ALTER_WANTED_LEVEL_NO_DROP,
                                          m_Player.m_nPlayer, I(1));
            break;
        case scm::eOperation::LoadAllModelsNow:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            break;
        case scm::eOperation::GetCarCoordinates:
        {
            if (!IsVehicleValid(h))
                return false;
            auto v = GetPosition(h, true);
            a[1].Set(scm::SCRIPT_VAR::FromFloat(v.x));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(v.y));
            a[3].Set(scm::SCRIPT_VAR::FromFloat(v.z));
            break;
        }
        case scm::eOperation::GetObjectCoordinates:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, h, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2});
            for (int i = 0; i < 3; i++)
                a[i + 1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
            break;
        case scm::eOperation::SetObjectCoordinates:
            if (!IsObjectValid(h))
                return false;
            if (HasExplicitHeight(xyz(1)))
                PlaceDeep(NativeEntity::Object, h, xyz(1));
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COORDINATES, h, F(1), F(2), F(3));
            break;
        case scm::eOperation::SetCharCoordinatesNoOffset:
            if (!IsPedValid(h))
                return false;
            if (HasExplicitHeight(xyz(1)))
                PlaceDeep(NativeEntity::Ped, h, xyz(1), false);
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, h, F(1), F(2), F(3));
            refreshFrozenHeight();
            break;
        case scm::eOperation::SetCarCoordinatesNoOffset:
        case scm::eOperation::SetCarCoordinates:
        {
            if (!IsVehicleValid(h))
                return false;
            auto& route = m_Vehicles.m_Routes[h];
            const auto position = ResolveScriptGround(xyz(1));
            const bool useBase = d.operation == scm::eOperation::SetCarCoordinates;
            PlaceVehicle(h, position, useBase);
            if (route.flight)
                route.flight->velocity = {};
            // Scene cuts can reposition a moving car far along the same route.
            // The next GO_TO can repeat the old destination and keep this task.
            const bool moved = (position - route.here).GetLength() > 1.f;
            route.here = position;
            if (moved && route.moving && !route.cruising)
                route.Rebuild(*this, h);
            // SA can snap a moving car to the road when it rejoins its route.
            // VCS retains the script height, including airborne placements.
            if (IsVcs() && GetPosition(h, true).z < position.z)
                PlaceDeep(NativeEntity::Vehicle, h, position, useBase);
            break;
        }
        case scm::eOperation::GetCharCoordinates:
        {
            if (!IsPedValid(h))
                return false;
            auto p = GetPosition(h);
            a[1].Set(scm::SCRIPT_VAR::FromFloat(p.x));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(p.y));
            a[3].Set(scm::SCRIPT_VAR::FromFloat(p.z));
            break;
        }
        case scm::eOperation::DoesCharExist:
            test(IsPedValid(h));
            break;
        case scm::eOperation::DoesVehicleExist:
            test(IsVehicleValid(h));
            break;
        case scm::eOperation::ExplodeCharHead:
            if (!IsPedValid(h))
                return false;
            // SLUS 0x416548 applies sniper damage to the head. Let SA evaluate damage and death.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_EXPLODE_CHAR_HEAD, h);
            break;
        case scm::eOperation::IsCharDead:
        case scm::eOperation::IsCharStillAlive:
        {
            // 0x412CC0 / 0x413660 use player state 1 for Vic, dying/dead states
            // for other peds and treat an expired pool reference as dead.
            const bool dead = !IsPedValid(h) ||
                              (IsVcs() && m_Player.m_bSpawned && h == m_Player.m_nActor
                                   ? IsRestartingAfterDeath()
                                   : m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, h));
            test(dead == (d.operation == scm::eOperation::IsCharDead));
            break;
        }
        case scm::eOperation::IsCharInCar:
            test(IsPedValid(h) && IsVehicleValid(I(1)) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, h, I(1)));
            break;
        case scm::eOperation::IsCharInAnyCar:
            test(IsPedValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h));
            break;
        case scm::eOperation::SetCameraBehindPlayer:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            break;
        case scm::eOperation::IsCarStillAlive:
            test(IsVehicleValid(h) && !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h));
            break;
        case scm::eOperation::SetCharHeading:
            if (IsPedValid(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, F(1));
            else
                return false;
            break;
        case scm::eOperation::SetCharCoordinates:
        case scm::eOperation::WarpCharFromCarToCoord:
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
                PlacePed(h, at, d.operation == scm::eOperation::WarpCharFromCarToCoord);
                const auto placed = GetPosition(m_Player.m_nActor);
                m_EntryExitMgr.OnScriptPlacement(placed);
                Ground(placed, "placed");
            }
            else
            {
                const auto at = xyz(1);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, h,
                                              EntityArea(eElement::Ped, h, GetActiveArea(at)));
                PlacePed(h, ResolveScriptGround(at), d.operation == scm::eOperation::WarpCharFromCarToCoord);
            }
            refreshFrozenHeight();
            break;
        case scm::eOperation::SetCharVisible:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, h, I(1));
            break;
        case scm::eOperation::SetEveryoneIgnorePlayer:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_EVERYONE_IGNORE_PLAYER, m_Player.m_nPlayer, I(1));
            break;
        case scm::eOperation::SetPoliceIgnorePlayer:
            if (h != m_Player.m_nActor)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_POLICE_IGNORE_PLAYER, m_Player.m_nPlayer, I(1));
            break;
        case scm::eOperation::SetCharHealth:
            if (!IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, h, I(1));
            break;
        case scm::eOperation::SetCarDensityMultiplier:
            m_Population.m_fCarDensity = F(0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_DENSITY_MULTIPLIER, F(0));
            break;
        case scm::eOperation::SetPedDensityMultiplier:
            m_Population.m_fPedDensity = F(0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PED_DENSITY_MULTIPLIER, F(0));
            break;
        case scm::eOperation::SetTimeOfDay:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, h, I(1));
            break;
        case scm::eOperation::ApplyBrakesToPlayersCar:
            // SLUS 0x2D3228 addresses pad zero, even when SCM passes a ped handle.
            m_nBrakeOwner = I(1) ? t.m_nOwnerId : 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_APPLY_BRAKES_TO_PLAYERS_CAR, m_Player.m_nPlayer,
                                          int(I(1) != 0));
            break;
        case scm::eOperation::DoesGameWantToDrawHud:
            // SLUS 0x31F3A8 reads the request set by 0x31F3B0, independent of letterboxing.
            test(!m_nHiddenHudOwner);
            break;
        case scm::eOperation::SetWantsToDrawHud:
            m_nHiddenHudOwner = h ? 0 : t.m_nOwnerId;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, int(h != 0));
            break;
        case scm::eOperation::ExtinguishFireAtPoint:
        {
            // 0x1834D8 selects immediate suppression or repeated water application.
            if (!std::isfinite(xyz(0).GetLength()) || !std::isfinite(F(3)) || F(3) < 0.f)
                return false;
            const auto point = ResolveScriptGround(xyz(0));
            auto* fires = reinterpret_cast<void*>(sa::addr::FireManager);
            if (I(4))
            {
                // SLUS 0x2BEBA8 subtracts 0.012 per 20 ms step. SA uses seconds.
                using Water = bool(__thiscall*)(void*, CVector, float, float);
                reinterpret_cast<Water>(sa::addr::ExtinguishPointWithWater)(fires, point, F(3), .6f);
            }
            else
            {
                using PutOut = void(__thiscall*)(void*, CVector, float);
                reinterpret_cast<PutOut>(sa::addr::ExtinguishPoint)(fires, point, F(3));
            }
            break;
        }
        case scm::eOperation::GetActiveCameraCoordinates:
        {
            const auto p = CCoronas::CameraPosition();
            a[0].Set(scm::SCRIPT_VAR::FromFloat(p.x));
            a[1].Set(scm::SCRIPT_VAR::FromFloat(p.y));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(p.z));
            break;
        }
        case scm::eOperation::AllowPauseInWidescreen:
            m_Hud.m_Empire.AllowPause(t.m_nOwnerId, h != 0);
            break;
        case scm::eOperation::UnknownCommand83e5:
            // SLUS 0x31C850 draws help while the surrounding HUD is hidden.
            m_Hud.m_Empire.m_nHelpOwner = h ? t.m_nOwnerId : 0;
            break;
        case scm::eOperation::DisplayRadar:
            m_bRadarHidden = !h;
            UpdateRadar();
            break;
        case scm::eOperation::SetRadarDisplayMode:
            // Interior mode (1) and shop menu mode (2) both suppress the SA map.
            if (h < 0 || h > 2)
                return false;
            m_bInteriorRadarHidden = h != 0;
            UpdateRadar();
            break;
        case scm::eOperation::RestoreCamera:
        case scm::eOperation::RestoreCameraJumpcut:
            // A pan can outlive a skipped dialogue. Stop it before the next
            // world update can take the camera back from SA.
            m_Camera.CancelPan();
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::RestoreCamera
                                              ? sa::COMMAND_RESTORE_CAMERA
                                              : sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            break;
        default:
            return m_Zones.ProcessCommand(*this, t, d) || ProcessExtendedCommands(t, d);
        }
        return true;
    }
} // namespace stories

namespace stories
{
    bool CWorld::ProcessPickupCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        const auto& args = command.args;
        const bool withAmmo = command.operation == scm::eOperation::CreatePickupWithAmmo;
        const int model = args.at(0).AsInt();
        const int slot =
            model < 0 ? m_ModelInfo.Store().FindModel(m_Scripts.m_VM.m_Image.GetModelName(model)) : model;
        const int host = m_ModelInfo.GetPickupModel(slot);
        const int kind = args.at(1).AsInt();
        // LCS and SA use matching street, one-shot and timed pickup types.
        // SA GenerateNewOne starts the 20 s (4) and 120 s (5) expiry clocks.
        if (!args.back().ptr || (kind != 2 && kind != 3 && kind != 4 && kind != 5 && kind != 15))
            return false;
        if (withAmmo)
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP_WITH_AMMO, host, kind, args[2].AsInt(),
                                          args[3].AsFloat(), args[4].AsFloat(), args[5].AsFloat(),
                                          sa::tScriptOutput{0});
        else
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP, host, kind, args[2].AsFloat(),
                                          args[3].AsFloat(), args[4].AsFloat(), sa::tScriptOutput{0});
        const int handle = m_ScriptEngine.GetResult();
        Require(handle > 0, "LCS pickup allocation failed");
        m_Pickups.Register(handle, thread.m_nOwnerId);
        m_ModelInfo.m_Elements.Bind({eElement::Pickup, handle}, slot, host);
        args.back().Set(handle);
        if (model < 0 && !_stricmp(m_Scripts.m_VM.m_Image.GetModelName(model).c_str(), "PICKUPSAVE"))
        {
            const size_t i = withAmmo ? 3 : 2;
            const CVector at{args[i].AsFloat(), args[i + 1].AsFloat(), args[i + 2].AsFloat()};
            m_SavePickups[handle] = {at, m_nArea};
            m_Scripts.m_Log << "SAVE pickup id=" << handle << " area=" << m_nArea << " pos=" << at.x << ","
                            << at.y << "," << at.z << std::endl;
        }
        m_Scripts.m_Log << "PICKUP slot=" << slot << " sa=" << host << " handle=" << handle << "\n";
        return true;
    }
} // namespace stories

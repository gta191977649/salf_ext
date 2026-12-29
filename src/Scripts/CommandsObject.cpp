#include "World/World.h"
#include "Game/VCS/ScriptCommands.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    namespace
    {
        void CheckWaterContact(int ref)
        {
            using namespace sa::addr;
            auto* object = reinterpret_cast<u8*(__cdecl*)(int)>(GetObjectFromPool)(ref);
            if (!object)
                return;
            auto* pose = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix)(object);
            auto* bounds = reinterpret_cast<const CVector*(__thiscall*)(void*)>(GetEntityColModel)(object);
            if (!pose || !bounds)
                return;
            // SA 0x6EB690 rejects a centre more than 3 m underwater on
            // first contact. A tall object can already straddle the surface
            // when its script enables physics. Check the actual bounds first.
            const auto p = *reinterpret_cast<const CVector*>(pose + MatrixPosition);
            float water;
            if (!reinterpret_cast<bool(__cdecl*)(float, float, float, float&, u8, CVector*)>(
                    GetWaterLevel)(p.x, p.y, p.z, water, 1, nullptr) || water <= p.z)
                return;
            const auto upper = [](float component, float lo, float hi)
            {
                return std::max(component * lo, component * hi);
            };
            const float top = p.z + upper(reinterpret_cast<const CVector*>(pose)->z, bounds[0].x, bounds[1].x) +
                              upper(reinterpret_cast<const CVector*>(pose + sizeof(float) * 4)->z,
                                    bounds[0].y, bounds[1].y) +
                              upper(reinterpret_cast<const CVector*>(pose + MatrixUp)->z, bounds[0].z, bounds[1].z);
            if (top >= water)
                *reinterpret_cast<u32*>(object + PhysicalFlags) |= 1u << 27; // bTouchingWater
        }
    } // namespace

    bool CWorld::ProcessObjectCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };
        switch (d.op)
        {
        // SLUS 0x3918E8, 0x391908 and 0x3919C8 operate on the world wheel.
        case COMMAND_UNKNOWN_COMMAND_4981:
            m_FerrisWheel.Resume();
            break;
        case COMMAND_UNKNOWN_COMMAND_6282:
            m_FerrisWheel.RequestStop();
            break;
        case COMMAND_UNKNOWN_GET_OBJECT_COMMAND_4814:
            if (!a.at(1).ptr)
                return false;
            a[1].Set(m_FerrisWheel.GetCabin(*this, h));
            break;
        case COMMAND_HAS_OBJECT_COLLIDED_WITH_CAR:
        case COMMAND_RESET_CAR_NUM_COLLIDED_ENTITIES:
        {
            // Both SLUS handlers (0x310238 and 0x310330) resolve the first
            // argument in the object pool, including the reset named CAR.
            if (!IsObjectValid(h))
                return false;
            auto object = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
            if (!object)
                return false;
            if (d.op == COMMAND_RESET_CAR_NUM_COLLIDED_ENTITIES)
            {
                object[sa::addr::NumCollidedOffset] = 0;
                break;
            }
            auto car = IsVehicleValid(I(1)) ? reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetVehicle)(I(1)) : nullptr;
            using Collided = bool(__thiscall*)(void*, void*);
            test(car && reinterpret_cast<Collided>(sa::addr::HasCollidedWithEntity)(object, car));
            break;
        }
        case COMMAND_SET_VISIBILITY_OF_CLOSEST_OBJECT_OF_TYPE:
        {
            const auto model = m_ModelInfo.GetModelId(I(4));
            if (model < 0)
                return false;
            const auto pos = ResolveScriptGround(xyz(0));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_VISIBILITY_OF_CLOSEST_OBJECT_OF_TYPE,
                                          pos.x, pos.y, pos.z, F(3), model, int(I(5) != 0));
            break;
        }
        case COMMAND_SET_OBJECT_RECORDS_COLLISIONS:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_RECORDS_COLLISIONS, h, int(I(1) != 0));
            break;
        case COMMAND_HAS_OBJECT_COLLIDED_WITH_ANYTHING:
            if (!IsObjectValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_OBJECT_COLLIDED_WITH_ANYTHING, h));
            break;
        case COMMAND_GET_OBJECT_ROTATION:
        {
            if (!IsObjectValid(h) || !a.at(1).ptr || !a.at(2).ptr || !a.at(3).ptr)
                return false;
            auto object = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
            return ReadRotation(object, d);
        }
        case COMMAND_MAKE_OBJECT_TARGETTABLE:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_MAKE_OBJECT_TARGETTABLE, h, 1);
            break;
        case COMMAND_UNKNOWN_OBJECT_COMMAND_0167:
            if (!IsObjectValid(h))
                return false;
            // SLUS 215.90 sets bit 28 of the VCS object flag word. This
            // belongs to the prop, not the unrelated SA object flag layout.
            m_Objects.m_State[h].vcsFlags |= uint64_t{1} << 28;
            break;
        case COMMAND_CLEAR_AREA_OF_OBJECTS:
        {
            // US 00131708 excludes persistent mission, cutscene and decorative objects.
            auto pool = *reinterpret_cast<u8**>(sa::addr::ObjectPool);
            if (!pool)
                return false;
            auto flags = *reinterpret_cast<u8**>(pool + 4);
            for (int i = *reinterpret_cast<int*>(pool + 8) - 1; i >= 0; --i)
            {
                if (flags[i] & 0x80)
                    continue;
                int ref = (i << 8) | flags[i];
                auto obj = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(ref);
                if (!obj || (obj[sa::addr::ObjectTypeOffset] != 1 && obj[sa::addr::ObjectTypeOffset] != 3))
                    continue;
                const auto matrix = *reinterpret_cast<u8**>(obj + 0x14);
                const auto& at = *reinterpret_cast<CVector*>(matrix ? matrix + 0x30 : obj + 4);
                auto inside = [&](float axis, int j)
                {
                    return axis >= std::min(F(j), F(j+3)) && axis <= std::max(F(j), F(j+3));
                };
                if (!inside(at.x, 0) || !inside(at.y, 1) || !inside(at.z, 2))
                    continue;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, ref);
                m_Objects.m_State.erase(ref);
                m_Objects.m_Objects.Remove(ref);
            }
            break;
        }
        case COMMAND_ATTACH_OBJECT_TO_CHAR:
        {
            CVector point;
            const bool objectValid = IsObjectValid(h), actorValid = IsPedValid(I(1));
            if (!objectValid || !actorValid || !CObject::GetAttachmentPoint(I(1), I(2), xyz(3), point, true))
            {
                auto ped = actorValid ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(I(1)) : nullptr;
                auto clump = ped ? *reinterpret_cast<void**>(ped + sa::addr::EntityClump) : nullptr;
                auto hierarchy = clump ? reinterpret_cast<void*(__cdecl*)(void*)>(
                    sa::addr::GetAnimHierarchyFromSkinClump)(clump) : nullptr;
                m_Scripts.m_Log << "ATTACH failed object=" << h << " valid=" << objectValid << " actor=" << I(1)
                                << " valid=" << actorValid << " clump=" << !!clump << " bone=" << I(2)
                                << " nodes=" << (hierarchy ? *reinterpret_cast<int*>(static_cast<u8*>(hierarchy) + 4) : 0)
                                << " point=" << point.x << "," << point.y << "," << point.z << "\n";
                return false;
            }
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ATTACH_OBJECT_TO_CHAR, h, I(1), point.x, point.y, point.z,
                                          0.f, 0.f, 0.f);
            auto& state = m_Objects.m_State[h];
            state.actor = I(1);
            state.bone = I(2);
            state.boneOffset = xyz(3);
            m_Scripts.m_Log << "ATTACH object=" << h << " actor=" << state.actor << " bone=" << state.bone
                            << " local=" << point.x << "," << point.y << "," << point.z << "\n";
            break;
        }
        case COMMAND_SET_OBJECT_INITIAL_ROTATION_VELOCITY:
        {
            auto object = IsObjectValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h) : nullptr;
            if (!object)
                return false;
            *reinterpret_cast<CVector*>(object + sa::addr::TurnSpeedOffset) = xyz(1) * .02f;
            break;
        }
        case COMMAND_SET_OBJECT_ROTATION:
        case COMMAND_SET_OBJECT_ROTATION_DONT_UPDATE_FRAME:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_ROTATION, h, F(1), F(2), F(3));
            break;
        case COMMAND_ADD_TO_OBJECT_VELOCITY:
            if (!(IsObjectValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_TO_OBJECT_VELOCITY, h, F(1), F(2), F(3));
            break;
        case COMMAND_SORT_OUT_OBJECT_COLLISION_WITH_CAR:
            if (!(IsObjectValid(h) && IsVehicleValid(I(1))))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SORT_OUT_OBJECT_COLLISION_WITH_CAR, h, I(1));
            break;
        case COMMAND_FREEZE_OBJECT_POSITION:
            if (!(IsObjectValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_OBJECT_POSITION, h, I(1));
            m_Objects.m_State[h].frozen = I(1) != 0;
            break;
        case COMMAND_SET_OBJECT_PROOFS:
            if (!(IsObjectValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_PROOFS, h, I(1), I(2), I(3), I(4), I(5));
            break;
        case COMMAND_ATTACH_OBJECT_TO_CAR:
            if (!(IsObjectValid(h) && IsVehicleValid(I(1))))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ATTACH_OBJECT_TO_CAR, h, I(1), F(2), F(3), F(4), 0.f, 0.f, 0.f);
            break;
        case COMMAND_DETACH_OBJECT_FROM_CHAR:
        case COMMAND_DETACH_OBJECT_FROM_CAR:
            if (!(IsObjectValid(h)))
                return false;
            m_Objects.m_State[h].actor = -1;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_OBJECT, h, 0.f, 0.f, 0.f, 1);
            break;
        case COMMAND_MARK_OBJECT_AS_NO_LONGER_NEEDED:
            if (IsObjectValid(h))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_OBJECT_AS_NO_LONGER_NEEDED, h);
                m_Objects.m_Objects.Register(h, 0);
            }
            else
                m_Objects.m_Objects.Remove(h);
            break;
        case COMMAND_GET_OFFSET_FROM_OBJECT_IN_WORLD_COORDS:
            if (!IsObjectValid(h) || !a[4].ptr || !a[5].ptr || !a[6].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OFFSET_FROM_OBJECT_IN_WORLD_COORDS, h, F(1), F(2), F(3),
                                          sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            for (int i = 0; i < 3; ++i)
                a[i+4].Set(m_ScriptEngine.GetResult(i));
            break;
        case COMMAND_CREATE_OBJECT:
        case COMMAND_CREATE_OBJECT_NO_OFFSET:
        {
            int m = m_ModelInfo.GetModelId(h);
            if (m < 0 || !a.at(4).ptr)
                return false;
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, m);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m))
                    return false;
            }
            m_ScriptEngine.ExecuteCommand(d.op == COMMAND_CREATE_OBJECT ? sa::COMMAND_CREATE_OBJECT :
                                          sa::COMMAND_CREATE_OBJECT_NO_OFFSET, m, F(1), F(2), F(3),
                                          sa::tScriptOutput{0});
            int id = m_ScriptEngine.GetResult();
            if (id < 0)
                return false;
            m_Objects.m_Objects.Register(id, t.m_nOwnerId);
            if (int area = GetActiveArea(xyz(1)))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_AREA_VISIBLE, id, area);
            a[4].Set(id);
            if (d.op == COMMAND_CREATE_OBJECT_NO_OFFSET && HasExplicitHeight(xyz(1)))
                PlaceDeep(NativeEntity::Object, id, xyz(1));
            m_Scripts.m_Log << "OBJECT model=" << h << " sa=" << m << " handle=" << id << "\n" << std::flush;
            break;
        }
        case COMMAND_DONT_REMOVE_OBJECT:
            if (!IsObjectValid(h))
                return false;
            // Transfer the object out of the creating thread's mission cleanup list.
            m_Objects.m_Objects.Register(h, 0);
            break;
        case COMMAND_DELETE_OBJECT:
            if (IsObjectValid(h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, h);
            m_Objects.m_State.erase(h);
            m_Objects.m_Objects.Remove(h);
            break;
        case COMMAND_GET_OBJECT_HEADING:
            if (!IsObjectValid(h) || !a[1].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_HEADING, h, sa::tScriptOutput{0});
            a[1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case COMMAND_IS_OBJECT_IN_WATER:
            // US 0x310378 returns false for an expired reference.
            test(IsObjectValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_OBJECT_IN_WATER, h));
            break;
        case COMMAND_IS_OBJECT_ON_SCREEN:
            if (!IsObjectValid(h))
                return false;
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_OBJECT_ON_SCREEN, h));
            break;
        case COMMAND_SET_OBJECT_HEADING:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_HEADING, h, F(1));
            break;
        case COMMAND_DOES_OBJECT_EXIST:
            test(m_Objects.Exists(m_ScriptEngine, h));
            break;
        case COMMAND_SET_OBJECT_DYNAMIC:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_DYNAMIC, h, I(1));
            if (I(1) && !m_nArea)
                CheckWaterContact(h);
            break;
        case COMMAND_ROTATE_OBJECT:
        {
            if (!IsObjectValid(h))
                return false;
            // US 0x30DBE0 takes a target heading and an angular step per script frame.
            const float step = m_Scripts.m_VM.GetScriptFrameStep();
            if (step == 0.f)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_HEADING, h, sa::tScriptOutput{0});
                test(std::remainder(m_ScriptEngine.GetFloatResult(0) - F(1), 360.f) == 0.f);
                break;
            }
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_ROTATE_OBJECT, h, F(1), F(2) * step, I(3)));
            break;
        }
        case COMMAND_SLIDE_OBJECT:
        {
            if (!IsObjectValid(h))
                return false;
            // SA 034E advances by a distance per call. VCS scripts poll
            // 020C after WAIT 0, so scale the distances once per game tick.
            const float step = m_Scripts.m_VM.GetScriptFrameStep();
            if (step == 0.f)
            {
                // A zero slide distance can snap an axis to its target.
                // During a zero-time tick only observe completion.
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, h, sa::tScriptOutput{0},
                                              sa::tScriptOutput{1}, sa::tScriptOutput{2});
                test(m_ScriptEngine.GetFloatResult(0) == F(1) && m_ScriptEngine.GetFloatResult(1) == F(2) &&
                     m_ScriptEngine.GetFloatResult(2) == F(3));
                break;
            }
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_SLIDE_OBJECT, h, F(1), F(2), F(3),
                                               F(4) * step, F(5) * step, F(6) * step, I(7)));
            break;
        }
        case COMMAND_SET_OBJECT_INITIAL_VELOCITY:
        case COMMAND_UNKNOWN_OBJECT_SET_COMMAND_7418:
        case COMMAND_SET_OBJECT_HEALTH:
        case COMMAND_IS_OBJECT_STILL_ALIVE:
        case COMMAND_HAS_OBJECT_BEEN_DAMAGED:
        case COMMAND_UNKNOWN_OBJECT_COMMAND_8421:
        {
            auto obj = IsObjectValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h) : nullptr;
            if (!obj)
            {
                if (d.op != COMMAND_IS_OBJECT_STILL_ALIVE)
                    return false;
                test(true);
                break;
            }
            auto& flags = *reinterpret_cast<u32*>(obj + sa::addr::ObjectFlags);
            auto& health = *reinterpret_cast<float*>(obj + sa::addr::ObjectHealth);
            auto& state = m_Objects.m_State[h];
            switch (d.op)
            {
            case COMMAND_SET_OBJECT_INITIAL_VELOCITY:
                // SLUS 0x310750 stores mass, turn mass and drag, despite the old opcode label.
                *reinterpret_cast<float*>(obj + sa::addr::PhysicalMass) = F(1);
                *reinterpret_cast<float*>(obj + sa::addr::PhysicalTurnMass) = F(2);
                *reinterpret_cast<float*>(obj + sa::addr::PhysicalAirResistance) = F(3);
                if (F(1) >= 99999.f)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_DYNAMIC, h, 0);
                break;
            case COMMAND_UNKNOWN_OBJECT_SET_COMMAND_7418:
                state.targetRadius = I(2) ? F(1) : 0.f;
                flags = I(2) ? flags | 0x200u : flags & ~0x200u;
                break;
            case COMMAND_SET_OBJECT_HEALTH:
                flags |= 0x200u;
                // SA 0x73BB4F forwards hits to CObject::ObjectDamage only
                // for breakable objects. Select the non-regenerating variant
                // on this instance, leaving the shared model data alone.
                if (obj[sa::addr::ObjectDamageEffect] < 200)
                    obj[sa::addr::ObjectDamageEffect] = 202;
                state.sceneryArea = obj[0x2f];
                if (state.sceneryArea)
                {
                    state.scenerySlot = *reinterpret_cast<uint16_t*>(obj + 0x22);
                    auto matrix = *reinterpret_cast<u8**>(obj + 0x14);
                    std::memcpy(&state.sceneryPosition, matrix ? matrix + 0x30 : obj + 4, sizeof(CVector));
                    HideStaticCopy(state.scenerySlot, state.sceneryArea, state.sceneryPosition);
                }
                health = state.health = float(int8_t(I(1)));
                state.acknowledged = false;
                break;
            case COMMAND_IS_OBJECT_STILL_ALIVE:
                // SLUS-21590 0x311728 returns true for a missing object
                // or zero health despite the Sanny name. Apply NOT only in test().
                test(health == 0.f || (flags & 0x400u));
                break;
            case COMMAND_HAS_OBJECT_BEEN_DAMAGED:
                test(!state.acknowledged && (health < state.health || (flags & 0x80400u) ||
                     m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_OBJECT_BEEN_DAMAGED, h)));
                break;
            case COMMAND_UNKNOWN_OBJECT_COMMAND_8421:
                state.acknowledged = true;
                break;
            }
            break;
        }
        case COMMAND_SET_CAR_MODEL_COMPONENTS:
            if (m_ModelInfo.GetModelId(h) < 0)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_MODEL_COMPONENTS, m_ModelInfo.GetModelId(h), I(1),
                                          I(2));
            break;

        default:
            return false;
        }
        return true;
    }
} // namespace stories

#include "World/World.h"
namespace vcs
{
    bool CWorld::ProcessObjectCommands(CRunningScript& t, const tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };
        switch (d.op)
        {
        case COMMAND_GET_OBJECT_ROTATION:
        {
            if (!IsObjectValid(h) || !a.at(1).ptr || !a.at(2).ptr || !a.at(3).ptr)
                return false;
            auto object = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
            if (!object)
                return false;
            auto matrix = *reinterpret_cast<const u8**>(object + 0x14);
            auto angle = [](float y, float x) { return (x == 0.f && y == 0.f) ? 0.f : std::atan2(y, x); };
            auto read = [&](int offset) { return *reinterpret_cast<const float*>(matrix + offset); };
            // SLUS-21590 0x310EF8 returns Y, X, Z (in this order), in degrees.
            // A simple SA transform stores only the Z rotation until promoted.
            float angles[3]{};
            if (matrix)
            {
                angles[0] = angle(-read(8), read(0x28));
                angles[1] = std::asin(std::clamp(read(0x18), -1.f, 1.f));
                angles[2] = angle(-read(0x10), read(0x14));
            }
            else
                angles[2] = *reinterpret_cast<const float*>(object + 0x10);
            for (int i = 0; i < 3; ++i)
            {
                const float degrees = angles[i] * 57.2957795f;
                a[i + 1].Set(SCRIPT_VAR::FromFloat(degrees < 0.f ? degrees + 360.f : degrees));
            }
            break;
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
            if (!IsObjectValid(h) || !IsPedValid(I(1)) || !CObject::GetAttachmentPoint(I(1), I(2), xyz(3), point))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ATTACH_OBJECT_TO_CHAR, h, I(1), point.x, point.y, point.z,
                                          0.f, 0.f, 0.f);
            auto& state = m_Objects.m_State[h];
            state.actor = I(1);
            state.bone = I(2);
            state.boneOffset = xyz(3);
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
                                          tScriptOutput{0}, tScriptOutput{1}, tScriptOutput{2});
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
                                          tScriptOutput{0});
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
        case COMMAND_SET_OBJECT_HEADING:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_HEADING, h, F(1));
            break;
        case COMMAND_DOES_OBJECT_EXIST:
            test(IsObjectValid(h));
            break;
        case COMMAND_SET_OBJECT_DYNAMIC:
            if (!IsObjectValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_DYNAMIC, h, I(1));
            break;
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
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_OBJECT_COORDINATES, h, tScriptOutput{0},
                                              tScriptOutput{1}, tScriptOutput{2});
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
} // namespace vcs

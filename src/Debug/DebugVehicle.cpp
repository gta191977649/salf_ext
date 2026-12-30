#include "Debug/DebugMenu.h"

namespace stories::debug
{
    static bool FindParkingSpot(CWorld& world, int model, CVector& position, float& heading)
    {
        auto& engine = world.m_ScriptEngine;
        const int actor = world.m_Player.m_nActor;
        const auto origin = world.GetPosition(actor);
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, actor, sa::tScriptOutput{0});
        const float playerHeading = engine.GetFloatResult(0);
        const float angle = playerHeading * .01745329252f;
        const CVector ahead{-std::sin(angle), std::cos(angle), 0.f};
        // Like SA's vehicle cheat, park across the player's view with the door facing them.
        heading = playerHeading + 90.f;
        const CVector carForward{-ahead.y, ahead.x, 0.f};

        // Use the loaded model's bounds so larger vehicles have more room.
        engine.ExecuteCommand(sa::COMMAND_GET_MODEL_DIMENSIONS, model, sa::tScriptOutput{0}, sa::tScriptOutput{1},
                              sa::tScriptOutput{2}, sa::tScriptOutput{3}, sa::tScriptOutput{4},
                              sa::tScriptOutput{5});
        const float halfWidth = std::max(-engine.GetFloatResult(0), engine.GetFloatResult(3)) + .35f;
        const float halfLength = std::max(-engine.GetFloatResult(1), engine.GetFloatResult(4)) + .35f;
        const float radius = std::max(halfLength, halfWidth);
        if (!std::isfinite(radius) || radius <= 0.f)
            return false;
        const float distance = std::max(4.f, radius + 2.f);
        const bool boat = engine.ExecuteCommand(sa::COMMAND_IS_THIS_MODEL_A_BOAT, model);
        const auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool,
                                                           bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
        for (const float offset : {0.f, 3.f, 6.f, 9.f})
        {
            const auto target = origin + ahead * (distance + offset);
            const float x = target.x, y = target.y, z = target.z;
            bool found = false;
            const float ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(x, y, z + 2.f, &found, nullptr);
            float water = 0.f;
            const bool wet = reinterpret_cast<bool(__cdecl*)(float, float, float, float&, u8, CVector*)>(
                                 sa::addr::GetWaterLevel)(x, y, z, water, 0, nullptr) &&
                             (!found || water > ground);
            const float base = wet ? water : ground;
            if (boat != wet || (!wet && !found) || std::abs(base - z) > 4.f)
                continue;
            // Check both the path from the player and the vehicle footprint.
            const CVector centre{x, y, base + 1.f};
            const auto length = carForward * halfLength, width = ahead * halfWidth;
            if (!clear(origin, centre, true, false, false, true, true, false, false) ||
                !clear(centre - length - width, centre + length + width, true, true, true, true, true, false,
                       false) ||
                !clear(centre - length + width, centre + length - width, true, true, true, true, true, false,
                       false))
                continue;
            if (engine.ExecuteCommand(sa::COMMAND_IS_AREA_OCCUPIED, x - radius, y - radius, base + .25f,
                                      x + radius, y + radius, base + 3.f, 0, 1, 1, 1, 0))
                continue;
            position = {x, y, base + .15f};
            return true;
        }
        return false;
    }

    static const char* SpawnForPlayer(CWorld& world, int source, int& handle)
    {
        const int saModel = world.m_ModelInfo.GetModelId(source);
        handle = -1;
        if (world.m_nArea != 0)
            return "Take control of the player outdoors before spawning a vehicle.";
        if (!world.m_ModelInfo.m_Vehicles.contains(saModel))
            return "No installed vehicle for that model.";

        // SA 1.0 CPool slot flags use bit 7 for free slots. Leave room for
        // script and traffic allocations even after repeated console requests.
        auto* pool = *reinterpret_cast<u8**>(sa::addr::VehiclePool);
        if (!pool)
            return "Vehicle pool unavailable.";
        const auto* flags = *reinterpret_cast<u8**>(pool + 4);
        const auto capacity = *reinterpret_cast<u32*>(pool + 8);
        if (!flags || std::count_if(flags, flags + capacity, [](u8 flag) { return flag & 0x80; }) <= 8)
            return "Vehicle pool nearly full.";

        auto& engine = world.m_ScriptEngine;
        CVector position;
        float heading = 0.f;
        const bool request = !engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, saModel);
        if (request)
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, saModel);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        }
        const bool loaded = engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, saModel);
        const bool clear = loaded && FindParkingSpot(world, saModel, position, heading);
        if (clear)
        {
            engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, saModel, position.x, position.y, position.z,
                                  sa::tScriptOutput{0});
            handle = engine.GetResult();
        }
        if (request && !world.m_MissionModels.contains(saModel))
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, saModel);
        if (loaded && !clear)
            return "No clear spawn point ahead. Boats need water.";
        if (handle <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
            return "Vehicle could not be loaded or created.";

        world.m_ModelInfo.ApplyHandling(handle, source);
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, handle, heading);
        engine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, handle, 1);
        // Treat it like a parked car. A real STORE_CAR_CHAR_IS_IN will acquire
        // the handle if SCM ever needs it. No mission owns this allocation.
        engine.ExecuteCommand(sa::COMMAND_MARK_CAR_AS_NO_LONGER_NEEDED, handle);
        return nullptr;
    }

    void CTrainer::Spawn(CDebugMenu& menu, int source, const std::string& name)
    {
        auto& world = *menu.m_pWorld;
        int handle = -1;
        if (const auto* error = SpawnForPlayer(world, source, handle))
            return menu.Reply(error, eFeedTone::Warning);

        const int model = world.m_ModelInfo.GetModelId(source);
        menu.Say("Spawned %s (%s %d, SA %d, handle %d)", name.c_str(), menu.m_Title, source, model, handle);
        menu.m_TextBox = "Spawned " + name;
        if (!menu.m_bConsole)
            menu.m_Feed.Add(menu.m_TextBox, eFeedTone::Success, GetTickCount64());
        world.m_Scripts.m_Log << "ASSIST debug spawn source=" << source << " handle=" << handle << "\n";
    }
} // namespace stories::debug

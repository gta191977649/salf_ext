#include "Debug/DebugMenu.h"

namespace stories::debug
{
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
        const int actor = world.m_Player.m_nActor;
        const auto origin = world.GetPosition(actor);
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, actor, sa::tScriptOutput{0});
        const float heading = engine.GetFloatResult(0);
        const float angle = heading * .01745329252f;
        const CVector ahead{-std::sin(angle), std::cos(angle), 0.f};
        const auto position = origin + ahead * 5.f + CVector{0.f, 0.f, 3.f};
        const bool request = !engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, saModel);
        if (request)
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, saModel);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        }
        const bool loaded = engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, saModel);
        if (loaded)
        {
            engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, saModel, position.x, position.y, position.z,
                                  sa::tScriptOutput{0});
            handle = engine.GetResult();
        }
        if (request && !world.m_MissionModels.contains(saModel))
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, saModel);
        if (handle <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
            return "Vehicle could not be loaded or created.";

        world.m_ModelInfo.ApplyHandling(handle, source);
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, handle, heading + 90.f);
        // The SA script command places bikes and automobiles on the road.
        // CEntity::Teleport preserves the requested height and resets suspension.
        auto* car = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
        const auto table = *static_cast<void***>(car);
        using Teleport = void(__thiscall*)(void*, CVector, bool);
        reinterpret_cast<Teleport>(table[sa::addr::EntityTeleportSlot])(car, position, false);
        engine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, handle, 1);
        const auto delta = world.GetPosition(handle, true) - origin;
        world.m_Scripts.m_Log << "DEBUG_DROP source=" << source
                              << " ahead=" << ahead.x * delta.x + ahead.y * delta.y
                              << " lateral=" << ahead.y * delta.x - ahead.x * delta.y << " dz=" << delta.z << "\n";
        // No mission owns this allocation. STORE_CAR_CHAR_IS_IN can acquire it later.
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

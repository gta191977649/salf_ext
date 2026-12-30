#include "Platform/SA/Addresses.h"
#include "Platform/SA/BuildingRender.h"
#include "Platform/SA/Radio.h"
#include "Renderer/Coronas.h"
#include "Platform/SA/PlacementPool.h"
#include "Platform/SA/Pickup.h"
#include "Entities/Weapon.h"
#include "Core/GameResources.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/TxdStore.h"
#include "Debug/Probe.h"
#include "Frontend/Frontend.h"
#include "Frontend/SavePages.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SALF/Settings.h"
#include "Core/Game.h"
#include <psapi.h>
namespace stories::host
{
    // Optional regression harness. Only read our own RenderWare back buffer.
    // The overlay shares the presentation callback. Capture and simulated input are opt-in.
    namespace probe
    {
        using Show = void*(__cdecl*)(void*);
        Show original = nullptr;
        bool enabled = false, nativeReference = false;
        unsigned requested = 0, actual = 0, testEnd = 0;
        std::size_t next = 0;

        // Isolated layout preview. Never bind a sample to script globals or a mission.
        bool SampleMissionDisplay(tMissionDisplay& display)
        {
            static const bool preview = GetEnvironmentVariableA("STORIES_TIMER_TEST", nullptr, 0) != 0;
            if (!preview || !Current()->m_pWorld->m_bHandedOff)
                return false;
            static const auto styles = []
            {
                std::array<tCounterStyle, 4> rows{};
                rows[0].type = 1;
                rows[0].text = "Bar";
                rows[1].text = "Count";
                rows[2].text = "Pair";
                rows[2].type = 2;
                rows[3].text = "Cash";
                rows[3].money = true;
                return rows;
            }();
            static const auto start = Current()->m_pScripts->m_VM.m_nClock;
            const auto elapsed = Current()->m_pScripts->m_VM.m_nClock - start;
            if (elapsed >= 8000)
                return false;
            display.label = "Time";
            display.time = 66000 - int(elapsed);
            display.countdown = true;
            for (unsigned i = 0; i < styles.size(); ++i)
            {
                display.styles[i] = &styles[i];
                display.maxima[i] = -1;
            }
            display.values[0] = 80 - int(elapsed / 125);
            display.values[1] = 12;
            display.values[2] = 3;
            display.maxima[2] = 9;
            display.values[3] = 250;
            static unsigned sample = 0;
            if (sample < 2 && elapsed >= 2000 + sample * 4000)
                VcsSnapshot(673000 + sample++);
            return true;
        }

        static void ReportNativeMemory(int cycle)
        {
            PROCESS_MEMORY_COUNTERS_EX memory{};
            memory.cb = sizeof(memory);
            DWORD handles = 0;
            const auto process = GetCurrentProcess();
            if (!GetProcessHandleCount(process, &handles) ||
                !K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
                                         sizeof(memory)))
                Stop("Switch test memory counters");

            // Count busy allocations separately from memory retained by the allocator.
            const auto heap = GetProcessHeap();
            PROCESS_HEAP_ENTRY entry{};
            DWORD busy = 0, blocks = 0;
            if (HeapLock(heap))
            {
                while (HeapWalk(heap, &entry))
                    if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
                    {
                        busy += entry.cbData;
                        ++blocks;
                    }
                HeapUnlock(heap);
            }
            LogLine("SWITCH TEST native ready cycle=%d privateKB=%lu handles=%lu defaultHeapKB=%lu blocks=%lu",
                    cycle, static_cast<DWORD>(memory.PrivateUsage / 1024), handles, busy / 1024, blocks);
        }

        static bool StreamTestModel(CWorld& world, int model, std::set<int>& requested)
        {
            auto& engine = world.m_ScriptEngine;
            if (model < 0)
                return false;
            if (engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                return true;
            requested.insert(model);
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            return engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model);
        }

        static bool TestProjectilePair(CWorld& world, int stock, int actor, std::set<int>& requested)
        {
            using namespace sa::addr;
            if (!StreamTestModel(world, 345, requested))
                return false;
            auto& models = world.m_ModelInfo;
            const int source = world.IsVcs() ? 32 : 30;
            const CVector from{1810.f, 0.f, 350.f}, dir{0.f, 1.f, 0.f};
            auto objects = reinterpret_cast<void**>(ProjectileObjects);
            auto getPed = reinterpret_cast<void*(__cdecl*)(int)>(GetPed);
            using Add = bool(__cdecl*)(void*, int, CVector, float, const CVector*, void*);
            using Remove = void(__cdecl*)(void*, void*);
            std::array<void*, 32> before;
            std::copy_n(objects, before.size(), before.begin());
            int native = -1;
            if (reinterpret_cast<Add>(AddProjectile)(getPed(stock), 19, from, .75f, &dir, nullptr))
                for (int i = 0; i < 32; ++i)
                    if (!before[i] && objects[i])
                        native = i;
            if (native == -1)
                return false;
            const int slot = CWeapon::FireRocket(models, source, actor, true, .75f, from, from + dir);
            world.UpdateElementBindings();
            const auto launch = models.m_Elements.Find({eElement::Projectile, slot});
            bool ok = slot >= 0 && slot != native && objects[slot] && launch && launch->id.source == source &&
                      launch->launch && launch->launch->handle == actor &&
                      !models.m_Elements.Find({eElement::Projectile, native});
            for (int i : {slot, native})
                if (i >= 0 && !before[i] && objects[i])
                    reinterpret_cast<Remove>(RemoveProjectile)(
                        reinterpret_cast<void*>(ProjectileInfo + ProjectileInfoSize * i), objects[i]);
            world.UpdateElementBindings();
            ok &= !models.m_Elements.Find({eElement::Projectile, slot}) && !objects[native];
            LogLine("ELEMENT TEST rockets stock=%d story=%d ok=%d", native, slot, ok);
            return ok;
        }

        static bool TestLooseElements(CWorld& world, int held, std::set<int>& requested)
        {
            using namespace sa::addr;
            auto& models = world.m_ModelInfo;
            auto& engine = world.m_ScriptEngine;
            const int source = world.IsVcs() ? 435 : 609;
            const int model = world.IsVcs() ? models.GetModelId(source) : models.Store().GetObjectModel(source);
            const int weapon = world.IsVcs() ? 346 : 274;
            if (!StreamTestModel(world, model, requested) || !StreamTestModel(world, 1238, requested) ||
                models.GetPickupModel(weapon) != held)
                return false;
            const sa::CPlacementPool pool(eElement::Object);
            std::array<int, 2> items{}, pickups{};
            for (int i = 0; i < 2; ++i)
            {
                const float x = 1825.f + 5.f * i;
                engine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT_NO_OFFSET, i ? model : 1238, x, 0.f, 150.f,
                                      sa::tScriptOutput{0});
                items[i] = engine.GetResult();
                engine.ExecuteCommand(sa::COMMAND_CREATE_PICKUP_WITH_AMMO, i ? held : 346, 3, 17, x, 2.f, 150.f,
                                      sa::tScriptOutput{0});
                pickups[i] = engine.GetResult();
            }
            const auto stock = sa::tPickup::Resolve(pickups[0]), story = sa::tPickup::Resolve(pickups[1]);
            if (story)
            {
                world.m_Pickups.Register(pickups[1], 0);
                models.m_Elements.Bind({eElement::Pickup, pickups[1]}, weapon, held);
            }
            if (pool.Resolve(items[1]))
                models.m_Elements.Bind({eElement::Object, items[1]}, source, model);
            world.UpdateElementBindings();
            bool ok = stock && story && stock != story && stock->model == 346 && story->model == held &&
                      *reinterpret_cast<int*>(ModelInfo(held) + WeaponModelType) == 22 &&
                      *reinterpret_cast<int*>(ModelInfo(346) + WeaponModelType) == 22 &&
                      pool.Resolve(items[0]) && pool.Resolve(items[1]) && items[0] != items[1] &&
                      !models.m_Elements.Find({eElement::Pickup, pickups[0]}) &&
                      !models.m_Elements.Find({eElement::Object, items[0]}) &&
                      models.m_Elements.Source({eElement::Pickup, pickups[1]}, held) == weapon &&
                      models.m_Elements.Source({eElement::Object, items[1]}, model) == source &&
                      models.m_Elements.Source({eElement::Player, 0}, world.m_Player.m_nActor) == 0;
            for (int ref : pickups)
                if (sa::tPickup::Resolve(ref))
                    engine.ExecuteCommand(sa::COMMAND_REMOVE_PICKUP, ref);
            if (story)
                world.m_Pickups.Remove(pickups[1]);
            for (int ref : items)
                if (pool.Resolve(ref))
                    engine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, ref);
            world.UpdateElementBindings();
            ok &= !models.m_Elements.Find({eElement::Pickup, pickups[1]}) &&
                  !models.m_Elements.Find({eElement::Object, items[1]});
            LogLine("ELEMENT TEST player pickups=346/%d objects=1238/%d ok=%d", held, model, ok);
            return ok;
        }

        // The stock ped, car, weapon and map model must remain independent
        // while both Stories vehicles and the driver are still alive.
        static bool TestStock(CWorld& world, int actor, int storyModel, std::set<int>& requested)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            auto& models = world.m_ModelInfo;
            const bool vcs = world.IsVcs();
            const int pedModel = vcs ? 20 : 25, carModel = vcs ? 473 : 498;
            const int weapon = vcs ? 19 : 17;
            const int held = models.WeaponVisual(weapon);
            // Two archive name collisions with the installed SA map.
            const int stockMap = vcs ? 5816 : 18365, storyMap = vcs ? 18168 : 20379;
            for (int model : {pedModel, carModel, 346, held, stockMap, storyMap})
                if (!StreamTestModel(world, model, requested))
                {
                    LogLine("ELEMENT TEST unavailable model=%d", model);
                    return false;
                }
            const float z = vcs ? 6.5f : 130.f;
            engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, carModel, 1840.f, 0.f, z, sa::tScriptOutput{0});
            const int vehicle = engine.GetResult();
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(vehicle);
            if (!car)
                return false;
            auto handling = *reinterpret_cast<void**>(car + VehicleHandling);
            engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, pedModel, 1810.f, 0.f, z, sa::tScriptOutput{0});
            const int stock = engine.GetResult();
            auto lookup = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed);
            auto original = lookup(stock), story = lookup(actor);
            bool ok = original && story && original != story && held >= CModelBindings::ExtendedStart;
            int saGun = -1, storyGun = -1;
            if (ok)
            {
                auto info = reinterpret_cast<u8*(__cdecl*)(int, int)>(GetWeaponInfo)(22, 1);
                const auto damage = *reinterpret_cast<u32*>(info + WeaponClipDamage);
                for (int owner : {stock, actor})
                {
                    engine.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, owner, 22, 68);
                    engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, owner, 22);
                }
                const int slot = models.RecordWeapon(actor, 22, weapon);
                world.UpdateElementBindings();
                models.UpdateVehicles();
                ok &= TestLooseElements(world, held, requested);
                ok &= TestProjectilePair(world, stock, actor, requested);
                saGun = *reinterpret_cast<int*>(original + PedWeaponModel);
                storyGun = *reinterpret_cast<int*>(story + PedWeaponModel);
                auto modelOf = [](u8* entity) { return *reinterpret_cast<uint16_t*>(entity + EntityModelOffset); };
                auto rw = [](int id) { return *reinterpret_cast<void**>(ModelInfo(id) + ModelRwObject); };
                ok &= modelOf(car) == carModel && modelOf(original) == pedModel && modelOf(story) == storyModel &&
                      handling && handling == *reinterpret_cast<void**>(car + VehicleHandling) &&
                      !models.m_Elements.Find({eElement::Vehicle, vehicle}) &&
                      !models.m_Elements.Find({eElement::Ped, stock}) &&
                      slot >= 0 && models.m_Elements.Source({eElement::Weapon, actor, slot}, 22) == weapon &&
                      !models.m_Elements.Find({eElement::Weapon, stock, slot}) && saGun == 346 && storyGun == held &&
                      *reinterpret_cast<u32*>(info + WeaponClipDamage) == damage &&
                      *reinterpret_cast<int*>(info + WeaponModel) == 346 &&
                      rw(stockMap) && rw(storyMap) && rw(stockMap) != rw(storyMap);
            }
            if (original)
                engine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, stock);
            engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, vehicle);
            ok &= !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, vehicle) && !lookup(stock);
            LogLine("ELEMENT TEST stock car=%d ped=%d/%d gun=%d/%d map=%d/%d ok=%d", carModel, pedModel,
                    storyModel, saGun, storyGun, stockMap, storyMap, ok);
            return ok;
        }

        static bool TestDriver(CWorld& world, int handle, std::set<int>& requested)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            auto& models = world.m_ModelInfo;
            const int source = world.IsVcs() ? 8 : 1;
            const int model = models.GetModelId(source);
            const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
            if (!car || !StreamTestModel(world, model, requested))
                return false;
            const float z = world.IsVcs() ? 6.5f : 130.f;
            engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, model, 1805.f, 0.f, z, sa::tScriptOutput{0});
            const int actor = engine.GetResult();
            if (actor <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, actor))
                return false;
            models.m_Elements.Bind({eElement::Ped, actor}, source, model);
            const bool independent = TestStock(world, actor, model, requested);
            engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, actor, handle);
            world.UpdateElementBindings();
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
            const bool entered = ped && *reinterpret_cast<u8**>(car + VehicleDriver) == ped &&
                                 engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SITTING_IN_CAR, actor, handle) &&
                                 models.m_Elements.Source({eElement::Ped, actor}, model) == source;
            engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, actor, 1805.f, 0.f, z);
            const bool exited = !*reinterpret_cast<void**>(car + VehicleDriver) &&
                                !engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor);
            engine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, actor);
            world.UpdateElementBindings();
            const bool released = !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, actor) &&
                                  !models.m_Elements.Find({eElement::Ped, actor});
            LogLine("ELEMENT TEST driver source=%d actor=%d entered=%d exited=%d released=%d", source, actor,
                    entered, exited, released);
            return independent && entered && exited && released;
        }

        static bool TestPickupModels(CWorld& world, std::set<int>& requested)
        {
            auto& models = world.m_ModelInfo;
            const bool vcs = world.IsVcs();
            std::set<int> visuals;
            for (int source : vcs ? std::vector{465, 466, 468, 474, 482, 507} : std::vector{557, 558, 559, 575, 587})
            {
                const int effect = models.GetPickupModel(source);
                const int visual = models.GetPickupVisual(source, effect);
                if (visual == effect || models.GetPickupVisual(source, effect + 1) != -1 ||
                    !visuals.insert(visual).second || !StreamTestModel(world, visual, requested))
                    return false;
                const auto info = ModelInfo(visual);
                const auto atomic = info ? *reinterpret_cast<u8**>(info + sa::addr::ModelRwObject) : nullptr;
                if (!atomic || *atomic != 1 || !*reinterpret_cast<void**>(atomic + sa::addr::AtomicGeometry))
                    return false;
            }
            LogLine("ELEMENT TEST pickup visuals title=%s loaded=%u", vcs ? "VCS" : "LCS", unsigned(visuals.size()));
            return true;
        }

        static bool TestObjectDamage(CWorld& world, int source, int effect, std::set<int>& requested)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            const int model = world.m_ModelInfo.Store().GetObjectModel(source);
            if (!StreamTestModel(world, model, requested) || !HasCollisionModel(model))
                return false;
            auto info = ModelInfo(model);
            if (!info || (effect == 1 && !*reinterpret_cast<void**>(info + DamagedAtomic)))
                return false;
            const CVector at{1800.f, 0.f, 130.f}, direction{0.f, 0.f, 1.f};
            engine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT_NO_OFFSET, model, at.x, at.y, at.z,
                                  sa::tScriptOutput{0});
            const int handle = engine.GetResult();
            const sa::CPlacementPool pool(eElement::Object);
            auto object = pool.Resolve(handle);
            if (!object)
                return false;
            const auto before = *reinterpret_cast<const unsigned*>(object + EntityFlagsOffset);
            const int actual = object[ObjectDamageEffect];
            bool ok = actual == effect && (before & (0x81 | EntityCulled | EntityDamaged)) == 0x81;
            if (ok)
            {
                // US 1.0 CObject::ObjectDamage, WEAPON_RAMMEDBYCAR. Only damage our test clone.
                using Damage = void(__thiscall*)(void*, float, const CVector*, const CVector*, void*, int);
                reinterpret_cast<Damage>(DamageObject)(object, 500.f, &at, &direction, nullptr, 49);
            }
            const auto after = *reinterpret_cast<const unsigned*>(object + EntityFlagsOffset);
            ok &= effect == 1 ? (after & EntityDamaged) != 0 : (after & 0x81) == 0;
            engine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, handle);
            ok &= !pool.Resolve(handle);
            LogLine("ELEMENT TEST damage source=%d model=%d effect=%d before=%x after=%x ok=%d", source, model,
                    actual, before, after, ok);
            return ok;
        }

        static bool TestBikeHandling(CWorld& world, int source, int subtype, std::set<int>& requested)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            auto& models = world.m_ModelInfo;
            const int model = models.GetModelId(source);
            const auto& profile = models.m_Vehicles.at(model).handling;
            if (!profile.hasDynamics)
                return true; // Legacy packages have no special blocks.
            if (!profile.bike || !StreamTestModel(world, model, requested))
                return false;
            engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, 1860.f, 0.f, 130.f, sa::tScriptOutput{0});
            const int handle = engine.GetResult();
            auto car = handle > 0 ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle) : nullptr;
            if (!car)
                return false;
            const auto actual = *reinterpret_cast<int*>(car + VehicleSubType);
            bool ok = actual == subtype;
            if (ok)
            {
                auto& ptr = *reinterpret_cast<u8**>(car + (subtype == 2 ? QuadHandling : BikeHandling));
                auto before = ptr;
                models.ApplyHandling(handle, source);
                const auto data = *reinterpret_cast<u8**>(car + VehicleHandling);
                ok = data && ptr && before != ptr &&
                     !memcmp(ptr + sizeof(int), profile.bike->data(), sizeof(*profile.bike)) &&
                     !memcmp(data + HandlingCentre, profile.centre.data(), sizeof(profile.centre)) &&
                     !memcmp(data + HandlingTransmission, profile.ratios.data(), sizeof(profile.ratios));
            }
            LogLine("ELEMENT TEST bike source=%d subtype=%d ok=%d", source, actual, ok);
            engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, handle);
            return ok && !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle);
        }

        // Assisted adapter check. Spawn two real instances simultaneously, then
        // release the exact handles and requests acquired by this probe.
        static void TestVehicleIdentity(CWorld& world)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            auto& models = world.m_ModelInfo;
            const bool vcs = world.IsVcs();
            const auto ids = vcs ? std::array{233, 247} : std::array{170, 171};
            std::array<int, 2> handles{};
            std::array<u8*, 2> profiles{};
            std::array<u8*, 2> boats{};
            const auto& resources = CGameResources::Active();
            std::set<int> requested;
            bool ok = true;
            for (unsigned i = 0; i < ids.size(); ++i)
            {
                const int source = ids[i], model = models.GetModelId(source);
                if (!StreamTestModel(world, model, requested))
                    break;
                engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, 1800.f + 20.f * i, 0.f, vcs ? 6.5f : 130.f,
                                      sa::tScriptOutput{0});
                const int handle = engine.GetResult();
                if (handle <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
                    break;
                handles[i] = handle;
                auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
                if (!car)
                    break;
                auto before = *reinterpret_cast<u8**>(car + VehicleHandling);
                models.ApplyHandling(handle, source);
                auto applied = *reinterpret_cast<u8**>(car + VehicleHandling);
                profiles[i] = applied;
                const int type = *reinterpret_cast<int*>(car + VehicleType);
                const float mass = *reinterpret_cast<float*>(car + PhysicalMass);
                float thrust = 0.f;
                if (vcs && type == 5)
                {
                    auto boat = *reinterpret_cast<u8**>(car + BoatHandling);
                    boats[i] = boat;
                    const auto& profile = resources.m_Handling.at(source);
                    if (boat && profile.boat)
                    {
                        const auto& expected = profile.boat->dynamics;
                        memcpy(&thrust, boat + sizeof(int), sizeof(float));
                        ok &= !memcmp(boat + sizeof(int), expected.data(), sizeof(expected)) &&
                              *reinterpret_cast<float*>(car + PhysicalBuoyancy) == profile.boat->buoyancy &&
                              *reinterpret_cast<float*>(car + PhysicalTurnMass) == profile.turn * .5f;
                    }
                    else
                        ok = false;
                }
                ok &= applied && before != applied && (!vcs || (type == 5 && thrust != 0.f));
                LogLine("ELEMENT TEST source=%d model=%d handle=%d type=%d mass=%.4f thrust=%.6f bound=%d",
                        source, model, handle, type, mass, thrust, before != applied);
            }
            models.UpdateVehicles();
            for (unsigned i = 0; i < ids.size(); ++i)
            {
                const int model = models.GetModelId(ids[i]);
                auto car = handles[i] ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handles[i]) : nullptr;
                ok &= car && models.m_Elements.Source({eElement::Vehicle, handles[i]}, model) == ids[i] &&
                      *reinterpret_cast<u8**>(car + VehicleHandling) == profiles[i];
            }
            if (vcs)
                ok &= boats[0] && boats[1] && boats[0] != boats[1];
            ok &= profiles[0] && profiles[1] && profiles[0] != profiles[1];
            if (vcs)
            {
                ok &= TestBikeHandling(world, 230, 2, requested);
                ok &= TestBikeHandling(world, 178, 10, requested);
            }
            else
                ok &= TestBikeHandling(world, 210, 9, requested);
            ok &= handles[0] && TestDriver(world, handles[0], requested);
            ok &= TestPickupModels(world, requested);
            if (!vcs)
            {
                ok &= TestObjectDamage(world, 609, 1, requested);
                ok &= TestObjectDamage(world, 536, 20, requested);
            }
            for (int handle : handles)
                if (handle)
                {
                    engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, handle);
                    ok &= !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle);
                }
            for (int model : requested)
                engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
            models.UpdateVehicles();
            world.UpdateElementBindings();
            for (unsigned i = 0; i < ids.size(); ++i)
                ok &= !models.m_Elements.Source({eElement::Vehicle, handles[i]}, models.GetModelId(ids[i]));
            LogLine("ELEMENT TEST vehicle pair title=%s ok=%d", vcs ? "VCS" : "LCS", ok);

            for (const auto kind : {eElement::Building, eElement::Dummy, eElement::Object})
            {
                const sa::CPlacementPool pool(kind);
                unsigned mapped = 0, active = 0;
                for (int i = 0; i < pool.Capacity(); ++i)
                {
                    const int ref = pool.Handle(i);
                    if (ref < 0)
                        continue;
                    ++active;
                    const auto identity = pool.Identify(ref, models.m_Elements.Game(), resources.m_Bindings);
                    if (identity && pool.HandleOf(pool.Resolve(ref)) == ref && !pool.Resolve(ref ^ 1))
                        ++mapped;
                }
                LogLine("ELEMENT TEST title=%s pool=%s mapped=%u active=%u", vcs ? "VCS" : "LCS",
                        kind == eElement::Building ? "Building" : kind == eElement::Dummy ? "Dummy" : "Object",
                        mapped, active);
            }
        }

        static unsigned storyLeg = 0;

        static void CaptureModelKeys()
        {
            // The SA US 1.0 CBaseModelInfo starts with a vtable pointer and
            // the upper-case name key. A null entry is distinct from a slot
            // whose dynamic name is temporarily cleared.
            struct tModelHeader
            {
                void* vtable;
                u32 key;
            };
            static_assert(sizeof(tModelHeader) == 8);
            const auto path = fs::path(CFileMgr::Build) / ("element-models-" + std::to_string(GetCurrentProcessId()) +
                                                           "-" + std::to_string(storyLeg) + ".tsv");
            std::ofstream out(path);
            for (int i = 0; i < CModelBindings::ReservedStart; ++i)
                if (const auto model = reinterpret_cast<const tModelHeader*>(ModelInfo(i)))
                    out << i << '\t' << model->key << '\n';
            out.close();
            if (!out)
                Stop("Failed to record element model keys");
        }

        // Exercise the installed SA menu entry and wait for the native clock
        // to advance. Decoder prefetch alone does not prove playback.
        static bool TestRadio(CAERadioTrackManager& radio, unsigned sample)
        {
            static unsigned leg = ~0u, since;
            static int slot, saved, first;
            static bool forced;
            if (leg != storyLeg)
            {
                leg = storyLeg;
                saved = radio.m_nChannel;
                forced = radio.m_bForced;
                slot = -1;
            }
            if (slot == radio.RadioOff())
                return false;
            if (slot >= 0)
            {
                if (sample - since > 700 || radio.m_bFailed)
                    Stop("Radio playback timeout");
                if (!radio.IsStreamPlaying(slot) || !radio.m_bAnnounced)
                    return true;
                const auto now = sa::CRadio::Time(radio);
                if (first < 0)
                    first = now;
                if (now < first + 200 || now < 65000)
                    return true;
                LogLine("RADIO TEST leg=%u channel=%d name=%s first=%d now=%d", leg, slot,
                        radio.m_aLabels[slot].c_str(), first, now);
            }
            ++slot;
            const auto name = sa::CRadio::StationNameForMenu(slot == radio.RadioOff() ? 13 : slot + 1);
            if (!name || radio.m_aLabels[slot] != name)
                Stop("Radio menu label mismatch");
            if (slot == radio.RadioOff())
            {
                radio.Tune(slot, -1, false);
                if (radio.IsStreamPlaying(slot - 1) || radio.GetPosition())
                    Stop("Radio off failed");
                LogLine("RADIO TEST end leg=%u stations=%d off=%s", leg, slot, name);
                radio.Tune(saved, -1, forced);
                return false;
            }
            since = sample;
            first = -1;
            radio.Tune(slot, CAERadioTrackManager::ToScript(32000u * 8 * 66 / 7), true);
            return true;
        }

        static void TestGarageDoors(CWorld& world)
        {
            using namespace sa::addr;
            sa::CPlacementPool dummies(eElement::Dummy);
            sa::CPlacementPool objects(eElement::Object);
            std::set<int> requested;
            const auto& store = world.m_ModelInfo.Store();
            const int count = *reinterpret_cast<int*>(NumGarages);
            unsigned bound = 0;
            for (int source : {1095, 873, 424, 928, 1115, 1712, 3254, 2124, 2114, 1633, 530, 2123, 1710,
                               2091, 3184, 3029, 3061})
            {
                const auto model = store.GetObjectModel(source);
                if (!StreamTestModel(world, model, requested))
                    continue;
                for (int i = 0; i < dummies.Capacity(); ++i)
                {
                    auto dummy = dummies.Resolve(dummies.Handle(i));
                    if (!dummy || *reinterpret_cast<uint16_t*>(dummy + EntityModelOffset) != model)
                        continue;
                    auto related = [&]() -> u8*
                    {
                        for (int j = 0; j < objects.Capacity(); ++j)
                            if (auto obj = objects.Resolve(objects.Handle(j)); obj &&
                                *reinterpret_cast<u8**>(obj + ObjectDummy) == dummy)
                                return obj;
                        return nullptr;
                    };
                    auto obj = related();
                    const bool created = !obj;
                    if (!obj)
                    {
                        reinterpret_cast<void(__cdecl*)(void*)>(ConvertToRealObject)(dummy);
                        obj = related();
                    }
                    int garage = -1;
                    if (obj && *reinterpret_cast<void**>(obj + PlaceableMatrix))
                    {
                        reinterpret_cast<void(__thiscall*)(void*)>(ProcessGarageDoor)(obj);
                        garage = int(int8_t(obj[ObjectGarageIndex]));
                    }
                    LogLine("GARAGE TEST source=%d model=%d live=%d garage=%d", source, model, !!obj, garage);
                    if (created && obj)
                        reinterpret_cast<void(__cdecl*)(void*)>(ConvertToDummyObject)(obj);
                    if (garage >= 0 && garage < count)
                    {
                        ++bound;
                        break;
                    }
                }
            }
            LogLine("GARAGE TEST garages=%d doorModels=%u", count, bound);
            for (int model : requested)
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
        }

        static void TestVehicleRigs(CWorld& world)
        {
            using namespace sa::addr;
            auto& engine = world.m_ScriptEngine;
            auto& models = world.m_ModelInfo;
            unsigned streamed = 0, created = 0, axles = 0;
            for (int source = world.IsVcs() ? 170 : 130; source <= (world.IsVcs() ? 280 : 216); ++source)
            {
                const int model = models.GetModelId(source);
                std::set<int> requested;
                if (!StreamTestModel(world, model, requested) || !HasCollisionModel(model))
                    Stop("Missing Stories vehicle clump or collision");
                ++streamed;
                auto kind = eChassis(models.m_Vehicles.at(model).chassis);
                // Trains and ferries use route controllers, not CREATE_CAR.
                if (kind != eChassis::Train && kind != eChassis::Ferry)
                {
                    LogLine("RIG TEST create source=%d model=%d", source, model);
                    engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, 1880.f, 0.f, 130.f, sa::tScriptOutput{0});
                    const int handle = engine.GetResult();
                    auto car = handle > 0 ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle) : nullptr;
                    if (!car || *reinterpret_cast<uint16_t*>(car + EntityModelOffset) != model)
                        Stop("Could not create Stories vehicle");
                    models.ApplyHandling(handle, source);
                    ++created;
                    const int subtype = *reinterpret_cast<int*>(car + VehicleSubType);
                    const auto& h = models.m_Vehicles.at(model).handling;
                    if (subtype == 0 && kind == eChassis::Car && h.hasDynamics)
                    {
                        const auto springs = reinterpret_cast<float*>(car + AutomobileSpringLength);
                        const auto lines = reinterpret_cast<float*>(car + AutomobileLineLength);
                        for (int i = 0; i < 4; ++i)
                            if (std::abs(springs[i] - h.suspension[3] + h.suspension[4]) > .0001f ||
                                !(lines[i] > springs[i] && lines[i] - springs[i] < 3.f))
                                Stop("Invalid suspension ray");
                        LogLine("RIG TEST wheels source=%d front=%g rear=%g height=%g,%g", source,
                                double(lines[0] - springs[0]), double(lines[1] - springs[1]),
                                double(*reinterpret_cast<float*>(car + AutomobileFrontHeight)),
                                double(*reinterpret_cast<float*>(car + AutomobileRearHeight)));
                        ++axles;
                    }
                    engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, handle);
                    if (engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
                        Stop("Test vehicle survived release");
                    models.UpdateVehicles();
                }
                for (int id : requested)
                    engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, id);
            }
            LogLine("RIG TEST title=%s streamed=%u created=%u axles=%u", world.IsVcs() ? "VCS" : "LCS",
                    streamed, created, axles);
        }

        static void TestVehicleDoors(CWorld& world, unsigned sample)
        {
            using namespace sa::addr;
            static int handle = 0;
            static std::set<int> requested;
            auto& engine = world.m_ScriptEngine;
            const int source = world.IsVcs() ? 171 : 152;
            if (sample == 100)
            {
                handle = 0;
                requested.clear();
                const int model = world.m_ModelInfo.GetModelId(source);
                if (!StreamTestModel(world, model, requested))
                    return;
                const auto p = CCoronas::CameraPosition();
                engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, p.x + 4.f, p.y, p.z, sa::tScriptOutput{0});
                handle = engine.GetResult();
                if (handle > 0)
                {
                    world.m_ModelInfo.ApplyHandling(handle, source);
                    engine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, handle, 1);
                }
            }
            if (handle > 0 && (sample == 115 || sample == 180))
            {
                auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
                if (!car || *reinterpret_cast<int*>(car + VehicleSubType) != 0)
                    return;
                const float ratio = sample == 115 ? 1.f : 0.f;
                using Open = void(__thiscall*)(void*, void*, int, int, float, bool);
                reinterpret_cast<Open>(AutomobileOpenDoor)(car, nullptr, 10, 2, ratio, true);
                const float actual = reinterpret_cast<float(__thiscall*)(void*, int)>(AutomobileDoorRatio)(car, 2);
                LogLine("DOOR TEST source=%d handle=%d request=%g observed=%g", source, handle, double(ratio),
                        double(actual));
            }
            if (sample == 244)
            {
                if (handle > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
                    engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, handle);
                handle = 0;
                for (int model : requested)
                    engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
                requested.clear();
                if (!world.IsVcs())
                    TestGarageDoors(world);
            }
        }

        // Use the normal window subclass and both native confirmation choices.
        // Wait for the VM to allow pause before requesting the next game.
        static void TestStoriesDebug()
        {
            auto& game = *Current();
            auto& view = game.m_View;
            const unsigned sample = game.m_nSample;
            const unsigned snap = 810000 + 10 * storyLeg;
            auto tap = [](unsigned key)
            {
                VcsTestMessage(key == VK_F10 ? WM_SYSKEYDOWN : WM_KEYDOWN, key);
                VcsTestMessage(key == VK_F10 ? WM_SYSKEYUP : WM_KEYUP, key);
            };
            if (sample == 30 && game.m_pWorld && GetEnvironmentVariableA("STORIES_ELEMENT_TEST", nullptr, 0))
            {
                CaptureModelKeys();
                TestVehicleIdentity(*game.m_pWorld);
            }
            if (sample == 90 && game.m_pWorld && GetEnvironmentVariableA("STORIES_RIG_TEST", nullptr, 0))
                TestVehicleRigs(*game.m_pWorld);
            if (game.m_pWorld && GetEnvironmentVariableA("STORIES_VEHICLE_TEST", nullptr, 0))
                TestVehicleDoors(*game.m_pWorld, sample);
            if (sample == 35)
            {
                LogLine("STORIES TEST leg=%u pack=%u title=%s create_player=%04X rows=%u feed=%d", storyLeg, packId,
                        view.m_Title, view.Lookup("CREATE_PLAYER"), unsigned(view.m_Rows.size()), view.m_bFeed);
                for (const auto& line : view.m_Feed.Lines())
                    if (line.tone == debug::eFeedTone::Success)
                        LogLine("STORIES TEST %s", line.text.c_str());
            }
            if (sample == 50)
            {
                VcsTestMessage(WM_KEYDOWN, 'T');
                VcsTestMessage(WM_CHAR, 't');
                VcsTestMessage(WM_KEYUP, 'T');
                LogLine("STORIES TEST T opened=%d ctrl=%d alt=%d", view.m_bQuick,
                        int(GetKeyState(VK_CONTROL) < 0), int(GetKeyState(VK_MENU) < 0));
            }
            if (sample == 60)
                for (char c : std::string_view("op CREATE_PLAYER"))
                    VcsTestMessage(WM_CHAR, c);
            if (sample == 74)
            {
                LogLine("STORIES TEST quick=%d capture=%d", view.m_bQuick, VcsInput(0, 0));
                if (view.m_Ui)
                {
                    const auto& vehicles = view.m_Ui->m_Vehicles;
                    std::set<int> ids;
                    for (const auto& [name, id] : vehicles)
                        ids.insert(id);
                    const auto source = [&](const char* name)
                    { return vehicles.contains(name) ? vehicles.at(name) : -1; };
                    LogLine("STORIES TEST vehicles=%u infernus=%d sanchez=%d pcj600=%d god=%d fly=%d",
                            unsigned(ids.size()), source("infernus"), source("sanchez"), source("pcj600"),
                            view.m_Trainer.Invincible(), view.m_Trainer.Flying());
                }
                VcsSnapshot(snap + 1);
            }
            if (sample == 90)
                tap(VK_RETURN);
            if (sample == 100)
                debug::CDebugLog::Error("Stories debug probe");
            if (sample == 125)
            {
                for (const auto& line : view.m_Feed.Lines())
                    LogLine("STORIES TEST tone=%d text=%s", int(line.tone), line.text.c_str());
                VcsSnapshot(snap + 2);
            }
            if (sample == 150)
                tap(VK_F10);
            if (sample == 185)
            {
                VcsSnapshot(snap + 3);
                tap(VK_F7);
            }
            if (sample == 225)
            {
                LogLine("STORIES TEST console=%d scm=%d visible=%u", view.m_bConsole, view.m_bShowOpcodes,
                        view.m_nVisibleRows);
                VcsSnapshot(snap + 4);
                view.Dump();
            }
            if (sample == 255)
                tap(VK_F10);
            const bool sweep = GetEnvironmentVariableA("STORIES_RADIO_TEST", nullptr, 0) != 0;
            if (sweep && sample >= 256 && ((packId == vcsPack && !game.m_pWorld->m_bHandedOff) ||
                                           TestRadio(game.m_pWorld->m_Radio, sample)))
                return;
            const auto cycles = strstr(GetCommandLineA(), " -stories-from-vcs=");
            if (!cycles || storyLeg >= 2u * unsigned(atoi(cycles + sizeof(" -stories-from-vcs=") - 1)))
            {
                static unsigned reported = ~0u;
                if (sample >= 260 && reported != storyLeg)
                {
                    reported = storyLeg;
                    LogLine("STORIES TEST end pack=%u legs=%u capture=%d", packId, storyLeg, VcsInput(0, 0));
                }
                return;
            }
            static unsigned tapped = ~0u;
            if (sample >= 265 && tapped != storyLeg && game.m_pWorld->m_CutsceneMgr.m_bPlaying)
            {
                tapped = storyLeg;
                tap(VK_BACK);
            }
            if (sample >= 270 && !setup::menu[0x5c] && !VcsPauseDisabled())
                setup::menu[0x33] = 1;
        }

        void TestTitleSwitch(bool pause)
        {
            using namespace setup;
            static const char* option = strstr(GetCommandLineA(), " -stories-switch=");
            static const char* fromVcs = strstr(GetCommandLineA(), " -stories-from-vcs=");
            static unsigned step = 0, ticks = 0;
            static int completed = 0;
            static DWORD started = 0;
            if (!option || (fromVcs ? (!pause || (step < 2 && (!booted || !menu[0x5c]))) : selected))
                return;
            if (step >= 6)
                return;
            auto openTitles = []()
            {
                const auto site = sa::addr::FrontEndStartCall;
                reinterpret_cast<MenuCallback>(site + 5 + *reinterpret_cast<int*>(site + 1))(menu);
            };
            auto accept = [](int choice)
            {
                row = choice;
                bool cancel = false;
                OnOption(menu, nullptr, 0, &cancel, 1);
            };
            if (++ticks < 10)
                return;
            ticks = 0;
            if (CFileMgr::HasArgument(" -stories-switch=5"))
            {
                if (!pause || !booted || !menu[0x5c])
                    return;
                const int target = selected ? lcsRow : vcsRow;
                if (step == 0)
                {
                    openTitles();
                    step = 1;
                }
                else if (step == 1 && screen == 7 && target >= 2)
                {
                    accept(target);
                    step = 2;
                }
                else if (step == 2 && confirming && screen == 6)
                {
                    static bool checkedCancel = false;
                    const auto previous = packId;
                    step = 0;
                    if (!checkedCancel)
                    {
                        accept(1);
                        if (menu[0x5d] || !booted || packId != previous || confirming)
                            Stop("Stories cancellation changed the active game");
                        LogLine("STORIES TEST cancelled pack=%u screen=%u", packId, screen);
                        checkedCancel = true;
                        return;
                    }
                    accept(2);
                    if (!menu[0x5d] || booted || packId == previous)
                        Stop("Stories confirmation did not schedule a different game");
                    ++storyLeg;
                    LogLine("STORIES TEST confirmed from=%u to=%u", previous, packId);
                }
                return;
            }
            if (pause && (step == 2 || step == 3) && *reinterpret_cast<bool*>(sa::addr::CutsceneRunning))
            {
                if (!*reinterpret_cast<bool*>(sa::addr::CutsceneSkipped))
                    reinterpret_cast<void(__cdecl*)()>(sa::addr::SkipCutscene)();
                return;
            }
            if (step == 3 && !menu[0x5c])
            {
                menu[0x33] = 1;
                return;
            }
            if (fromVcs && step == 2 && !menu[0x5c] && !selected)
            {
                if (!started)
                    started = GetTickCount();
                if (GetTickCount() - started < 7000)
                    return;
                started = 0;
                CTxdStore::ReportUsage();
                ReportNativeMemory(++completed);
                if (completed >= atoi(fromVcs + sizeof(" -stories-from-vcs=") - 1))
                {
                    step = 6;
                    return;
                }
            }
            LogLine("SWITCH TEST phase=%u pause=%d screen=%u active=%d pack=%u", step, pause, screen, menu[0x5c],
                    packId);
            if (step == 0 && (!pause || fromVcs))
            {
                openTitles();
                ++step;
            }
            else if (step == 1 && screen == 7)
            {
                Inspect();
                const int title = atoi(option + sizeof(" -stories-switch=") - 1);
                int choice = 1;
                if (title)
                {
                    for (int i = 0; i < 10; ++i)
                        if (menu[0x161 + 261 * i] == 0xfd + title)
                            choice = i + 2;
                    if (choice == 1)
                        Stop("Missing switch test title");
                }
                ++step;
                accept(choice);
            }
            else if (step == 2 && (!pause || (fromVcs && menu[0x5c])) && (screen == 6 || screen == 8))
            {
                static bool checkedCancel = false;
                if (fromVcs && !checkedCancel)
                {
                    accept(1);
                    if (menu[0x5d] || !booted || !selected || packId != vcsPack || screen == 6 || screen == 8)
                        Stop("Cancelling the native title changed the active VCS game");
                    checkedCancel = true;
                    step = 0;
                    LogLine("SWITCH TEST cancelled native start pack=%u screen=%u", packId, screen);
                    return;
                }
                if (fromVcs)
                    CTxdStore::ReportUsage();
                accept(2);
                LogLine("SWITCH TEST confirmed loading=%u pack=%u", menu[0x5d], packId);
            }
            else if (step == 2 && pause && !menu[0x5c] && *reinterpret_cast<void**>(sa::addr::PlayerPed))
            {
                menu[0x33] = 1;
                ++step;
            }
            else if (step == 3 && pause && menu[0x5c])
            {
                if (CGenericGameStorage::Probe(" -stories-save-"))
                {
                    reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 9);
                    step = 6;
                    return;
                }
                openTitles();
                ++step;
            }
            else if (step == 4 && screen == 7 && vcsRow >= 2)
            {
                ++step;
                accept(vcsRow);
            }
            else if (step == 5 && confirming && screen == 6)
            {
                step = fromVcs ? 0 : 6;
                accept(2);
            }
        }

        void SelectSettings()
        {
            using namespace setup;
            using namespace salf::offset;
            auto page = reinterpret_cast<uintptr_t(__cdecl*)(int)>(salfBase + MenuPage)(33);
            auto entries = reinterpret_cast<const tSaveMenuEntry*>(page + 10);
            for (int i = 0; i < 12; ++i)
                if (entries[i].action == 0x44 && !strncmp(entries[i].key, "SALF_ST", 8))
                    row = i;
        }

        void TestTrails(unsigned frame)
        {
            using namespace setup;
            using namespace salf::offset;
            static bool trails, changed, saved;
            if (!salfBase || frame > 86)
                return;
            auto changeScreen = reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen);
            auto open = reinterpret_cast<bool(__cdecl*)(void*)>(salfBase + OpenSettings);
            auto input =
                reinterpret_cast<bool(__cdecl*)(void*, bool, bool, bool, bool, int8_t)>(salfBase + SettingsInput);
            auto& selected = *reinterpret_cast<int*>(salfBase + SettingsSelection);
            auto& category = *reinterpret_cast<const int*>(salfBase + SettingsCategory);
            auto storedTrails = [](bool value)
            {
                std::ifstream file(TEST_ROOT "\\scripts\\SALF.ini");
                for (std::string line; std::getline(file, line);)
                {
                    int setting;
                    if (std::sscanf(line.c_str(), " Trails = %d", &setting) == 1)
                        return setting == int(value);
                }
                return false;
            };
            if (frame == 5)
            {
                trails = salf::TrailsEnabled();
                changeScreen(menu, 27);
            }
            if (frame == 10)
                requested = 660000;
            if (frame == 15)
            {
                changeScreen(menu, 33);
                SelectSettings();
            }
            if (frame == 18 || frame == 54)
                LogLine("TEST graphics row=%d open=%d", row, open(menu));
            if (frame == 21 || frame == 57)
            {
                selected = 1;
                input(menu, false, false, true, false, 0);
                LogLine("TEST graphics category=%d", category);
            }
            if (frame == 25 && category == 1)
                selected = 3;
            if (frame == 28)
                requested = 660001;
            if (frame == 31 && category == 1 && selected == 3)
                input(menu, false, false, false, false, 1);
            if (frame == 40)
            {
                requested = 660002;
                changed = trails != salf::TrailsEnabled();
                LogLine("TEST graphics selection=%d changed=%d", selected, changed);
            }
            if (frame == 44 || frame == 47 || frame == 77 || frame == 80)
                input(menu, false, false, false, true, 0);
            if (frame == 51)
                saved = storedTrails(!trails);
            if (frame == 68 && category == 1)
            {
                selected = 3;
                if (trails != salf::TrailsEnabled())
                    input(menu, false, false, true, false, 0);
            }
            if (frame == 72)
                requested = 660003;
            if (frame == 86)
            {
                const bool restored = trails == salf::TrailsEnabled() && storedTrails(trails);
                LogLine("TEST graphics changed=%d saved=%d restored=%d pass=%d", changed, saved, restored,
                        changed && saved && restored);
                if (trails != salf::TrailsEnabled())
                    salf::SetTrails(trails);
            }
        }
        void TraceWheels(int handle, unsigned ms)
        {
            // Only CAutomobile has these wheel fields. Check the vehicle type first.
            auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!car || *reinterpret_cast<const int*>(car + sa::addr::VehicleType) != 0)
                return;
            auto pedals = reinterpret_cast<const float*>(car + sa::addr::VehiclePedals);
            auto spin = reinterpret_cast<const float*>(car + sa::addr::AutomobileWheelRotation);
            auto state = reinterpret_cast<const int*>(car + sa::addr::AutomobileWheelStates);
            auto v = reinterpret_cast<const CVector*>(car + 0x44);
            LogLine("WHEELS %u %d %u %u %u %u %.3f %.3f %.3f %d %d %d %d %.4f %.4f %.4f %.4f", ms, handle,
                    car[0x36] >> 3, car[sa::addr::VehicleCarMission], car[sa::addr::VehicleTempAction],
                    (car[sa::addr::VehicleControlFlags] >> 5) & 1, pedals[0], pedals[1],
                    50.f * std::hypot(v->x, v->y), state[0], state[1], state[2], state[3], spin[0], spin[1],
                    spin[2], spin[3]);
        }
        // Read the last rendered skin matrices without asking CPed to update
        // them. Query the association before the next script seek can mask drift.
        void TraceAnimation(const CCutsceneMgr& scene)
        {
            if (!scene.m_nValidClips)
                return;
            // The isolated preview holds its last pose until the window closes.
            static bool atEnd = false;
            bool final = scene.m_nIndex + 1 == scene.m_Track.size();
            if (final && atEnd)
                return;
            atEnd = final;
            // The previous seek has now gone through both SA animation and camera processing.
            LogLine("VIEW %u %u %.5f applied", *reinterpret_cast<const unsigned*>(sa::addr::TimeInMilliseconds),
                    scene.m_nIndex, *reinterpret_cast<const float*>(sa::addr::DrawFov));
            if (final)
                return;
            auto& engine = scene.m_World.m_ScriptEngine;
            for (const auto& actor : scene.m_aCast)
            {
                if (actor.mid != 17 && actor.mid != 18)
                    continue;
                auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor.handle);
                if (!ped)
                    continue;
                auto clump = *reinterpret_cast<void* const*>(ped + 0x18);
                if (!clump)
                    continue;
                auto hierarchy =
                    reinterpret_cast<const u8*(__cdecl*)(void*)>(sa::addr::GetAnimHierarchyFromSkinClump)(clump);
                if (!hierarchy)
                    continue;
                auto matrices = *reinterpret_cast<const u8* const*>(hierarchy + 8);
                auto index = reinterpret_cast<int(__cdecl*)(const u8*, int)>(sa::addr::RpHAnimIDGetIndex);
                int head = index(hierarchy, 5), hand = index(hierarchy, 24);
                int count = *reinterpret_cast<const int*>(hierarchy + 4);
                if (!matrices || head < 0 || head >= count || hand < 0 || hand >= count)
                    continue;
                CVector h, r;
                memcpy(&h, matrices + 64 * head + 48, sizeof h);
                memcpy(&r, matrices + 64 * hand + 48, sizeof r);
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ANIM_CURRENT_TIME, actor.handle, actor.clip,
                                      sa::tScriptOutput{0});
                LogLine("POSE %d %.5f %.5f %.6f %.6f %.6f %.6f %.6f %.6f", actor.mid,
                        std::min(scene.m_Sample, .99998 * actor.endTick), engine.GetFloatResult(0) * actor.endTick,
                        h.x, h.y, h.z, r.x, r.y, r.z);
            }
        }
        constexpr unsigned sampleMs[] = {
            5800,  6600,  9400,   10100,  11200,  12600,  14500,  16300,  19000,  21200,  22700, 25200,
            26000, 27000, 30300,  33200,  35500,  37900,  39000,  40400,  42300,  46800,  48100, 49100,
            51600, 54300, 57200,  61200,  65000,  68000,  71500,  75000,  78400,  81900,  87100, 90200,
            94900, 98600, 101000, 105000, 109000, 113000, 115000, 120000, 125000, 130000, 133000};
        void Capture(IDirect3DSurface9* src, IDirect3DDevice9* device)
        {
            D3DSURFACE_DESC desc{};
            if (FAILED(src->GetDesc(&desc)) ||
                (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_X8R8G8B8) || desc.Width > 4096 ||
                desc.Height > 4096 || !desc.Width || !desc.Height || desc.Width * desc.Height > 4096u * 2160u)
            {
                LogLine("PROBE unsupported back buffer");
                return;
            }
            IDirect3DSurface9 *resolve = nullptr, *ram = nullptr;
            HRESULT hr = device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format,
                                                             D3DPOOL_SYSTEMMEM, &ram, nullptr);
            if (SUCCEEDED(hr) && desc.MultiSampleType != D3DMULTISAMPLE_NONE)
            {
                hr = device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0,
                                                FALSE, &resolve, nullptr);
                if (SUCCEEDED(hr))
                    hr = device->StretchRect(src, nullptr, resolve, nullptr, D3DTEXF_NONE);
            }
            if (SUCCEEDED(hr))
                hr = device->GetRenderTargetData(resolve ? resolve : src, ram);
            D3DLOCKED_RECT pixels{};
            if (SUCCEEDED(hr))
                hr = ram->LockRect(&pixels, nullptr, D3DLOCK_READONLY);
            if (SUCCEEDED(hr))
            {
                BITMAPINFOHEADER bi{};
                bi.biSize = sizeof bi;
                bi.biWidth = desc.Width;
                bi.biHeight = -LONG(desc.Height);
                bi.biPlanes = 1;
                bi.biBitCount = 32;
                bi.biSizeImage = 4 * desc.Width * desc.Height;
                BITMAPFILEHEADER bf{};
                bf.bfType = 0x4d42;
                bf.bfOffBits = sizeof bf + sizeof bi;
                bf.bfSize = bf.bfOffBits + bi.biSizeImage;
                char path[MAX_PATH];
                snprintf(path, sizeof(path), TEST_ROOT "\\probe\\%06u.bmp", requested);
                HANDLE output =
                    CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (output != INVALID_HANDLE_VALUE)
                {
                    DWORD wrote;
                    WriteFile(output, &bf, sizeof bf, &wrote, nullptr);
                    WriteFile(output, &bi, sizeof bi, &wrote, nullptr);
                    for (unsigned y = 0; y < desc.Height; y++)
                        WriteFile(output, (BYTE*)pixels.pBits + y * pixels.Pitch, desc.Width * 4, &wrote, nullptr);
                    CloseHandle(output);
                    LogLine("PROBE frame ms=%u sample=%u size=%ux%u", requested, actual, desc.Width, desc.Height);
                    LogLine("DISPLAY frame=%u fix=%d size=%ux%u aspect=%.6f fov=%.5f", requested,
                            GetModuleHandleW(L"GTASA.WidescreenFix.asi") != nullptr, desc.Width, desc.Height,
                            *reinterpret_cast<const float*>(sa::addr::DrawAspectRatio),
                            *reinterpret_cast<const float*>(sa::addr::DrawFov));
                }
                ram->UnlockRect();
            }
            else
                LogLine("PROBE GPU read failed hr=0x%lx", hr);
            if (ram)
                ram->Release();
            if (resolve)
                resolve->Release();
        }
        bool CheckPortlandStreet()
        {
            // Exercise SA's sphere/triangle path. A line-of-sight test alone
            // misses the false contacts produced by collapsed COL3 faces.
            const auto sphere = reinterpret_cast<u8*(__cdecl*)(CVector, float, const u8*, bool, bool, bool,
                                                               bool, bool, bool)>(sa::addr::TestSphereAgainstWorld);
            const auto building = [&](CVector p)
            {
                return sphere(p, .35f, nullptr, true, false, false, false, false, false);
            };
            unsigned hits = 0, samples = 0;
            for (const float y : {-455.8f, -453.8f, -451.8f})
                for (const float z : {14.25f, 14.78f, 15.3f})
                    for (int i = -24; i <= 24; ++i)
                    {
                        const CVector at{890.774f + i * .25f, y, z};
                        ++samples;
                        if (const auto* hit = building(at))
                        {
                            if (!hits)
                                LogLine("TEST Portland blocker model=%u at=%.3f,%.3f,%.3f",
                                        unsigned(*reinterpret_cast<const uint16_t*>(hit + sa::addr::EntityModelOffset)),
                                        at.x, at.y, at.z);
                            ++hits;
                        }
                    }
            const bool ground = building({890.774f, -453.8f, 14.f}) != nullptr;
            const bool wall = building({890.6f, -469.f, 15.f}) != nullptr;
            LogLine("TEST Portland street hits=%u/%u ground=%d wall=%d", hits, samples, ground, wall);
            return !hits && ground && wall;
        }

        bool TestPortlandCrossing(CWorld& world, unsigned ms, bool& passed)
        {
            static int ped = -1;
            static unsigned start;
            auto& script = world.m_ScriptEngine;
            if (ped == -1)
            {
                constexpr int model = 25;
                std::set<int> models;
                if (StreamTestModel(world, model, models))
                {
                    script.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, model, 893.5f, -453.8f, 13.78f,
                                          sa::tScriptOutput{0});
                    ped = script.GetResult();
                }
                for (int id : models)
                    script.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, id);
                if (ped > 0 && script.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, ped))
                {
                    start = ms;
                    script.ExecuteCommand(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD, ped, 885.f, -453.8f, 13.78f, 6, -1);
                    return true;
                }
            }
            if (ped <= 0 || !script.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, ped))
            {
                LogLine("TEST Portland crossing missing pedestrian");
                passed = false;
                return false;
            }
            script.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, ped, sa::tScriptOutput{0}, sa::tScriptOutput{1},
                                  sa::tScriptOutput{2});
            const float x = script.GetFloatResult(0), y = script.GetFloatResult(1), z = script.GetFloatResult(2);
            const bool crossed = x < 888.f && std::abs(y + 453.8f) < 1.f && std::abs(z - 14.78f) < .5f;
            if (!crossed && ms - start < 6000)
                return true;
            LogLine("TEST Portland crossing x=893.5 to=%.3f,%.3f,%.3f elapsed=%u pass=%d", x, y, z, ms - start, crossed);
            passed &= crossed;
            script.ExecuteCommand(sa::COMMAND_DELETE_CHAR, ped);
            return false;
        }

        // Opt-in fixed-camera A/B. The second frame in each pair calls the host
        // directly for sun, clouds, coronas, colour and ordinary radiosity.
        bool TestNativeGraphics()
        {
            static const bool capture = GetEnvironmentVariableA("STORIES_NATIVE_GRAPHICS", nullptr, 0) != 0;
            static bool done, passed = true;
            if (!capture || done)
                return false;
            const auto& game = Current();
            if (!booted || !game || !game->m_pWorld || game->m_bStopped || setup::menu[0x5c])
                return true;
            auto& world = *game->m_pWorld;
            auto& weather = world.m_Weather;
            const auto title = weather.m_Story;
            const bool liberty = title == eStory::LCS;
            static bool skipped;
            if (!skipped && world.m_Player.m_bSpawned && !world.m_bHandedOff)
            {
                game->ProcessKey(VK_BACK);
                skipped = true;
                LogLine("ASSIST native graphics intro skip via game input");
            }
            // ControlReady can precede the next intro scene. Wait for gameplay,
            // the normal fade-in and the probe's initial controller sample.
            if (!weather.m_bUpdated || world.m_CutsceneMgr.m_bPlaying || !world.m_bHandedOff)
                return true;
            const unsigned ms = *reinterpret_cast<const unsigned*>(sa::addr::TimeInMilliseconds);
            static const unsigned start = ms;
            if (ms - start < 12500)
                return true;
            static unsigned frame;
            static int savedHour, savedMinute;
            static eVisualStyle savedStyle;
            static CTimeCycle::State savedWeather;
            auto select = [&](eVisualStyle style)
            {
                salf::CycleGraphics(title, eGraphicsRow::Style, int(style) - int(salf::Graphics(title).Style()));
            };
            auto& script = world.m_ScriptEngine;
            if (!frame)
            {
                savedStyle = salf::Graphics(title).Style();
                savedWeather = weather.m_State;
                savedHour = *reinterpret_cast<u8*>(sa::addr::ClockHours);
                savedMinute = *reinterpret_cast<u8*>(sa::addr::ClockMinutes);
                select(eVisualStyle::SaPC);
                LogLine("TEST native start game=%s", liberty ? "LCS" : "VCS");
            }
            enum class eView { Street, Horizon, Sun, Reverse };
            struct tView
            {
                int minutes;
                eView view;
                int climate = 0;
            };
            constexpr tView views[] = {
                {395, eView::Horizon}, {395, eView::Sun},  {665, eView::Sun}, {1100, eView::Horizon},
                {1100, eView::Sun},   {720, eView::Reverse}, {359, eView::Street}, {390, eView::Street},
                {420, eView::Street}, {720, eView::Street}, {1200, eView::Street}, {1230, eView::Street},
                {1260, eView::Street}, {0, eView::Street}, {720, eView::Sun, 1}, {1320, eView::Street, 2}
            };
            // Same SA lighting, from both sides of the Portland safehouse and
            // along the elevated tracks. The second vector is the viewing direction.
            static const bool sectors = GetEnvironmentVariableA("STORIES_SECTOR_TEST", nullptr, 0) != 0;
            constexpr tCameraShot streets[] = {
                {{1159.33f, -210.63f, 20.6f}, { .25f, -1.f, .18f}},
                {{1159.15f, -218.23f, 21.45f}, {-.86f, .52f, -.42f}},
                {{1159.33f, -210.63f, 20.6f}, { 1.f, -.50f, .13f}},
                {{1159.33f, -210.63f, 20.6f}, {-1.f, -.38f, .13f}},
                {{1159.33f, -210.63f, 20.6f}, {-.12f, 1.f, .13f}},
                {{1159.20f, -254.26f, 18.2f}, {-.96f, .33f, .06f}},
                {{1158.70f, -217.43f, 21.3f}, {-.96f, .33f, -.29f}},
                {{1126.63f, -1095.55f, 13.85f}, {0.f, -1.f, .025f}},
                {{1048.45f, -829.04f, 16.f}, { .7f, 1.f, .86f}},
                {{1048.45f, -829.04f, 16.f}, {-.7f, 1.f, .86f}},
                {{1048.45f, -820.0f, 16.f}, { 1.f, .35f, .82f}},
                {{1048.62f, -820.0f, 16.f}, { 1.f, .35f, .82f}},
                {{1048.8f, -820.0f, 16.f}, { 1.f, .35f, .82f}},
                {{1048.45f, -832.f, 16.f}, {-.3f, 1.f, .47f}},
                {{1048.45f, -820.f, 34.f}, { 1.f, .1f, -.42f}},
                {{1159.33f, -210.63f, 20.6f}, { .25f, -1.f, .18f}}
            };
            static_assert(std::size(streets) == std::size(views));
            constexpr unsigned frames = 52;
            const unsigned i = frame / frames, step = frame++ % frames;
            const bool portland = liberty && sectors;
            // Replay the measured SLUS-21423 road and warehouse views
            // under both presets, plus the street with the collision probe.
            constexpr tCameraShot junction{{1160.356f, -215.209f, 20.917f}, {-.855f, .415f, -.312f}};
            constexpr tCameraShot warehouse{{1126.109f, -1094.330f, 12.565f}, {-.065f, -.996f, -.057f}};
            constexpr tCameraShot street{{892.f, -453.8f, 15.7f}, {-1.f, .045f, .025f}};
            struct tComparison
            {
                tCameraShot camera;
                int minutes;
                bool native = false;
                bool checkStreet = false;
            };
            constexpr tComparison comparisons[] = {
                {streets[0], 720}, {streets[0], 0}, {streets[9], 720},
                {{{1164.797f, -217.450f, 22.710f}, {-.756f, .422f, -.500f}}, 895},
                {junction, 911}, {warehouse, 494}, {warehouse, 593}, {warehouse, 705},
                {street, 1055, false, true}, {street, 1055, true, true}, {junction, 911, true}, {warehouse, 705, true}
            };
            if (portland && i >= std::size(views) && i < std::size(views) + std::size(comparisons))
            {
                const auto index = i - std::size(views);
                const auto& [shot, minutes, pc, checkStreet] = comparisons[index];
                if (!step)
                {
                    nativeReference = false;
                    select(pc ? eVisualStyle::SaPC : eVisualStyle::LcsPS2);
                    weather.Set(script, 0, true);
                    script.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, minutes / 60, minutes % 60);
                }
                if (step == 5)
                {
                    const auto at = shot.eye;
                    script.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
                    world.m_Camera.Aim(script, {at, at + shot.aim * 100.f});
                }
                if (step == 43)
                {
                    requested = 820032 + unsigned(index);
                    if (checkStreet)
                        passed &= CheckPortlandStreet();
                    if (pc)
                        passed &= weather.m_bNativePreset && game->m_bNativeColourDrawn && !game->m_bPostEffectsDrawn;
                    else
                        passed &= weather.m_Graphics.m_bTrails && weather.m_Graphics.m_bBlur &&
                                  game->m_bPostEffectsDrawn && !weather.m_bNativePreset;
                    LogLine("TEST Portland %s shot=%u trails=%d blur=%d pass=%d", pc ? "SA-PC" : "PS2", requested,
                            weather.m_Graphics.m_bTrails, weather.m_Graphics.m_bBlur, passed);
                }
                if (pc && checkStreet && step == 48 && TestPortlandCrossing(world, ms, passed))
                    --frame;
                return true;
            }
            if (i == std::size(views) + (portland ? std::size(comparisons) : 0))
            {
                nativeReference = false;
                if (!step)
                {
                    select(liberty ? eVisualStyle::LcsPS2 : eVisualStyle::VcsPS2);
                    return true;
                }
                if (step < 5)
                    return true;
                passed &= CheckBuildingDayNight();
                select(savedStyle);
                script.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                script.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, savedHour, savedMinute);
                const auto old = weather.m_Saved;
                const auto stored = weather.m_bStored;
                weather.m_Saved = savedWeather;
                weather.m_bStored = true;
                weather.Restore(script);
                weather.m_Saved = old;
                weather.m_bStored = stored;
                LogLine("TEST native complete pairs=%u pass=%d", unsigned(std::size(views)), passed);
                done = true;
                return true;
            }
            auto view = views[i];
            if (liberty && sectors)
            {
                constexpr int windows[] = {1199, 1200, 239, 240};
                view = {i >= 2 && i < 6 ? windows[i - 2] : i == 15 ? 0 : 720, eView::Street};
            }
            if (!liberty && view.view == eView::Horizon)
                view.minutes = i == 0 ? 503 : 1155;
            if (!step)
            {
                nativeReference = false;
                weather.Set(script, view.climate, true);
                script.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, view.minutes / 60, view.minutes % 60);
            }
            if (step == 5)
            {
                auto eye = liberty ? CVector{1380.f, -240.f, 82.f} : CVector{-1553.f, -303.f, 62.f};
                const auto index = *reinterpret_cast<const u32*>(sa::addr::CurrentStoredValue) & 15;
                auto dir = reinterpret_cast<const CVector*>(sa::addr::VectorToSun)[index];
                if (view.view == eView::Horizon)
                    dir = CTimeCycle::SunDirection(float(view.minutes), title);
                if (!liberty && view.view == eView::Horizon)
                {
                    eye = i == 0 ? CVector{-1514.91f, -320.12f, 13.865f} : CVector{-1507.82f, -319.152f, 14.831f};
                    dir = i == 0 ? CVector{.646709f, .693478f, .317578f} : CVector{-.706228f, .70049f, .102741f};
                }
                if (view.view == eView::Reverse)
                    dir = {-dir.x, -dir.y, -.12f};
                if (view.view == eView::Street)
                {
                    eye = liberty ? CVector{1211.271f, -151.582f, 17.452f} : CVector{-1514.f, -319.f, 16.f};
                    dir = liberty ? CVector{-.418f, -.9f, .122f} : CVector{-.65f, -.75f, -.03f};
                }
                if (liberty && sectors)
                {
                    const auto& shot = streets[i >= 2 && i < 6 ? 0 : i];
                    eye = shot.eye;
                    dir = shot.aim;
                    if (!i || i == 7 || i == 8 || i == 15)
                        script.ExecuteCommand(sa::COMMAND_LOAD_SCENE, eye.x, eye.y, eye.z);
                }
                world.m_Camera.Aim(script, {eye, eye + dir * 100.f});
            }
            if (step == 43 || step == 46)
            {
                requested = 820000 + i * 2 + unsigned(nativeReference);
                const auto eye = CCoronas::CameraPosition();
                const auto x = *reinterpret_cast<float*>(sa::addr::SunScreenX);
                const auto y = *reinterpret_cast<float*>(sa::addr::SunScreenY);
                if (!nativeReference)
                {
                    if (portland && !i)
                    {
                        const auto ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                            sa::addr::FindGroundZFor3DCoord);
                        for (const auto j : {0, 5})
                        {
                            const auto at = streets[j].eye;
                            bool hit = false;
                            const float z = ground(at.x, at.y, at.z, &hit, nullptr);
                            passed &= hit && z < at.z && z > at.z - 5.f;
                            LogLine("TEST Portland ground=%.3f hit=%d pass=%d", z, hit, passed);
                        }
                    }
                    passed &= CheckBuildingDayNight();
                    passed &= weather.m_bNativePreset && game->m_bNativeColourDrawn && !game->m_bPostEffectsDrawn;
                }
                LogLine("TEST native shot=%u direct=%d minutes=%d eye=%.2f,%.2f,%.2f sun=%.1f,%.1f "
                        "weather=%d clip=%.1f fog=%.1f pass=%d", requested, nativeReference, view.minutes,
                        eye.x, eye.y, eye.z, x, y, view.climate, weather.m_Current[33], weather.m_Current[34], passed);
            }
            if (step == 44)
                nativeReference = true;
            if (step == 48)
                nativeReference = false;
            return true;
        }

        void TestGraphics()
        {
            using namespace setup;
            using namespace salf::offset;
            static unsigned frame, paused;
            static bool passed = true;
            static eVisualStyle original;
            const auto& game = Current();
            if (!booted || !game || !game->m_pWorld || game->m_bStopped || !salfBase || paused > 40)
                return;
            const auto& weather = game->m_pWorld->m_Weather;
            const auto& profile = salf::Graphics(weather.m_Story);
            // Exercise the same preset selector as the menu. A full turn restores
            // the starting selection without writing any of the Custom fields.
            if (frame < 240)
            {
                if (menu[0x5c] || !weather.m_bUpdated || (!game->m_bPostEffectsDrawn && !game->m_bNativeColourDrawn))
                    return;
                if (!frame)
                    original = profile.Style();
                if (frame >= 120)
                {
                    const auto expected = profile.Resolve(bool(weather.m_Foreign));
                    const bool native = profile.Style() == eVisualStyle::SaPC;
                    passed = passed && weather.m_Graphics == expected && weather.m_bNativePreset == native &&
                             (!native || (game->m_bNativeColourDrawn && !game->m_bPostEffectsDrawn));
                    if (frame % 20 == 0)
                    {
                        const auto& sample = weather.m_Current;
                        LogLine("TEST style=%s match=%d clip=%.2f fog=%.2f native=%d stories=%d",
                                profile.Value(eGraphicsRow::Style), weather.m_Graphics == expected, sample[33],
                                sample[34], game->m_bNativeColourDrawn, game->m_bPostEffectsDrawn);
                        salf::CycleGraphics(weather.m_Story, eGraphicsRow::Style, 1);
                    }
                }
                if (++frame == 240)
                {
                    passed = passed && original == profile.Style();
                    LogLine("TEST graphics cycle restored=%d pass=%d", original == profile.Style(), passed);
                }
                return;
            }
            if (!menu[0x5c])
            {
                if (!VcsPauseDisabled() && !*reinterpret_cast<bool*>(sa::addr::CutsceneRunning))
                    menu[0x33] = 1;
                return;
            }
            auto& selection = *reinterpret_cast<int*>(salfBase + SettingsSelection);
            const auto& category = *reinterpret_cast<const int*>(salfBase + SettingsCategory);
            auto input =
                reinterpret_cast<bool(__cdecl*)(void*, bool, bool, bool, bool, int8_t)>(salfBase + SettingsInput);
            if (++paused == 6)
                reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 33);
            if (paused == 10)
            {
                SelectSettings();
                const bool opened = reinterpret_cast<bool(__cdecl*)(void*)>(salfBase + OpenSettings)(menu);
                LogLine("TEST graphics pause row=%d open=%d", row, opened);
                passed = passed && opened;
            }
            if (paused == 14)
            {
                selection = 1;
                input(menu, false, false, true, false, 0);
            }
            if (paused == 18 && category == 1)
            {
                selection = 0;
                requested = 660004;
            }
            if (paused == 22 && category == 1)
            {
                input(menu, false, false, false, false, 1);
                passed = passed && profile.Style() != original;
                requested = 660005;
            }
            if (paused == 26)
            {
                if (profile.Style() != original)
                    input(menu, false, false, false, false, -1);
                LogLine("TEST graphics pause category=%d restored=%d pass=%d", category,
                        profile.Style() == original, passed && category == 1 && profile.Style() == original);
            }
            if (paused == 30 || paused == 34)
                input(menu, false, false, false, true, 0);
            if (paused == 40)
            {
                menu[0x32] = 1;
                ++paused;
            }
        }

        void* __cdecl OnShow(void* camera)
        {
            auto device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
            // Read the same composed frame on either side of the real display pass.
            const bool pair =
                enabled && requested >= 630025 && requested <= 630027 && Current() && Current()->m_pWorld;
            auto* graphics = pair ? &Current()->m_pWorld->m_Weather.m_Graphics : nullptr;
            const bool saved = pair && graphics->m_bCorrection;
            if (pair)
            {
                IDirect3DSurface9* surface = nullptr;
                if (device && SUCCEEDED(device->GetRenderTarget(0, &surface)))
                {
                    Capture(surface, device);
                    surface->Release();
                }
                LogLine("TEST display pair=%u trails=%d original=%d", requested, graphics->m_bTrails, saved);
                requested += 100;
                graphics->m_bCorrection = true;
            }
            VcsDraw(device);
            if (pair)
                graphics->m_bCorrection = saved;
            if (enabled && requested)
            {
                IDirect3DSurface9* surface = nullptr;
                if (device && SUCCEEDED(device->GetRenderTarget(0, &surface)))
                {
                    Capture(surface, device);
                    surface->Release();
                }
                requested = 0;
            }
            static const bool testGraphics = CFileMgr::HasArgument(" -stories-graphics-test");
            if (enabled && testGraphics && !TestNativeGraphics())
                TestGraphics();
            return original(camera);
        }
        void Install()
        {
            original = reinterpret_cast<Show>(OriginalCall(sa::addr::ShowCameraCall, sa::addr::ShowCamera));
            Branch(sa::addr::ShowCameraCall, uintptr_t(&OnShow), 0xe8);
            if (!strstr(GetCommandLineA(), " -stories-probe"))
                return;
            if (!RegularDirectory(TEST_ROOT "\\probe"))
                Stop("create a new probe folder");
            if (auto opt = strstr(GetCommandLineA(), " -stories-office="))
            {
                const auto seek = unsigned(atoi(opt + 13)) * 1000;
                while (next < sizeof(sampleMs) / sizeof(unsigned) && sampleMs[next] < seek)
                    ++next;
            }
            if (strstr(GetCommandLineA(), " -stories-tail") || strstr(GetCommandLineA(), " -stories-trace-only"))
                next = sizeof(sampleMs) / sizeof(unsigned);
            enabled = true;
            LogLine("PROBE game frames + simulated directional input enabled");
        }
        void Pad()
        {
            // Opt-in throttle sweep after the existing VCS smoke test seats the rider.
            if (auto& game = Current(); game && game->m_bSmoke && game->m_nSmokeFrame >= 170 &&
                game->m_nSmokeFrame < 208 && !*reinterpret_cast<bool*>(sa::addr::MenuActive) &&
                !*reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) &&
                GetEnvironmentVariableA("STORIES_DRIVE_TEST", nullptr, 0))
            {
                // Stop short of the wall so the rider can finish the radio checks.
                auto pad = reinterpret_cast<int16_t*>(sa::addr::PadState);
                if (game->m_nSmokeFrame < 195)
                    pad[sa::addr::PadCross] = 255;
                else if (game->m_nSmokeFrame >= 197)
                    pad[sa::addr::PadSquare] = 255;
            }
            if (auto& game = Current(); enabled && game && game->m_bTestWorld && game->m_bWorldStarted &&
                game->m_TestFleet[0] && !*reinterpret_cast<bool*>(sa::addr::MenuActive))
            {
                const unsigned elapsed = *reinterpret_cast<unsigned*>(sa::addr::TimeInMilliseconds) - game->m_nDoorDue;
                auto pad = reinterpret_cast<int16_t*>(sa::addr::PadState);
                if ((elapsed >= 4600 && elapsed < 4760) || (elapsed >= 25500 && elapsed < 25660) ||
                    (elapsed >= 29100 && elapsed < 29260))
                    pad[sa::addr::PadTriangle] = 255;
                if (elapsed >= 6800 && elapsed < 18750)
                    pad[sa::addr::PadCross] = 255;
                if (elapsed >= 18800 && elapsed < 25300)
                {
                    const auto jet = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(game->m_TestFleet[0]);
                    if (jet && reinterpret_cast<const CVector*>(jet + sa::addr::MoveSpeedOffset)->GetLength() > .055f)
                        pad[sa::addr::PadSquare] = 255;
                }
                if (elapsed >= 7800 && elapsed < 8900)
                    pad[0] = 75;
            }
            if (!enabled || !testEnd || *reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) ||
                *reinterpret_cast<bool*>(sa::addr::MenuActive))
                return;
            auto now = *reinterpret_cast<unsigned*>(sa::addr::TimeInMilliseconds);
            const int left = int(testEnd - now);
            if (left > 0 && left <= 780)
                reinterpret_cast<short*>(sa::addr::PadState)[1] = -128;
        }
    } // namespace probe
    extern "C" void VcsSnapshot(unsigned id)
    {
        if (probe::enabled)
            probe::requested = id;
    }
    extern "C" void VcsProbe(unsigned frame, bool office, bool control, unsigned ms)
    {
        if (!probe::enabled)
            return;
        if (CFileMgr::HasArgument(" -stories-switch=5"))
        {
            if (!setup::menu[0x5c])
                probe::TestStoriesDebug();
            return;
        }
        if (control && strstr(GetCommandLineA(), " -stories-from-vcs"))
        {
            if (!setup::menu[0x5c] && !VcsPauseDisabled())
                setup::menu[0x33] = 1;
            return;
        }
        static bool playing = false;
        static unsigned sequence = 0;
        if (office && !playing && strstr(GetCommandLineA(), " -stories-lcs-story"))
        {
            // Assisted HUD comparison only. Use the sandbox's normal scene input.
            if (Current() && GetEnvironmentVariableA("STORIES_RADAR_TEST", nullptr, 0))
            {
                Current()->ProcessKey(VK_SPACE);
                LogLine("PROBE assisted radar requested scene skip ms=%u", ms);
            }
            if (probe::next)
                ++sequence;
            probe::next = 0;
        }
        playing = office;
        if (office && probe::next < sizeof(probe::sampleMs) / sizeof(unsigned) &&
            frame * 1000 >= probe::sampleMs[probe::next] * 60)
        {
            probe::requested = sequence * 700000 + probe::sampleMs[probe::next++];
            probe::actual = frame;
        }
        if (control && !probe::testEnd && !GetEnvironmentVariableA("STORIES_LCS_TEST", nullptr, 0))
        {
            probe::testEnd = ms + 2780;
            LogLine("PROBE schedule forward 780ms after control at ms=%u", ms);
        }
        static bool beforeInput = false;
        if (probe::testEnd && ms + 1280 >= probe::testEnd && !beforeInput &&
            !strstr(GetCommandLineA(), " -stories-trace-only"))
        {
            beforeInput = true;
            probe::requested = 199999;
            probe::actual = 0;
        }
        static bool recorded = false;
        if (probe::testEnd && ms >= probe::testEnd + 1000 && !recorded &&
            !strstr(GetCommandLineA(), " -stories-trace-only"))
        {
            recorded = true;
            probe::requested = 200000;
            probe::actual = 0;
        }
    }

} // namespace stories::host

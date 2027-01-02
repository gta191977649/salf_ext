#include "World/Garages.h"
#include "World/World.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories
{
    namespace
    {
        using namespace sa::addr;
        constexpr int MaxGarages = 50;
        constexpr int StoredCars = 4;
        struct tGarage
        {
            float x, y, z, ax, ay, bx, by, top, width, depth;
            u8 bounds[0x38 - 40];
            float doorPosition;
            u32 timeToOpen;
            void* target;
            char name[8];
            u8 type, door, flags, original;
            u8 audio[0xd8 - 0x50];
        };
        static_assert(sizeof(tGarage) == 0xd8 && offsetof(tGarage, flags) == 0x4e);

        tGarage* Native(int id)
        {
            return reinterpret_cast<tGarage*>(GarageArray) + id;
        }

        void ClearTarget(tGarage* garage)
        {
            if (!garage->target)
                return;
            // SA 1.0 0x447C40 registers a new pointer but does not unlink the previous one.
            reinterpret_cast<void(__thiscall*)(void*, void**)>(CleanUpOldReference)(garage->target,
                                                                                    &garage->target);
            garage->target = nullptr;
        }

        int& Count()
        {
            return *reinterpret_cast<int*>(NumGarages);
        }

        int LcsHostType(int type)
        {
            // The collection garage uses SA's native target vehicle delivery.
            if (type == 8)
                return 1;
            if (type == 13 || type == 19)
                return 19;
            // LCS GARAGE_MISSION_KEEPCAR_REMAINCLOSED matches SA
            // CLOSE_WITH_CAR_DONT_OPEN_AGAIN, including door state 5.
            if (type == 21)
                return 21;
            if ((type >= 1 && type <= 5) || (type >= 15 && type <= 18) || (type >= 24 && type <= 32))
                return type;
            return -1;
        }

        int HostType(int type)
        {
            // VCS assigns consecutive storage types. SA splits the same slots across two ranges.
            if (type >= 14 && type <= 16)
                return 16 + type - 14;
            if (type == 17)
                return 24;
            if (type >= 1 && type <= 5)
                return type;
            return -1;
        }
    } // namespace

    CGarages* CGarages::ms_pActive = nullptr;

    bool CGarages::Bind()
    {
        if (ms_pActive && ms_pActive != this)
            return false;
        static bool installed = false;
        if (!installed)
        {
            const auto changeType = host::Matches(ChangeGarageType, "\xe9\xbb\x9f\x11\x01")
                                        ? ChangeGarageTypeUS : ChangeGarageType;
            if (!host::Matches(GarageCountRead, "\x8b\x0d\x24\xc0\x96\x00\x69\xc9\xd8\x00\x00\x00") ||
                !host::Matches(changeType, "\x0f\xbf\x44\x24\x04\x8a\x4c\x24\x08") ||
                !host::Matches(GarageInit, "\x8a\x41\x4e\x24\x39") ||
                !host::DirectsTo(StoreOnClose, StoreGarageCars) || !host::DirectsTo(StoreOnSave, StoreGarageCars))
                return false;
            for (auto site : {StoreOnClose, StoreOnSave})
                host::Branch(site, uintptr_t(&StoreCars), 0xe8);
            installed = true;
        }
        ms_pActive = this;
        return true;
    }

    void __fastcall CGarages::StoreCars(void* garage, void*, void* storage, int limit)
    {
        if (ms_pActive && host::booted)
            for (const auto& slot : ms_pActive->m_Slots)
                if (garage == Native(slot.native))
                {
                    limit = std::min(limit, slot.capacity);
                    break;
                }
        reinterpret_cast<void(__thiscall*)(void*, void*, int)>(StoreGarageCars)(garage, storage, limit);
    }

    CGarages::~CGarages()
    {
        if (ms_pActive != this)
            return;
        ms_pActive = nullptr;
        // Only pop our own suffix. SA may already have reset the garage array on a restart.
        for (auto it = m_Slots.rbegin(); it != m_Slots.rend(); ++it)
        {
            auto* g = Native(it->native);
            if (it->native != Count() - 1 || std::memcmp(g->name, "VCSG", 4))
                break;
            g->type = g->original = 0;
            ClearTarget(g);
            g->name[0] = 0;
            --Count();
        }
    }

    std::optional<CVector> CGarages::FindResprayBay(CVector nearPoint, float range) const
    {
        std::optional<CVector> result;
        for (const auto& slot : m_Slots)
        {
            if (slot.sourceType != 5 || slot.native < 0 || slot.native >= Count())
                continue;
            const auto& g = *Native(slot.native);
            if (g.type != 5)
                continue;
            // SA keeps normalised local axes and separate lengths for rotated bays.
            const CVector centre{g.x + .5f * (g.ax * g.width + g.bx * g.depth),
                                 g.y + .5f * (g.ay * g.width + g.by * g.depth), g.z};
            const float distance = (centre - nearPoint).GetLength();
            if (distance < range)
            {
                range = distance;
                result = centre;
            }
        }
        return result;
    }

    float CGarages::CrusherDropHeight(float x, float y, float hook) const
    {
        for (const auto& slot : m_Slots)
        {
            if (slot.sourceType != 13)
                continue;
            const auto& g = *Native(slot.native);
            const float dx = x - g.x, dy = y - g.y;
            const float u = dx * g.ax + dy * g.ay, v = dx * g.bx + dy * g.by;
            // The script supplies the hook height. Lower the vehicle into the
            // chamber so SA can test the full collision volume before crushing.
            if (u >= 0.f && u <= g.width && v >= 0.f && v <= g.depth && hook >= g.z && hook <= g.top)
                return (g.z + g.top) * .5f;
        }
        return hook;
    }

    bool CGarages::InsideCrusher(void* vehicle) const
    {
        const auto inside = reinterpret_cast<bool(__cdecl*)(short, void*)>(IsCarWithinGarageArea);
        for (const auto& slot : m_Slots)
            if (slot.sourceType == 13 && inside(short(slot.native), vehicle))
                return true;
        return false;
    }

    void CGarages::ProcessImports(CWorld& world, bool onMission)
    {
        for (auto& slot : m_Slots)
        {
            if (slot.sourceType != 8 || slot.native >= Count())
                continue;
            auto* g = Native(slot.native);
            if (g->type != 1 || std::memcmp(g->name, "VCSG", 4))
                continue;
            // SA clears the target reference when removing the delivered vehicle.
            // Only CLOSED_DROPPED_CAR confirms that the handover succeeded.
            if (g->door == 5 && slot.pendingImport)
            {
                m_nCollectedImports |= std::exchange(slot.pendingImport, 0u);
                world.m_Scripts.m_Log << "GARAGE imports=" << m_nCollectedImports << std::endl;
            }
            if (!g->target)
                slot.pendingImport = 0;
            if (g->door == 2)
                continue;
            if (onMission || !world.m_Player.m_bSpawned || !world.IsPedValid(world.m_Player.m_nActor))
            {
                if (slot.pendingImport)
                    ClearTarget(g);
                slot.pendingImport = 0;
                continue;
            }
            const int ped = world.m_Player.m_nActor;
            const auto pos = world.GetPosition(ped);
            const float dx = pos.x - g->x - .5f * (g->ax * g->width + g->bx * g->depth);
            const float dy = pos.y - g->y - .5f * (g->ay * g->width + g->by * g->depth);
            if (std::abs(dx) > 40.f || std::abs(dy) > 40.f)
            {
                if (slot.pendingImport)
                    ClearTarget(g);
                slot.pendingImport = 0;
                continue;
            }
            // Keep the submitted vehicle registered while the player walks out.
            auto& engine = world.m_ScriptEngine;
            if (!engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, ped))
                continue;
            engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, ped, sa::tScriptOutput{0});
            const int car = engine.GetResult();
            if (!world.IsVehicleValid(car))
                continue;
            auto* vehicle = reinterpret_cast<void*(__cdecl*)(int)>(GetVehicle)(car);
            if (vehicle == g->target)
                continue;
            engine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, car, sa::tScriptOutput{0});
            const int source = world.m_ModelInfo.VehicleSource(car, engine.GetResult());
            ClearTarget(g);
            slot.pendingImport = tImportGarage::ModelBit(source) & ~m_nCollectedImports;
            if (slot.pendingImport)
                reinterpret_cast<void(__cdecl*)(short, void*)>(SetMissionGarageTarget)(short(slot.native), vehicle);
        }
    }

    void CGarages::RestoreDefinitions(scm::CScriptVM& live, u32 index, std::ostream& log)
    {
        // Old saves have script variables but no native SA garages. The disc skips
        // their initializer on load. Recognize a self-contained garage declaration
        // block and execute it in fresh script space, exporting only its handles.
        if (!m_Slots.empty())
            return;
        const auto& image = live.m_Image;
        scm::CRunningScript thread;
        thread.m_nMissionId = int(index);
        thread.m_nCurrentIP = image.m_Offsets.at(index);
        const auto end = image.m_Offsets.at(index + 1);
        auto read = [&]()
        {
            auto d = live.ReadCommand(thread);
            thread.m_nCurrentIP = d.next;
            return d;
        };
        if (read().operation != scm::eOperation::ScriptName || thread.m_nCurrentIP >= end)
            return;
        if (image.Profile().story == eStory::LCS)
        {
            // LCS saves persist garage handles, interleaving the declarations with object creation.
            // Read constant geometry only. Never replay the surrounding script or write live globals.
            using enum scm::eOperation;
            std::vector<scm::tScriptCommand> definitions;
            std::vector<scm::SCRIPT_VAR*> handles;
            while (thread.m_nCurrentIP < end)
            {
                auto d = read();
                if (d.operation == SetGarage)
                {
                    if (d.args[9].type < 0xcc || d.args[9].type >= 0xe6 || !d.args[9].ptr ||
                        d.args[9].AsInt() != int(handles.size()))
                        return;
                    for (size_t i = 0; i < 9; ++i)
                        if (d.args[i].ptr)
                            return;
                    handles.push_back(d.args[9].ptr);
                }
                else if (d.operation == RotatingGarageDoor || d.operation == DisableGarageCamera ||
                         d.operation == GarageCapacity || d.operation == LockGarage)
                {
                    if (std::find(handles.begin(), handles.end(), d.args[0].ptr) == handles.end() ||
                        (d.args.size() > 1 && d.args[1].ptr))
                        return;
                }
                else
                    continue;
                definitions.push_back(std::move(d));
            }
            if (handles.empty() || thread.m_nCurrentIP != end)
                return;
            for (auto& d : definitions)
            {
                scm::SCRIPT_VAR restored;
                if (d.operation == SetGarage)
                    d.args[9].ptr = &restored;
                Require(ProcessCommand(thread, d, log), "LCS garage restoration failed");
                if (d.operation == SetGarage)
                    Require(restored.AsInt() == d.args[9].val.AsInt(), "LCS garage handle changed");
            }
            log << "SAVE garages rebuilt=" << handles.size() << " script=" << index << std::endl;
            return;
        }
        const auto guard = read();
        if (guard.operation != scm::eOperation::EqualInt || guard.neg || !guard.args[0].ptr ||
            !guard.args[0].AsInt() || guard.args[1].AsInt() || thread.m_nCurrentIP >= end)
            return;
        auto branch = read();
        if (branch.operation != scm::eOperation::JumpIfFalse || branch.neg || thread.m_nCurrentIP >= end)
            return;
        const auto exit = live.GetBranchTarget(thread, branch.args[0].AsInt());
        unsigned count = 0;
        while (thread.m_nCurrentIP < exit)
        {
            auto d = read();
            if (d.operation == scm::eOperation::VcsSetGarage)
            {
                if (d.args[9].type < 0xcd || d.args[9].type >= 0xe6)
                    return;
                ++count;
            }
            else if (d.operation != scm::eOperation::SetGarageMaxCarsTo &&
                     d.operation != scm::eOperation::SetGarageDoorTypeToSwingOpen)
                return;
        }
        if (!count || thread.m_nCurrentIP != exit || read().operation != scm::eOperation::Terminate ||
            thread.m_nCurrentIP != end)
            return;
        auto init = std::make_unique<scm::CScriptVM>(image);
        init->m_Engine = [&](scm::CRunningScript& t, const scm::tScriptCommand& d)
        {
            if (!ProcessCommand(t, d, log))
                return false;
            if (d.operation == scm::eOperation::VcsSetGarage)
            {
                auto* handle = d.args[9].ptr;
                live.m_aScriptSpace.at(handle - init->m_aScriptSpace.data()) = *handle;
            }
            return true;
        };
        auto& script = init->StartNewScript(image.m_Offsets[index], int(index));
        while (init->ProcessNextCommand(script) == scm::CScriptVM::Continue)
        {
        }
        Require(script.m_bFinished && m_Slots.size() == count, "garage definitions incomplete");
        log << "SAVE garages rebuilt=" << count << " script=" << script.m_Name << "\n" << std::flush;
    }

    bool CGarages::ProcessCommand(scm::CRunningScript& t, const scm::tScriptCommand& d, std::ostream& log, bool liberty)
    {
        auto& a = d.args;
        const bool lcs = d.operation == scm::eOperation::SetGarage;
        if (lcs || d.operation == scm::eOperation::VcsSetGarage)
        {
            if (a.size() != 10 || !a[9].ptr || !Bind() || Count() < 0 || Count() >= MaxGarages)
                return false;
            auto f = [&](int i) { return a[i].AsFloat(); };
            const int type = lcs ? LcsHostType(a[8].AsInt()) : HostType(a[8].AsInt());
            float determinant = (f(3) - f(0)) * (f(6) - f(1)) - (f(4) - f(1)) * (f(5) - f(0));
            if (type < 0 || !std::isfinite(determinant) || std::abs(determinant) < .001f || !std::isfinite(f(2)) ||
                !std::isfinite(f(7)) || f(7) <= f(2))
                return false;
            int index = Count();
            char name[] = "VCSG00";
            name[4] += char(index / 10);
            name[5] += char(index % 10);
            using Add =
                void(__cdecl*)(float, float, float, float, float, float, float, float, u8, u32, char*, u32);
            reinterpret_cast<Add>(AddGarage)(f(0), f(1), f(2), f(3), f(4), f(5), f(6), f(7), u8(type), 0, name, 0);
            auto* g = Native(index);
            Require(Count() == index + 1 && g->type == type && !std::memcmp(g->name, name, 7) && g->width > 0 &&
                        g->depth > 0,
                    "SA garage creation");
            g->target = nullptr;
            reinterpret_cast<void(__thiscall*)(void*)>(GarageInit)(g);
            const int id = int(m_Slots.size());
            m_Slots.push_back({index, StoredCars, a[8].AsInt()});
            a[9].Set(id);
            log << "GARAGE id=" << id << " native=" << index << " type=" << a[8].AsInt() << " host=" << type
                << " size=" << g->width << "," << g->depth << "\n"
                << std::flush;
            return true;
        }
        int id = a.at(0).AsInt();
        if (id < 0 || size_t(id) >= m_Slots.size())
            return false;
        auto& slot = m_Slots[id];
        auto* g = Native(slot.native);
        if (slot.native >= Count() || std::memcmp(g->name, "VCSG", 4))
            return false;
        switch (d.operation)
        {
        case scm::eOperation::HasImportGarageSlotBeenFilled:
        {
            const auto bit = tImportGarage::SlotBit(a.at(1).AsInt());
            if (!liberty || slot.sourceType != 8 || !bit)
                return false;
            t.UpdateCompareFlag((m_nCollectedImports & bit) != 0, d.neg);
            return true;
        }
        case scm::eOperation::ChangeGarageType:
        {
            const int type = a.at(1).AsInt() == 0 ? 0 : LcsHostType(a[1].AsInt());
            if (type < 0)
                return false;
            ClearTarget(g);
            reinterpret_cast<void(__cdecl*)(short, u8)>(ChangeGarageType)(short(slot.native), u8(type));
            slot.pendingImport = 0;
            slot.sourceType = a[1].AsInt();
            return g->type == type;
        }
        case scm::eOperation::DisableGarageCamera:
            g->flags |= 32;
            return true;
        case scm::eOperation::RotatingGarageDoor:
            g->flags |= 8;
            return true;
        case scm::eOperation::GarageCapacity:
            if (a.at(1).AsInt() < 0 || a[1].AsInt() > StoredCars)
                return false;
            slot.capacity = a[1].AsInt();
            return true;
        default:
            break;
        }
        switch (d.operation)
        {
        case scm::eOperation::SetTargetCarForMissionGarage:
        {
            const int handle = a.at(1).AsInt();
            auto* car = handle < 0 ? nullptr : reinterpret_cast<void*(__cdecl*)(int)>(GetVehicle)(handle);
            // LCS also passes a null pool reference to clear a delivery target.
            if (!car && handle >= 0 && !(liberty && handle == 0))
                return false;
            ClearTarget(g);
            reinterpret_cast<void(__cdecl*)(short, void*)>(SetMissionGarageTarget)(short(slot.native), car);
            return true;
        }
        case scm::eOperation::CarInsideGarage:
            // SLUS 0x25D338 tests the completed drop-off state, even after the car is removed.
            t.UpdateCompareFlag(g->door == 5, d.neg);
            return true;
        case scm::eOperation::GarageContainCar:
        {
            const int handle = a.at(1).AsInt();
            auto* car = handle < 0 ? nullptr : reinterpret_cast<void*(__cdecl*)(int)>(GetVehicle)(handle);
            const auto inside = reinterpret_cast<bool(__cdecl*)(short, void*)>(IsCarWithinGarageArea);
            t.UpdateCompareFlag(car && inside(short(slot.native), car), d.neg);
            return true;
        }
        case scm::eOperation::IsGarageOpen:
            // SLUS 0x25D428 counts the waiting-for-exit state as open.
            t.UpdateCompareFlag(g->door == 1 || g->door == 4, d.neg);
            return true;
        case scm::eOperation::IsGarageClosed:
            t.UpdateCompareFlag(g->door == 0, d.neg);
            return true;
        case scm::eOperation::LockGarage:
        case scm::eOperation::VcsLockGarage:
        {
            // Both Stories titles close immediately and start opening on unlock.
            // An active, closed SA bomb shop would bill the player for a completed installation.
            constexpr u8 Inactive = 2, Closed = 0, Opening = 3;
            if (a.at(1).AsInt())
            {
                g->flags |= Inactive;
                g->door = Closed;
                g->doorPosition = 0.f;
                g->timeToOpen = *reinterpret_cast<const u32*>(TimeInMilliseconds) + 2000;
            }
            else
            {
                g->flags &= ~Inactive;
                g->door = Opening;
            }
            return true;
        }
        case scm::eOperation::OpenGarage:
        case scm::eOperation::CloseGarage:
            reinterpret_cast<void(__thiscall*)(tGarage*)>(
                d.operation == scm::eOperation::OpenGarage ? OpenThisGarage : CloseThisGarage)(g);
            return true;
        case scm::eOperation::SetGarageMaxCarsTo:
            if (a.at(1).AsInt() < 0 || a[1].AsInt() > StoredCars)
                return false;
            slot.capacity = a[1].AsInt();
            break;
        case scm::eOperation::SetGarageDoorTypeToSwingOpen:
            g->flags |= 8;
            break;
        case scm::eOperation::VcsChangeGarageType:
        {
            int type = HostType(a.at(1).AsInt());
            if (type < 0)
                return false;
            ClearTarget(g);
            reinterpret_cast<void(__cdecl*)(short, u8)>(ChangeGarageType)(short(slot.native), u8(type));
            return g->type == type;
        }
        case scm::eOperation::GarageResprayDone:
            t.UpdateCompareFlag((g->flags & 4) != 0, d.neg);
            g->flags &= ~4;
            return true;
        default:
            return false;
        }
        log << "GARAGE id=" << id << " capacity=" << slot.capacity << " swing=" << bool(g->flags & 8) << "\n";
        return true;
    }
} // namespace stories

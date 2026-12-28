#include "World/Garages.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace vcs
{
    namespace
    {
        using namespace sa::addr;
        constexpr int MaxGarages = 50;
        constexpr int StoredCars = 4;
        struct tGarage
        {
            float x, y, z, ax, ay, bx, by, top, width, depth;
            u8 bounds[0x40 - 40];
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

        int& Count()
        {
            return *reinterpret_cast<int*>(NumGarages);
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
            if (!host::Matches(GarageCountRead, "\x8b\x0d\x24\xc0\x96\x00\x69\xc9\xd8\x00\x00\x00") ||
                !host::Matches(ChangeGarageType, "\x0f\xbf\x44\x24\x04\x8a\x4c\x24\x08") ||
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
            g->target = nullptr;
            g->name[0] = 0;
            --Count();
        }
    }

    void CGarages::RestoreDefinitions(CScriptVM& live, u32 index, std::ostream& log)
    {
        // Old saves have script variables but no native SA garages. The disc skips
        // their initializer on load. Recognize a self-contained garage declaration
        // block and execute it in fresh script space, exporting only its handles.
        if (!m_Slots.empty())
            return;
        const auto& image = live.m_Image;
        CRunningScript thread;
        thread.m_nMissionId = int(index);
        thread.m_nCurrentIP = image.m_Offsets.at(index);
        const auto end = image.m_Offsets.at(index + 1);
        auto read = [&]()
        {
            auto d = live.ReadCommand(thread);
            thread.m_nCurrentIP = d.next;
            return d;
        };
        if (read().op != COMMAND_SCRIPT_NAME || thread.m_nCurrentIP >= end)
            return;
        const auto guard = read();
        if (guard.op != COMMAND_IS_EQUAL_INT_001B || guard.neg || !guard.args[0].ptr ||
            !guard.args[0].AsInt() || guard.args[1].AsInt() || thread.m_nCurrentIP >= end)
            return;
        auto branch = read();
        if (branch.op != COMMAND_GOTO_IF_FALSE || branch.neg || thread.m_nCurrentIP >= end)
            return;
        const auto exit = live.GetBranchTarget(thread, branch.args[0].AsInt());
        unsigned count = 0;
        while (thread.m_nCurrentIP < exit)
        {
            auto d = read();
            if (d.op == COMMAND_SET_GARAGE)
            {
                if (d.args[9].type < 0xcd || d.args[9].type >= 0xe6)
                    return;
                ++count;
            }
            else if (d.op != COMMAND_SET_GARAGE_MAX_CARS_TO && d.op != COMMAND_SET_GARAGE_DOOR_TYPE_TO_SWING_OPEN)
                return;
        }
        if (!count || thread.m_nCurrentIP != exit || read().op != COMMAND_TERMINATE_THIS_SCRIPT ||
            thread.m_nCurrentIP != end)
            return;
        auto init = std::make_unique<CScriptVM>(image);
        init->m_Engine = [&](CRunningScript& t, const tScriptCommand& d)
        {
            if (!ProcessCommand(t, d, log))
                return false;
            if (d.op == COMMAND_SET_GARAGE)
            {
                auto* handle = d.args[9].ptr;
                live.m_aScriptSpace.at(handle - init->m_aScriptSpace.data()) = *handle;
            }
            return true;
        };
        auto& script = init->StartNewScript(image.m_Offsets[index], int(index));
        while (init->ProcessNextCommand(script) == CScriptVM::Continue)
        {
        }
        Require(script.m_bFinished && m_Slots.size() == count, "garage definitions incomplete");
        log << "SAVE garages rebuilt=" << count << " script=" << script.m_Name << "\n" << std::flush;
    }

    bool CGarages::ProcessCommand(CRunningScript& t, const tScriptCommand& d, std::ostream& log)
    {
        auto& a = d.args;
        if (d.op == COMMAND_SET_GARAGE)
        {
            if (a.size() != 10 || !a[9].ptr || !Bind() || Count() < 0 || Count() >= MaxGarages)
                return false;
            auto f = [&](int i) { return a[i].AsFloat(); };
            int type = HostType(a[8].AsInt());
            float determinant = (f(3) - f(0)) * (f(6) - f(1)) - (f(4) - f(1)) * (f(5) - f(0));
            if (type < 0 || !std::isfinite(determinant) || std::abs(determinant) < .001f ||
                !std::isfinite(f(2)) || !std::isfinite(f(7)) || f(7) <= f(2))
                return false;
            int index = Count();
            char name[] = "VCSG00";
            name[4] += char(index / 10);
            name[5] += char(index % 10);
            using Add = void(__cdecl*)(float, float, float, float, float, float, float, float, u8, u32, char*, u32);
            reinterpret_cast<Add>(AddGarage)(f(0), f(1), f(2), f(3), f(4), f(5), f(6), f(7), u8(type), 0, name, 0);
            auto* g = Native(index);
            Require(Count() == index + 1 && g->type == type && !std::memcmp(g->name, name, 7) &&
                        g->width > 0 && g->depth > 0, "SA garage creation");
            g->target = nullptr;
            reinterpret_cast<void(__thiscall*)(void*)>(GarageInit)(g);
            const int id = int(m_Slots.size());
            m_Slots.push_back({index, StoredCars});
            a[9].Set(id);
            log << "GARAGE id=" << id << " native=" << index << " type=" << a[8].AsInt() << " host=" << type
                << " size=" << g->width << "," << g->depth << "\n" << std::flush;
            return true;
        }
        int id = a.at(0).AsInt();
        if (id < 0 || size_t(id) >= m_Slots.size())
            return false;
        auto& slot = m_Slots[id];
        auto* g = Native(slot.native);
        if (slot.native >= Count() || std::memcmp(g->name, "VCSG", 4))
            return false;
        switch (d.op)
        {
        case COMMAND_OPEN_GARAGE:
        case COMMAND_CLOSE_GARAGE:
            reinterpret_cast<void(__thiscall*)(tGarage*)>(
                d.op == COMMAND_OPEN_GARAGE ? OpenThisGarage : CloseThisGarage)(g);
            return true;
        case COMMAND_SET_GARAGE_MAX_CARS_TO:
            if (a.at(1).AsInt() < 0 || a[1].AsInt() > StoredCars)
                return false;
            slot.capacity = a[1].AsInt();
            break;
        case COMMAND_SET_GARAGE_DOOR_TYPE_TO_SWING_OPEN:
            g->flags |= 8;
            break;
        case COMMAND_CHANGE_GARAGE_TYPE:
        {
            int type = HostType(a.at(1).AsInt());
            if (type < 0)
                return false;
            g->target = nullptr;
            reinterpret_cast<void(__cdecl*)(short, u8)>(ChangeGarageType)(short(slot.native), u8(type));
            return g->type == type;
        }
        case COMMAND_GARAGE_RESPRAY_DONE:
            t.UpdateCompareFlag((g->flags & 4) != 0, d.neg);
            g->flags &= ~4;
            return true;
        default:
            return false;
        }
        log << "GARAGE id=" << id << " capacity=" << slot.capacity << " swing=" << bool(g->flags & 8) << "\n";
        return true;
    }
} // namespace vcs

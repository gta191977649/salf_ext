#include "Platform/SA/Transit.h"
#include "Core/Game.h"
#include "Platform/SA/Addresses.h"
#include "World/World.h"
#include "Platform/SA/Host.h"
#include "Renderer/Coronas.h"

namespace stories::sa
{
    using namespace addr;
    namespace
    {
        template<class T> T& Field(u8* p, unsigned offset) { return *reinterpret_cast<T*>(p + offset); }

        using Update = void(__cdecl*)();
        Update ambientPlanes, planeTrails;
        using Required = int(__thiscall*)(void*);
        Required required;
        using HeliConstructor = u8*(__thiscall*)(u8*, int, int);
        HeliConstructor constructHeli;

        bool InStories()
        {
            return host::selected || host::lcsSelected;
        }

        void __cdecl GeneratePlanes()
        {
            if (!InStories())
                ambientPlanes();
        }

        void __cdecl UpdateTrails()
        {
            if (!InStories())
            {
                planeTrails();
                return;
            }
            // SLUS-21423 0x261F10 indexes trails by flight slot. The SA
            // updater instead draws three unrelated paths over San Andreas.
            const auto& game = Current();
            if (!host::booted || !game || !game->m_pWorld || !game->m_pWorld->IsLcs() || game->m_bStopped)
                return;
            const auto& handles = game->m_pWorld->m_Planes.Handles();
            for (unsigned i = 0; i < handles.size(); ++i)
            {
                if (!CTransit::Vehicle(handles[i]))
                    continue;
                const auto point = CTransit::Pose(handles[i]).position;
                if (point.z > 100.f)
                    reinterpret_cast<void(__cdecl*)(CVector, unsigned)>(0x7174C0)(point, i);
            }
        }

        // Only the ambient wanted dispatch calls these sites. Keep the
        // original wanted, interior, cooldown, searchlight and departure AI.
        int __fastcall PoliceHelis(void* wanted, void*)
        {
            const auto count = required(wanted);
            if (!InStories() || !count)
                return count;
            const auto& game = Current();
            if (!host::booted || !game || !game->m_pWorld || game->m_bStopped)
                return 0;
            auto& world = *game->m_pWorld;
            const int source = world.m_Planes.PoliceHeli();
            if (!source)
                return 0;
            const int model = world.m_ModelInfo.GetModelId(source);
            auto info = model > 0 ? host::ModelInfo(model) : nullptr;
            if (!info || !world.m_ModelInfo.m_Vehicles.contains(model))
                return 0;
            if (!Field<void*>(info, ModelRwObject))
            {
                reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(model, 0);
                return 0;
            }
            // Both US wanted functions return one at levels 3 through 6.
            return 1;
        }

        u8* __fastcall CreatePoliceHeli(u8* memory, void*, int model, int creator)
        {
            if (!InStories())
                return constructHeli(memory, model, creator);
            auto& world = *Current()->m_pWorld;
            const int source = world.m_Planes.PoliceHeli();
            model = world.m_ModelInfo.GetModelId(source);
            auto* heli = constructHeli(memory, model, creator);
            const int handle = reinterpret_cast<int(__cdecl*)(void*)>(GetVehicleRef)(heli);
            world.m_ModelInfo.m_Elements.Bind({eElement::Vehicle, handle}, source, model);
            world.m_ModelInfo.ApplyHandling(handle, source);
            host::LogLine("AIR police source=%d model=%d handle=%d", source, model, handle);
            return heli;
        }

        // SALF can redirect SA's four track tables. Follow CTrain::ProcessControl.
        template<class T> T& TrackSlot(uintptr_t instruction, unsigned track)
        {
            T* table;
            std::memcpy(&table, reinterpret_cast<void*>(instruction), sizeof(table));
            return table[track];
        }
        void SetPose(u8* car, const tPose& pose)
        {
            auto* m = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix)(car);
            Field<CVector>(m, 0) = pose.Right();
            Field<CVector>(m, 16) = pose.forward;
            Field<CVector>(m, 32) = {0, 0, 1};
            Field<CVector>(m, 48) = pose.position;
            reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwMatrix)(car);
            reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwFrame)(car);
        }
        struct tBox
        {
            CVector min, max;
            u32 surface;
        };
        static_assert(sizeof(tBox) == 28);
    }

    void CTransit::InstallAircraft()
    {
        ambientPlanes = reinterpret_cast<Update>(host::OriginalCall(0x434272, 0x6CD2F0));
        planeTrails = reinterpret_cast<Update>(host::OriginalCall(0x7185B0, 0x7174F0));
        required = reinterpret_cast<Required>(host::OriginalCall(0x6C79C0, 0x561FA0));
        constructHeli = reinterpret_cast<HeliConstructor>(host::OriginalCall(0x6C6590, 0x6C4190));
        host::Branch(0x434272, uintptr_t(&GeneratePlanes), 0xE8);
        host::Branch(0x7185B0, uintptr_t(&UpdateTrails), 0xE8);
        host::Branch(0x6C79C0, uintptr_t(&PoliceHelis), 0xE8);
        host::Branch(0x6C6590, uintptr_t(&CreatePoliceHeli), 0xE8);
    }

    void CTransit::ResetAircraft()
    {
        // SA InitHelis clears pHelis but leaves the next dispatch deadline
        // on the previous world's clock. SLUS-21423 0x25609C initializes it.
        *reinterpret_cast<unsigned*>(0xC1C960) = 0;
        reinterpret_cast<void(__cdecl*)()>(0x717370)(); // CPlaneTrails::Init
    }

    void CTransit::Fly(int handle, const tPose& pose, CVector right, float speed)
    {
        auto* car = Vehicle(handle);
        auto* matrix = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix)(car);
        const auto f = pose.forward;
        Field<CVector>(matrix, 0) = right;
        Field<CVector>(matrix, 16) = f;
        Field<CVector>(matrix, MatrixUp) = {right.y * f.z - right.z * f.y, right.z * f.x - right.x * f.z,
                                           right.x * f.y - right.y * f.x};
        Field<CVector>(matrix, MatrixPosition) = pose.position;
        Field<CVector>(car, MoveSpeedOffset) = f * (speed / 60.f);
        Field<CVector>(car, TurnSpeedOffset) = {};
        reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwMatrix)(car);
        reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwFrame)(car);
        reinterpret_cast<void(__thiscall*)(void*)>(RemoveAndAdd)(car);
    }

    CVector tPose::ToWorld(CVector p) const
    {
        return position + Right() * p.x + forward * p.y + CVector{0, 0, p.z};
    }

    CVector tPose::ToLocal(CVector point) const
    {
        const auto p = point - position;
        return {p.x * forward.y - p.y * forward.x, p.x * forward.x + p.y * forward.y, p.z};
    }

    u8* CTransit::Vehicle(int handle)
    {
        return handle > 0 ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle) : nullptr;
    }

    bool CTransit::IsModel(int handle, int model)
    {
        auto* car = Vehicle(handle);
        return car && Field<uint16_t>(car, EntityModelOffset) == model;
    }

    int CTransit::Load(CWorld& world, eChassis chassis)
    {
        for (const auto& [model, data] : world.m_ModelInfo.m_Vehicles)
            if (eChassis(data.chassis) == chassis)
            {
                auto& engine = world.m_ScriptEngine;
                engine.ExecuteCommand(COMMAND_REQUEST_MODEL, model);
                engine.ExecuteCommand(COMMAND_LOAD_ALL_MODELS_NOW);
                Require(engine.ExecuteCommand(COMMAND_HAS_MODEL_LOADED, model), "Transit model unavailable");
                return model;
            }
        throw std::runtime_error("Missing LCS transit slot");
    }

    void CTransit::Destroy(CWorld& world, int& handle, int model)
    {
        if (IsModel(handle, model))
        {
            world.m_ModelInfo.m_Elements.Release({eElement::Vehicle, handle});
            world.m_ScriptEngine.ExecuteCommand(COMMAND_DELETE_CAR, handle);
        }
        handle = 0;
    }

    void CTrack::Mount(unsigned index, const CTransitRoute& route)
    {
        Require(index < 2 && m_Nodes.empty() && route.m_Nodes.size() >= 2, "Invalid SA railway");
        // Restore uses a nonempty buffer as proof of a completed mount. A failed
        // conversion must leave the previous track and random train flag alone.
        std::vector<tNode> nodes;
        nodes.reserve(route.m_Nodes.size());
        for (const auto& p : route.m_Nodes)
        {
            const auto distance = uint16_t(p.distance * 3);
            Require(nodes.empty() || distance > nodes.back().distance, "Collapsed SA rail segment");
            nodes.push_back({int16_t(p.position.x * 8), int16_t(p.position.y * 8),
                             int16_t(p.position.z * 8), distance, 0x48, 1});
        }
        m_Nodes = std::move(nodes);
        m_nIndex = index;
        m_bRandomDisabled = std::exchange(*reinterpret_cast<bool*>(DisableRandomTrains), true);
        m_nCount = std::exchange(TrackSlot<int>(TrackCountsOperand, index), int(m_Nodes.size()));
        m_fLength = std::exchange(TrackSlot<float>(TrackLengthsOperand, index), route.m_fLength);
        m_pPrevious = std::exchange(TrackSlot<tNode*>(TrackTableOperand, index), m_Nodes.data());
        host::LogLine("RAIL mounted track=%u nodes=%u", index, unsigned(m_Nodes.size()));
    }

    void CTrack::Restore()
    {
        if (m_Nodes.empty())
            return;
        if (TrackSlot<tNode*>(TrackTableOperand, m_nIndex) == m_Nodes.data())
        {
            TrackSlot<tNode*>(TrackTableOperand, m_nIndex) = m_pPrevious;
            TrackSlot<int>(TrackCountsOperand, m_nIndex) = m_nCount;
            TrackSlot<float>(TrackLengthsOperand, m_nIndex) = m_fLength;
            host::LogLine("RAIL restored track=%u", m_nIndex);
        }
        *reinterpret_cast<bool*>(DisableRandomTrains) = m_bRandomDisabled;
        m_Nodes.clear();
    }

    int CTrack::Create(CWorld& world, int model, float distance)
    {
        auto* memory = reinterpret_cast<void*(__cdecl*)(unsigned)>(VehicleNew)(0x6AC);
        Require(memory != nullptr, "Train vehicle pool exhausted");
        auto* train = reinterpret_cast<u8*(__thiscall*)(void*, int, int)>(TrainConstructor)(memory, model, 4);
        const auto handle = reinterpret_cast<int(__cdecl*)(void*)>(GetVehicleRef)(train);
        Require(CTransit::IsModel(handle, model) && Field<int>(train, VehicleType) == 6, "Invalid native train");
        Field<u8>(train, 0x36) = u8((train[0x36] & 7) | (4 << 3));
        Field<u8>(train, 0x5C0) = u8(m_nIndex);
        Advance(handle, distance, 0, false, 0);
        const auto& node = m_Nodes[Field<uint16_t>(train, 0x5A0)];
        SetPose(train, {{node.x / 8.f, node.y / 8.f, node.z / 8.f}, {0, 1, 0}});
        reinterpret_cast<void(__cdecl*)(void*)>(AddToWorld)(train);
        world.m_ModelInfo.m_Elements.Bind({eElement::Vehicle, handle}, world.m_ModelInfo.m_VehicleSources.at(model), model);
        return handle;
    }

    void CTrack::Advance(int handle, float distance, float speed, bool stopped, float door)
    {
        auto* train = CTransit::Vehicle(handle);
        // Independent carriages follow the Leeds timetable. Native CTrain
        // interpolates the bogies and resolves collision against the world.
        const auto next = std::ranges::upper_bound(m_Nodes, distance * 3, {}, &tNode::distance);
        Field<uint16_t>(train, 0x5A0) = uint16_t(next - m_Nodes.begin() - 1);
        Field<float>(train, 0x5A4) = speed / 50.f;
        Field<float>(train, 0x5A8) = distance;
        Field<uint16_t>(train, 0x5B8) = uint16_t(0x61 | (stopped ? 6 : 0));
        // CTrain::OpenTrainDoor is empty in SA 1.0. Move the two LCS
        // sliding groups under their converted train frame names.
        auto* clump = Field<void*>(train, EntityClump);
        if (!clump)
            return;
        for (bool left : {true, false})
        {
            auto* frame = reinterpret_cast<u8*(__cdecl*)(void*, const char*)>(FrameByName)(
                clump, left ? "door_lf_dummy" : "door_rf_dummy");
            if (!frame)
                continue;
            auto& y = Field<CVector>(frame, 64).y;
            const float opening = door * (left ? .8f : -.8f);
            if (y != opening)
            {
                y = opening;
                reinterpret_cast<void*(__cdecl*)(void*)>(RwFrameUpdateObjects)(frame);
            }
        }
    }

    tPose CTransit::Pose(int handle)
    {
        auto* m = Field<u8*>(Vehicle(handle), PlaceableMatrix);
        return {Field<CVector>(m, 48), Field<CVector>(m, 16)};
    }

    void CTransit::Move(int handle, const tPose& pose, CVector velocity)
    {
        auto* car = Vehicle(handle);
        // The timetable owns translation and rotation. Keep collision response on cargo.
        car[PhysicalFlags] = u8((car[PhysicalFlags] & ~2) | 0x74);
        SetPose(car, pose);
        // SA uses the last buoyancy impulse to spray from halfway along
        // a speedboat. This kinematic hull emits at its active bow instead.
        Field<CVector>(car, BoatFxBuoyancyForce) = {};
        Field<CVector>(car, MoveSpeedOffset) = velocity * .02f;
        Field<CVector>(car, TurnSpeedOffset) = {};
        reinterpret_cast<void(__thiscall*)(void*)>(RemoveAndAdd)(car);
    }

    void CTransit::CarryPlayer(CVector delta, float floor)
    {
        auto* ped = *reinterpret_cast<u8**>(PlayerPed);
        auto* matrix = ped ? Field<u8*>(ped, PlaceableMatrix) : nullptr;
        if (!matrix)
            return;
        auto& p = Field<CVector>(matrix, MatrixPosition);
        p = p + delta;
        auto& velocity = Field<CVector>(ped, MoveSpeedOffset);
        const float base = reinterpret_cast<float(__thiscall*)(void*)>(GetDistanceFromCentreOfMassToBaseOfModel)(ped);
        if (p.z <= floor + base + .01f && velocity.z <= 0)
        {
            p.z = floor + base;
            velocity.z = 0.f;
            // Landing on the moving surface must also end the airborne
            // locomotion state. Otherwise SA retains the last airborne speed.
            Field<u8>(ped, PedMovementFlags) |= 1; // CPed::bIsStanding
        }
    }

    void CTransit::PositionCargo(int car, int ferry)
    {
        if (Attached(car) == ferry)
            reinterpret_cast<void(__thiscall*)(void*)>(PositionAttachedEntity)(Vehicle(car));
    }

    void CTransit::Lights(int handle, void* texture, bool front, bool rear)
    {
        auto* vehicle = Vehicle(handle);
        if (!vehicle || !texture || !Field<void*>(vehicle, EntityClump))
            return;
        const auto pose = Pose(handle);
        const auto delta = CCoronas::CameraPosition() - pose.position;
        const float distance = delta.GetLength();
        if (distance > 105.f || distance < .001f)
            return;

        auto pair = [&](unsigned end, float size, u8 red, u8 other, u8 flare)
        {
            CVector p;
            if (Field<int>(vehicle, VehicleType) == 5)
            {
                // SA boats use dummy 0 for the seat. Both light frames
                // survive in the clump as direct children of the root.
                auto* frame = reinterpret_cast<u8*(__cdecl*)(void*, const char*)>(FrameByName)(
                    Field<void*>(vehicle, EntityClump), end ? "taillights" : "headlights");
                if (!frame)
                    return;
                p = Field<CVector>(frame, 64);
            }
            else
            {
                // SA trains consume the same DFF frames at clump load.
                auto* info = host::ModelInfo(Field<uint16_t>(vehicle, EntityModelOffset));
                auto* lamps = info ? Field<CVector*>(info, 0x5C) : nullptr;
                if (!lamps)
                    return;
                p = lamps[end];
            }
            if (!(p.GetLength() > 0.f))
                return;
            const auto key = reinterpret_cast<u32>(vehicle) + 0x100 + end * 2;
            for (unsigned side = 0; side < 2; ++side)
            {
                CCoronas::RegisterScriptLight(key + side, p, size, texture, flare, red, other, other, 255,
                                              80.f, vehicle);
                if (p.x == 0.f)
                    break;
                p.x = -p.x;
            }
        };
        const float facing = (delta.x * pose.forward.x + delta.y * pose.forward.y +
                              delta.z * pose.forward.z) / distance;
        if (front && facing > 0.f)
        {
            const u8 intensity = u8(255.f * (.2f + .4f * facing));
            pair(0, 1.f + facing, intensity, intensity, facing > .9f && distance < 35.f ? 2 : 0);
        }
        if (rear)
            pair(1, 1.f, 255, 0, 0);
    }

    void CTransit::SetRamp(int handle, bool front, float fraction)
    {
        auto clump = Field<void*>(Vehicle(handle), EntityClump);
        if (!clump)
            return;
        for (const bool ramp : {false, true})
        {
            auto name = ramp ? (front ? "ramp_front_dummy" : "ramp_back_dummy")
                             : (front ? "door_front_dummy" : "door_back_dummy");
            auto* f = reinterpret_cast<u8*(__cdecl*)(void*, const char*)>(FrameByName)(clump, name);
            if (!f)
                continue;
            const float angle = fraction * (front ? 1.f : -1.f) * (ramp ? -1.658063f : 1.570796f);
            Field<CVector>(f, 16) = {1, 0, 0};
            Field<CVector>(f, 32) = {0, std::cos(angle), std::sin(angle)};
            Field<CVector>(f, 48) = {0, -std::sin(angle), std::cos(angle)};
            reinterpret_cast<void*(__cdecl*)(void*)>(RwFrameUpdateObjects)(f);
        }
    }

    void CTransit::SetDeck(int handle, bool open)
    {
        auto* model = reinterpret_cast<u8*(__thiscall*)(void*)>(GetEntityColModel)(Vehicle(handle));
        auto* data = Field<u8*>(model, 0x2C);
        Require(data != nullptr, "Missing ferry collision");
        auto boxes = Field<tBox*>(data, 12);
        if (open && m_pCollision != data)
        {
            Require(boxes && Field<uint16_t>(data, 2) >= 4, "Unsupported ferry collision");
            std::memcpy(m_SavedBoxes.data(), boxes, m_SavedBoxes.size());
            std::memcpy(m_Counts.data(), data, sizeof(m_Counts));
            m_pCollision = data;
            // The normal hull encloses the entire vehicle bay. Replace it only
            // for boarding, leaving the owning slot and its allocation intact.
            const auto metal = boxes[0].surface;
            boxes[0] = {{-6.3f, -22.78f, -2}, {6.3f, 22.78f, 2.8f}, metal};
            boxes[1] = {{-5.6f, -19, 2.8f}, {-5.05f, 19, 6.8f}, metal};
            boxes[2] = {{5.05f, -19, 2.8f}, {5.6f, 19, 6.8f}, metal};
            boxes[3] = {{-5, -19, 6.8f}, {5, 19, 7.2f}, metal};
            Field<uint16_t>(data, 0) = Field<uint16_t>(data, 4) = 0;
            Field<uint16_t>(data, 2) = 4;
        }
        if (!open && m_pCollision == data)
        {
            std::memcpy(boxes, m_SavedBoxes.data(), m_SavedBoxes.size());
            std::memcpy(data, m_Counts.data(), sizeof(m_Counts));
            m_pCollision = nullptr;
        }
    }

    std::vector<int> CTransit::RoadVehicles()
    {
        std::vector<int> vehicles;
        auto pool = *reinterpret_cast<u8**>(VehiclePool);
        auto flags = *reinterpret_cast<u8**>(pool + PoolFlags);
        const int capacity = *reinterpret_cast<int*>(pool + PoolCapacity);
        for (int i = 0; i < capacity; ++i)
        {
            if (flags[i] & 0x80)
                continue;
            const int handle = (i << 8) | flags[i];
            auto* v = Vehicle(handle);
            if (!v || *reinterpret_cast<void**>(v + AttachedToOffset))
                continue;
            const int type = *reinterpret_cast<int*>(v + VehicleType);
            if (type != 0 && type != 1 && type != 2 && type != 9 && type != 10 && type != 11)
                continue;
            vehicles.push_back(handle);
        }
        return vehicles;
    }

    bool CTransit::EnterPressed()
    {
        return !*reinterpret_cast<bool*>(MenuActive) &&
               reinterpret_cast<bool(__thiscall*)(void*)>(ExitVehicleJustDown)(reinterpret_cast<void*>(PadState));
    }

    bool CTransit::CameraPressed()
    {
        return !*reinterpret_cast<bool*>(MenuActive) &&
               reinterpret_cast<bool(__thiscall*)(void*)>(IsSelectPressed)(reinterpret_cast<void*>(PadState));
    }

    int CTransit::Attached(int handle)
    {
        auto* car = Vehicle(handle);
        auto* owner = car ? Field<u8*>(car, AttachedToOffset) : nullptr;
        return owner && (owner[0x36] & 7) == 2 ? reinterpret_cast<int(__cdecl*)(void*)>(GetVehicleRef)(owner) : 0;
    }
}

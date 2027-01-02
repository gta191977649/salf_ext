#include "Core/GameResources.h"
#include "Platform/SA/Host.h"
#include <limits>
#include <numbers>
#include "Platform/SA/Addresses.h"
#include "Platform/SA/PlacementPool.h"
#include "Platform/SA/Pickup.h"
#include "Platform/SA/BuildingRender.h"
#include "Platform/SA/Transit.h"
#include "World/World.h"
#include "Renderer/Coronas.h"
#include "Core/FileMgr.h"
namespace stories
{
    CWorld::CWorld(scm::CTheScripts& owner)
        : m_Scripts(owner), m_ModelInfo(owner.m_VM.m_Image.Profile().story), m_Radar(owner), m_EntryExitMgr(*this),
          m_CutsceneMgr(*this), m_Radio(owner)
    {
        m_bDeveloperFlag = CFileMgr::HasArgument(" -stories-developer");
        m_Scripts.m_Log << "HANDLING source="
                        << (host::activeMods.contains("handling.cfg") ? host::activeMods.at("handling.cfg").c_str()
                                                                      : AbsoluteResource("HANDLING"))
                        << " profiles=" << CGameResources::Active().m_Handling.size() << "\n";
        m_PathFind.Initialise(ResourcePath("PATHS"), m_Scripts.m_Log);
        m_Weather.Initialise(m_Scripts.m_Log, Profile().story);
        sa::CTransit::ResetAircraft();
        m_Planes.Load(*this);
        if (IsLcs())
        {
            m_ModelInfo.MountArchive(m_Scripts.m_Log);
            if (CGameResources::Active().m_Manifest.Find("TRANSIT"))
            {
                std::ifstream transit(ResourcePath("TRANSIT"));
                m_Trains.Load(transit);
                m_Ferry.Load(transit);
            }
            m_Zones.Initialise();
            m_Buildings.BindBuildings(m_Scripts.m_Log);
            LoadMapEntities();
            if (!m_PathFind.m_PedGroups.empty())
                m_Population.m_Traffic.Mount(m_PathFind, m_ModelInfo, m_ScriptEngine, m_Planes.PoliceHeli(), m_Scripts.m_Log);
            else
                m_Scripts.m_Log << "PATHS no LCS pedgrp.dat, ambient pedestrians unavailable\n";
            return;
        }
        LoadWorld();
        m_Zones.Initialise(m_Scripts.m_Log, m_PathFind.Data());
        m_Buildings.Initialise(m_Scripts.m_Log);
        m_Buildings.BindExteriorSwaps(*this);
        SwapShells(0, {});
        m_ModelInfo.Initialise(m_Scripts);
        m_Population.m_Traffic.Mount(m_PathFind, m_ModelInfo, m_ScriptEngine, m_Planes.PoliceHeli(), m_Scripts.m_Log);
    }

    void CWorld::LoadMapEntities()
    {
        std::ifstream wardrobe(ResourcePath("OUTFITS"));
        std::string outfit;
        int model;
        while (wardrobe >> outfit >> model)
        {
            for (auto& c : outfit)
                if (c >= 'a' && c <= 'z')
                    c -= 'a' - 'A';
            Require(((model > 0 && model < 300) ||
                     (model >= CModelBindings::ExtendedStart && model < CModelBindings::ReservedStart)) &&
                        m_OutfitModels.emplace(outfit, model).second && m_ModelInfo.m_TwoSidedPeds.insert(model).second,
                    "Invalid LCS player slot");
        }
        Require(wardrobe.eof() && m_OutfitModels.size() == 16, "Incomplete LCS player wardrobe");
        const int booth = m_ModelInfo.Store().FindModel("phonebooth1");
        const int crane = m_ModelInfo.Store().FindModel("crusher_crane");
        std::ifstream entities(ResourcePath("ENTITIES"));
        std::string line;
        std::getline(entities, line);
        while (std::getline(entities, line))
        {
            std::istringstream row(line);
            int pool, entity, slot, level, area;
            Require(bool(row >> pool >> entity >> slot >> level >> area), "Invalid LCS entity row");
            if (pool != 0 || (slot != booth && slot != crane))
                continue;
            float matrix[16];
            for (auto& value : matrix)
                Require(bool(row >> value), "Invalid LCS booth transform");
            const CVector position{matrix[12], matrix[13], matrix[14]};
            if (slot == booth)
                m_Phones.push_back({entity, position});
            else
                m_Cranes.push_back({entity, position, {}, {}, {}});
        }
        std::ranges::sort(m_Phones, std::greater{}, &tPhone::entity);
        m_Scripts.m_Log << "PHONES count=" << m_Phones.size() << "\n";
    }

    int CWorld::GrabPhone(float x, float y)
    {
        // CPhoneInfo reserves a prefix of the building pool in allocation order.
        float best = 100.f;
        size_t nearest = m_Phones.size();
        for (size_t i = m_nAllocatedPhones; i < m_Phones.size(); ++i)
        {
            const auto& pos = m_Phones[i].position;
            const float distance = std::hypot(pos.x - x, pos.y - y);
            if (distance < best)
            {
                best = distance;
                nearest = i;
            }
        }
        Require(nearest < m_Phones.size(), "No unallocated LCS phone in range");
        std::swap(m_Phones[nearest], m_Phones[m_nAllocatedPhones]);
        m_Scripts.m_Log << "PHONE entity=" << m_Phones[m_nAllocatedPhones].entity << " distance=" << best << "\n";
        return int(m_nAllocatedPhones++);
    }

    void CWorld::ActivateCrusher(const scm::tScriptCommand& command)
    {
        auto f = [&](size_t n) { return command.args.at(n).AsFloat(); };
        const bool fallback = f(0) <= -10000.f || f(1) <= -10000.f;
        const auto x = fallback ? f(6) : f(0), y = fallback ? f(7) : f(1);
        tCrusherCrane* target = nullptr;
        float nearest = 100.f;
        for (auto& crane : m_Cranes)
        {
            const float distance = std::hypot(crane.position.x - x, crane.position.y - y);
            if (distance < nearest)
            {
                target = &crane;
                nearest = distance;
            }
        }
        Require(target, "No LCS crusher crane in range");
        target->pickupMin = {std::min(f(2), f(4)), std::min(f(3), f(5)), 0.f};
        target->pickupMax = {std::max(f(2), f(4)), std::max(f(3), f(5)), 0.f};
        target->dropoff = {f(6), f(7), f(8)};
        target->heading = f(9) * std::numbers::pi_v<float> / 180.f;
        target->active = true;
        m_Scripts.m_Log << "CRANE activated entity=" << target->entity << " distance=" << nearest << "\n";
    }

    namespace
    {
        const void* DriverEntryTarget(int actor)
        {
            using namespace sa::addr;
            const auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
            const auto intel = ped ? *reinterpret_cast<u8**>(ped + PedIntelligence) : nullptr;
            if (!intel)
                return nullptr;
            const auto task = reinterpret_cast<u8*(__thiscall*)(void*, int)>(FindActiveTaskByType)(
                intel + IntelligenceTaskManager, TaskEnterCarAsDriver);
            return task ? *reinterpret_cast<void**>(task + EnterCarTarget) : nullptr;
        }
    } // namespace

    void CWorld::ReleaseCrane(tCrusherCrane& crane)
    {
        crane.visible = false;
        for (int* handle : {&crane.magnet, &crane.boom})
        {
            if (*handle >= 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, *handle))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_OBJECT, *handle);
            *handle = -1;
        }
    }

    void CWorld::UpdateCrane(tCrusherCrane& crane, CVector hook, float lidAngle, unsigned dt)
    {
        using namespace sa::addr;
        if (!m_Player.m_bSpawned || m_nArea || !IsPedValid(m_Player.m_nActor) ||
            (GetPosition(m_Player.m_nActor) - crane.position).GetLength() > 200.f)
        {
            ReleaseCrane(crane);
            return;
        }
        // Handles include the pool generation. Resolve them again after streaming
        // instead of retaining pointers to the old IPL or object instances.
        const bool scan = crane.retry <= dt;
        crane.retry = scan ? 500 : crane.retry - dt;
        const auto& store = m_ModelInfo.Store();
        auto findLid = [&](eElement kind)
        {
            sa::CPlacementPool pool(kind);
            const auto model = store.GetObjectModel(store.FindModel("crushertop"));
            auto matches = [&](u8* entity)
            {
                return entity && *reinterpret_cast<uint16_t*>(entity + EntityModelOffset) == model;
            };
            auto* result = pool.Resolve(crane.lid);
            if (matches(result))
                return result;
            result = nullptr;
            if (scan)
                for (int i = 0; i < pool.Capacity(); ++i)
                {
                    auto* entity = pool.Resolve(pool.Handle(i));
                    if (!matches(entity))
                        continue;
                    auto* matrix = *reinterpret_cast<u8**>(entity + PlaceableMatrix);
                    const auto at = *reinterpret_cast<CVector*>(matrix ? matrix + MatrixPosition : entity + SimplePosition);
                    if ((at - crane.dropoff).GetLength() < 20.f)
                    {
                        result = entity;
                        crane.lid = pool.Handle(i);
                        break;
                    }
                }
            return result;
        };
        auto rotate = [](u8* entity, CVector right, CVector forward, CVector up)
        {
            auto* matrix = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix)(entity);
            *reinterpret_cast<CVector*>(matrix) = right;
            *reinterpret_cast<CVector*>(matrix + 16) = forward;
            *reinterpret_cast<CVector*>(matrix + MatrixUp) = up;
            reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwMatrix)(entity);
            reinterpret_cast<void(__thiscall*)(void*)>(UpdateRwFrame)(entity);
        };
        auto* lid = findLid(eElement::Building);
        if (!lid)
            lid = findLid(eElement::Object);
        if (lid)
        {
            const float c = std::cos(lidAngle), s = std::sin(lidAngle);
            rotate(lid, {1, 0, 0}, {0, c, -s}, {0, s, c});
        }
        // The source building pool owns the pivot. The moving arm and magnet
        // are separate models, not members of the static sector IPL.
        auto& engine = m_ScriptEngine;
        auto ensure = [&](int& handle, const char* name, CVector at)
        {
            if (handle >= 0 && engine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, handle))
                return true;
            if (!scan)
                return false;
            const int model = store.GetObjectModel(store.FindModel(name));
            CStreaming::CModelRequest request(engine, model, true);
            if (!engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                return false;
            engine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT_NO_OFFSET, model, at.x, at.y, at.z, sa::tScriptOutput{0});
            handle = engine.GetResult();
            if (!engine.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, handle))
                return false;
            engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_DYNAMIC, handle, 0);
            engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COLLISION, handle, 0);
            return true;
        };
        auto* boom = ensure(crane.boom, "crusher_crane", crane.position)
                         ? reinterpret_cast<u8*(__cdecl*)(int)>(GetObjectFromPool)(crane.boom)
                         : nullptr;
        if (!boom || (!crane.reach && !host::CraneTip(boom, crane.reach, crane.height)))
        {
            crane.visible = false;
            return;
        }
        const float angle = std::atan2(hook.y - crane.position.y, hook.x - crane.position.x);
        const CVector arm{std::cos(angle), std::sin(angle), 0};
        rotate(boom, arm, {-arm.y, arm.x, 0}, {0, 0, 1});
        crane.tip = crane.position + arm * crane.reach;
        crane.tip.z += crane.height;
        crane.hook = hook;
        if (!ensure(crane.magnet, "magnet", hook))
        {
            crane.visible = false;
            return;
        }
        if (!crane.visible)
        {
            engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_ROTATION, crane.magnet, 0.f, 0.f, -90.f);
            m_Scripts.m_Log << "CRANE boom=" << crane.boom << " lid=" << crane.lid << " magnet=" << crane.magnet
                            << " reach=" << crane.reach << " height=" << crane.height << std::endl;
        }
        else
            engine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COORDINATES, crane.magnet, hook.x, hook.y, hook.z);
        crane.visible = true;
    }

    void CWorld::RenderCraneCables() const
    {
        using Line = void(__cdecl*)(float, float, float, float, float, float, u32, u32);
        for (const auto& crane : m_Cranes)
            if (crane.visible)
            {
                const auto a = crane.tip, b = crane.hook;
                reinterpret_cast<Line>(sa::addr::RenderLineWithClipping)(a.x, a.y, a.z, b.x, b.y, b.z,
                                                                         0x303030FF, 0x303030FF);
            }
    }

    void CWorld::ProcessCranes(unsigned dt)
    {
        using namespace sa::addr;
        auto vehicle = [&](int handle)
        { return IsVehicleValid(handle) ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle) : nullptr; };
        // The player may already be opening the door while the driver's
        // seat is still empty. The crane must release that particular car.
        const auto entering = !m_Cranes.empty() && m_Player.m_bSpawned ? DriverEntryTarget(m_Player.m_nActor) : nullptr;
        auto occupied = [entering](const u8* car)
        {
            return car == entering || *reinterpret_cast<void* const*>(car + VehicleDriver) ||
                   car[VehiclePassengerCount];
        };
        auto release = [&](int h)
        {
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, h, 0);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COLLISION, h, 1);
        };
        for (auto& crane : m_Cranes)
        {
            if (!crane.active)
                continue;
            constexpr float open = std::numbers::pi_v<float> / 2.f;
            // LCS GARAGE_CRUSHER advances the hinge by .005 radians per 20 ms.
            constexpr float hingeSpeed = .005f / 20.f;
            auto rest = (crane.pickupMin + crane.pickupMax) * .5f;
            rest.z = crane.position.z;
            if (crane.vehicle < 0)
            {
                crane.opening -= std::min(crane.opening, dt);
                UpdateCrane(crane, rest, std::max(0.f, open - crane.opening * hingeSpeed), dt);
                if (crane.opening)
                    continue;
                for (const auto& [h, owner] : m_Vehicles.m_Cars.Entries())
                {
                    auto* car = vehicle(h);
                    if (!car || occupied(car) || *reinterpret_cast<int*>(car + VehicleType) != 0)
                        continue;
                    const auto pos = GetPosition(h, true);
                    const auto speed = *reinterpret_cast<CVector*>(car + MoveSpeedOffset);
                    if (pos.x < crane.pickupMin.x || pos.x > crane.pickupMax.x || pos.y < crane.pickupMin.y ||
                        pos.y > crane.pickupMax.y ||
                        std::max({std::abs(speed.x), std::abs(speed.y), std::abs(speed.z)}) >= .01f ||
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h))
                        continue;
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, h, sa::tScriptOutput{0});
                    if (m_ScriptEngine.GetResult() < 250)
                        continue;
                    crane.vehicle = h;
                    crane.start = pos;
                    const auto* bounds = reinterpret_cast<const CVector*(__thiscall*)(void*)>(GetEntityColModel)(car);
                    crane.roof = bounds ? bounds[1].z : 0.f;
                    crane.elapsed = 0;
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CAR_POSITION, h, 1);
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COLLISION, h, 0);
                    m_Scripts.m_Log << "CRANE lifting car=" << h << std::endl;
                    break;
                }
                continue;
            }
            const int h = crane.vehicle;
            auto* car = vehicle(h);
            if (!car || occupied(car) || m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h))
            {
                if (car)
                    release(h);
                crane.vehicle = -1;
                continue;
            }
            // SA has no Stories crane controller. Move the actual empty vehicle
            // up, across the boom and down to the script-supplied drop point.
            crane.elapsed += dt;
            const float seconds = crane.elapsed * .001f - 1.5f;
            if (seconds < 0.f)
            {
                auto pickup = crane.start;
                pickup.z += crane.roof;
                UpdateCrane(crane, rest + (pickup - rest) * (1.f + seconds / 1.5f), open, dt);
                continue;
            }
            const float travel = std::clamp((seconds - 1.5f) / 3.f, 0.f, 1.f);
            const float lift = std::clamp(std::min(seconds, 6.f - seconds) / 1.5f, 0.f, 1.f);
            auto at = crane.start + (crane.dropoff - crane.start) * travel;
            const float base = m_Garages.CrusherDropHeight(crane.dropoff.x, crane.dropoff.y, crane.dropoff.z);
            const float lower = std::clamp((seconds - 4.5f) / 1.5f, 0.f, 1.f);
            at.z += 6.f * lift + (base - crane.dropoff.z) * lower;
            auto hook = at;
            hook.z += crane.roof;
            const float releaseTime = std::max(0.f, seconds - 6.f);
            hook.z += (rest.z - hook.z) * std::min(1.f, releaseTime / 1.5f);
            hook = hook + (rest - hook) * std::clamp((releaseTime - 1.5f) / 3.f, 0.f, 1.f);
            const float angle = std::max(0.f, open - std::max(0.f, releaseTime - 1.5f) * 1000.f * hingeSpeed);
            UpdateCrane(crane, hook, angle, dt);
            // Both ends of this path describe the vehicle centre. Applying
            // SA's model base offset can put the roof above the chamber.
            PlaceDeep(NativeEntity::Vehicle, h, at, false);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, h,
                                          crane.heading * 180.f / std::numbers::pi_v<float>);
            if (seconds < 6.f)
                continue;
            // A drop outside the real garage must never count as a crushed car.
            if (!m_Garages.InsideCrusher(car))
            {
                const auto actual = GetPosition(h, true);
                m_Scripts.m_Log << "CRANE rejected car=" << h << " drop=" << at.x << "," << at.y << ","
                                << at.z << " centre=" << actual.x << "," << actual.y << "," << actual.z << std::endl;
                release(h);
                crane.vehicle = -1;
                continue;
            }
            if (angle > 0.f)
                continue;
            const auto handling = *reinterpret_cast<const u8* const*>(car + VehicleHandling);
            const unsigned value =
                handling ? *reinterpret_cast<const unsigned*>(handling + HandlingMonetaryValue) : 0;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, h, sa::tScriptOutput{0});
            const int reward = m_nCrusherRewardMultiplier *
                               int(std::min(125.f, 25.f + float(value) * m_ScriptEngine.GetResult() / 500000.f));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CAR, h);
            crane.vehicle = -1;
            if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h))
            {
                release(h);
                continue;
            }
            m_Vehicles.m_Cars.Remove(h);
            m_Vehicles.m_HealthLimits.erase(h);
            m_Vehicles.m_Routes.erase(h);
            crane.crushed = h;
            crane.opening = 3000 + unsigned(open / hingeSpeed);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_SCORE, m_Player.m_nPlayer, reward);
            m_Scripts.m_Log << "CRANE crushed car=" << h << " reward=" << reward << std::endl;
        }
    }

    CWorld::~CWorld()
    {
        for (const auto& phone : m_Phones)
            if (phone.blip != -1)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, phone.blip);
        for (auto& crane : m_Cranes)
            ReleaseCrane(crane);
        ClearShortcutTaxi();
        UpdateFrenzy(true);
        m_Ferry.DisableFerryPath(0, *this);
        m_Trains.Clear(*this);
        m_Planes.Clear(*this);
        sa::CTransit::ResetAircraft();
        m_CutsceneMgr.ReleaseFrameBrief();
        m_Population.Clear();
        CCoronas::ReleaseScriptLights(m_apCoronaTextures);
        RestoreSecurityCamera();
        RestoreRemoteDetonation();
        RestoreSteeringDelay();
        RestoreTimeScale();
    }

    int CWorld::ResolveScriptModel(int source)
    {
        // LCS slot zero denotes the worn model. An outfit being streamed may
        // differ from the one currently on the player and on a new double.
        if (!IsLcs() || source != 0)
            return m_ModelInfo.GetModelId(source);
        if (!m_Player.m_bSpawned || !IsPedValid(m_Player.m_nActor))
            return -1;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, m_Player.m_nActor, sa::tScriptOutput{0});
        const int model = m_ScriptEngine.GetResult();
        return model > 0 ? model : -1;
    }

    void CWorld::ReleaseMissionModel(int model, uint64_t owner)
    {
        if (auto it = m_MissionModels.find(model); it != m_MissionModels.end())
        {
            it->second.erase(owner);
            if (!it->second.empty())
                return;
            m_MissionModels.erase(it);
        }
        if (!IsVcs() || model != m_ModelInfo.GetModelId(0))
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
    }

    void CWorld::RestoreSecurityCamera()
    {
        if (m_nPreviousCCTV >= 0)
            *reinterpret_cast<bool*>(sa::addr::CCTV) = m_nPreviousCCTV != 0;
        m_bSecurityCamera = false;
        m_nPreviousCCTV = -1;
        m_nCCTVOwner = 0;
    }

    void CWorld::RestoreRemoteDetonation()
    {
        if (m_nRemoteCar < 0)
            return;
        if (!IsVcs())
        {
            if (m_nProtectedDriverCar >= 0 &&
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, m_nProtectedDriverCar))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_CAN_BE_DAMAGED, m_nProtectedDriverCar, 1);
            m_nProtectedDriverCar = -1;
            if (GetRemoteVehicle() == m_nRemoteCar)
            {
                // SA normally schedules an explosion and a fade. LCS cancellation
                // releases the reference and returns the camera immediately.
                auto remote = reinterpret_cast<void**>(sa::addr::RemoteVehicle);
                reinterpret_cast<void(__cdecl*)(bool)>(sa::addr::TakeRemoteControlledCarFromPlayer)(false);
                *reinterpret_cast<bool*>(sa::addr::AfterRemoteExplosion) = false;
                *reinterpret_cast<bool*>(sa::addr::FadeAfterRemoteExplosion) = false;
                if (*remote)
                    reinterpret_cast<void(__thiscall*)(void*, void**)>(sa::addr::CleanUpOldReference)(*remote, remote);
                *remote = nullptr;
            }
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA);
        }
        *reinterpret_cast<bool*>(sa::addr::DisableRemoteDetonation) = m_bPreviousDisableDetonation;
        *reinterpret_cast<bool*>(sa::addr::DisableRemoteDetonationOnContact) = m_bPreviousDisableContact;
        m_nRemoteCar = -1;
        m_nRemoteOwner = 0;
    }

    void CWorld::RestoreSteeringDelay()
    {
        if (m_nPreviousSteeringDelay >= 0)
            *reinterpret_cast<int*>(sa::addr::PadState + sa::addr::DrunkDrivingBufferUsed) =
                m_nPreviousSteeringDelay;
        m_nPreviousSteeringDelay = -1;
        m_nSteeringDelayOwner = 0;
    }

    void CWorld::RestoreTimeScale()
    {
        if (m_fPreviousTimeScale >= 0.f)
            *reinterpret_cast<float*>(sa::addr::TimeScale) = m_fPreviousTimeScale;
        m_Weather.SetDrunkEffect(0);
        m_fPreviousTimeScale = -1.f;
        m_nTimeScaleOwner = 0;
    }

    bool CWorld::ReadRotation(const u8* entity, const scm::tScriptCommand& d)
    {
        const auto& a = d.args;
        if (!entity)
            return false;
        auto matrix = *reinterpret_cast<const u8* const*>(entity + 0x14);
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
            angles[2] = *reinterpret_cast<const float*>(entity + 0x10);
        for (int i = 0; i < 3; ++i)
        {
            const float degrees = angles[i] * 57.2957795f;
            a[i + 1].Set(scm::SCRIPT_VAR::FromFloat(degrees < 0.f ? degrees + 360.f : degrees));
        }
        return true;
    }

    bool CWorld::IsObjectValid(int id)
    {
        return m_Objects.IsValid(m_ScriptEngine, id);
    }

    bool CWorld::IsPedValid(int id)
    {
        return m_Peds.IsValid(m_ScriptEngine, m_Player, id);
    }

    bool CWorld::IsVehicleValid(int id)
    {
        return m_Vehicles.IsValid(m_ScriptEngine, id);
    }

    bool CWorld::IsRestartingAfterDeath() const
    {
        using Check = bool(__thiscall*)(void*);
        return reinterpret_cast<Check>(sa::addr::IsRestartingAfterDeath)(reinterpret_cast<void*>(sa::addr::PlayerPed));
    }

    bool CWorld::IsRestartingAfterArrest() const
    {
        using Check = bool(__thiscall*)(void*);
        return reinterpret_cast<Check>(sa::addr::IsRestartingAfterArrest)(reinterpret_cast<void*>(sa::addr::PlayerPed));
    }

    bool CWorld::DoesShortcutTaxiExist()
    {
        const int car = m_ShortcutTaxi.vehicle;
        return car > 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car);
    }

    void CWorld::ClearShortcutTaxi()
    {
        auto& taxi = m_ShortcutTaxi;
        auto& engine = m_ScriptEngine;
        if (taxi.state == tShortcutTaxi::eState::Departing)
            engine.ExecuteCommand(sa::COMMAND_DO_FADE, 250, 1);
        if (taxi.blip >= 0)
            engine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, taxi.blip);
        if (taxi.driver > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, taxi.driver))
            engine.ExecuteCommand(sa::COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED, taxi.driver);
        if (DoesShortcutTaxiExist())
            engine.ExecuteCommand(sa::COMMAND_MARK_CAR_AS_NO_LONGER_NEEDED, taxi.vehicle);
        taxi = {};
    }

    void CWorld::StartShortcutTaxi(const CVector& player)
    {
        // LCS CGameLogic consumes a mission drop-off once, even if no stop is close enough.
        m_bTaxiRestartPending = false;
        if (!m_TaxiDestination)
            return;
        const auto destination = *m_TaxiDestination;
        m_TaxiDestination.reset();
        const tTaxiStop* start = nullptr;
        float closest = 100.f;
        for (const auto& stop : m_TaxiStarts)
        {
            const float distance = (stop.position - player).GetLength();
            if (distance < closest)
            {
                closest = distance;
                start = &stop;
            }
        }
        if (!start)
            return;
        constexpr int cabbie = 166; // LCS MI_CABBIE in the source vehicle table.
        const int model = m_ModelInfo.Store().GetVehicleModel(cabbie);
        auto& engine = m_ScriptEngine;
        CStreaming::CModelRequest request(engine, model, model >= 0);
        if (model < 0 || !engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
        {
            m_Scripts.m_Log << "SHORTCUT_TAXI missing CABBIE model\n";
            return;
        }
        auto& taxi = m_ShortcutTaxi;
        const auto at = start->position;
        engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, model, at.x, at.y, at.z, sa::tScriptOutput{0});
        taxi.vehicle = engine.GetResult();
        if (!DoesShortcutTaxiExist())
        {
            taxi = {};
            m_Scripts.m_Log << "SHORTCUT_TAXI vehicle allocation failed\n";
            return;
        }
        m_ModelInfo.ApplyHandling(taxi.vehicle, cabbie);
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, taxi.vehicle, start->heading);
        engine.ExecuteCommand(sa::COMMAND_CREATE_RANDOM_CHAR_AS_DRIVER, taxi.vehicle, sa::tScriptOutput{0});
        taxi.driver = engine.GetResult();
        if (taxi.driver <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, taxi.driver))
        {
            m_Scripts.m_Log << "SHORTCUT_TAXI driver allocation failed\n";
            engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, taxi.vehicle);
            taxi = {};
            return;
        }
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_CRUISE_SPEED, taxi.vehicle, 0.f);
        engine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_CAR, taxi.vehicle, sa::tScriptOutput{0});
        taxi.blip = engine.GetResult();
        if (taxi.blip >= 0)
            engine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, taxi.blip, 1);
        taxi.destination = destination;
        m_Scripts.m_Log << "SHORTCUT_TAXI vehicle=" << taxi.vehicle << " driver=" << taxi.driver
                        << " start=" << at.x << "," << at.y << " destination=" << destination.position.x
                        << "," << destination.position.y << std::endl;
    }

    void CWorld::ProcessShortcutTaxi()
    {
        auto& taxi = m_ShortcutTaxi;
        if (!m_Player.m_bSpawned || (!m_TaxiDestination && taxi.vehicle < 0 && !m_bTaxiRestartPending))
            return;
        if (IsRestartingAfterDeath() || IsRestartingAfterArrest())
        {
            ClearShortcutTaxi();
            m_bTaxiRestartPending = m_TaxiDestination.has_value();
            return;
        }
        auto& engine = m_ScriptEngine;
        const int actor = m_Player.m_nActor;
        if (m_bTaxiRestartPending && engine.ExecuteCommand(sa::COMMAND_IS_PLAYER_PLAYING, m_Player.m_nPlayer))
            StartShortcutTaxi(GetPosition(actor));
        const int car = taxi.vehicle;
        if (car < 0)
            return;
        using enum tShortcutTaxi::eState;
        const auto now = m_Scripts.m_VM.m_nClock;
        if (!DoesShortcutTaxiExist() || engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car) ||
            !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, taxi.driver) ||
            engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, taxi.driver))
            return ClearShortcutTaxi();
        engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, car, sa::tScriptOutput{0});
        if (engine.GetResult() != taxi.driver)
            return ClearShortcutTaxi();
        engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, sa::tScriptOutput{0});
        if (engine.GetResult() < 250)
            return ClearShortcutTaxi();
        const bool aboard = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, actor, car);
        if (taxi.state == Waiting && !aboard)
        {
            if ((GetPosition(actor) - GetPosition(car, true)).GetLength() > 120.f)
                return ClearShortcutTaxi();
            // Convert only an actual driver-entry task targeting this cab.
            if (const auto target = DriverEntryTarget(actor);
                target && target == reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetVehicle)(car))
                engine.ExecuteCommand(sa::COMMAND_TASK_ENTER_CAR_AS_PASSENGER, actor, car, -1, -1);
            return;
        }
        if (!aboard)
        {
            if (taxi.state == Leaving)
            {
                engine.ExecuteCommand(sa::COMMAND_SET_CAR_CRUISE_SPEED, car, 18.f);
                engine.ExecuteCommand(sa::COMMAND_CAR_WANDER_RANDOMLY, car);
            }
            return ClearShortcutTaxi();
        }
        if (taxi.state == Waiting)
        {
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, car, 9, 2500);
            engine.ExecuteCommand(sa::COMMAND_DO_FADE, 2500, 0);
            taxi.state = Departing;
            taxi.deadline = now + 3000;
        }
        else if (taxi.state == Departing && now >= taxi.deadline)
        {
            const auto at = taxi.destination.position;
            engine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
            PlaceVehicle(car, at);
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, car, taxi.destination.heading);
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, car, 20.f);
            engine.ExecuteCommand(sa::COMMAND_DO_FADE, 1000, 1);
            taxi.state = Arriving;
            taxi.deadline = now + 1500;
        }
        else if (taxi.state == Arriving && now >= taxi.deadline)
        {
            engine.ExecuteCommand(sa::COMMAND_STORE_SCORE, m_Player.m_nPlayer, sa::tScriptOutput{0});
            const int fare = std::clamp(engine.GetResult(), 0, 9);
            engine.ExecuteCommand(sa::COMMAND_ADD_SCORE, m_Player.m_nPlayer, -fare);
            engine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_CAR, actor, car);
            taxi.state = Leaving;
            m_Scripts.m_Log << "SHORTCUT_TAXI arrived vehicle=" << car << " fare=" << fare << std::endl;
        }
    }

    void CWorld::CheckDeathArrest()
    {
        auto& vm = m_Scripts.m_VM;
        if (!m_Player.m_bSpawned || m_nMissionFlag < 0 || !vm.m_aScriptSpace.at(m_nMissionFlag).AsInt())
            return;
        const bool died = IsRestartingAfterDeath();
        if (!died && !IsRestartingAfterArrest())
            return;
        for (auto& script : vm.m_Active)
        {
            auto& t = *script;
            const auto from = t.m_nCurrentIP;
            const auto depth = t.m_Stack.size();
            if (!vm.InterruptForDeathArrest(t, vm.m_aScriptSpace.at(m_nMissionFlag)))
                continue;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_PRINTS);
            m_Scripts.m_Log << "DEATH_ARREST mission=" << t.m_nMissionId << " cause=" << (died ? "death" : "arrest")
                            << " depth=" << depth << " from=" << from << " resume=" << t.m_nCurrentIP << "\n"
                            << std::flush;
            break;
        }
    }

    void CWorld::UpdateStreamedObjects(unsigned dt)
    {
        if (dt < m_nPlacementDelay)
        {
            m_nPlacementDelay -= dt;
            return;
        }
        // SA retains the original dummy while its active object is streamed in.
        // Keep the generation-bearing dummy handle in the object's binding.
        m_nPlacementDelay = 150;
        const sa::CPlacementPool objects(eElement::Object), dummies(eElement::Dummy);
        const auto& models = CGameResources::Active().m_Bindings;
        auto& store = m_ModelInfo.m_Elements;
        // Native inventory changes (for example, an ambient cop drawing a
        // gun) do not pass through GIVE_WEAPON_TO_CHAR. Only infer a source
        // for a Stories owner and an unambiguous action. A recorded slot wins.
        {
            using namespace sa::addr;
            auto pool = *reinterpret_cast<u8**>(PedPool);
            const auto flags = pool ? *reinterpret_cast<const u8**>(pool + PoolFlags) : nullptr;
            const auto count = flags ? *reinterpret_cast<const unsigned*>(pool + PoolCapacity) : 0;
            for (unsigned i = 0; i < count && count <= 65535; ++i)
            {
                if (flags[i] & 0x80)
                    continue;
                const int actor = int(i << 8) | flags[i];
                auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
                if (!ped || ped[PedActiveWeaponSlot] >= 13)
                    continue;
                const int slot = ped[PedActiveWeaponSlot];
                const int type = *reinterpret_cast<const int*>(ped + PedWeapons + slot * WeaponSize);
                if (type <= 0 || store.Source({eElement::Weapon, actor, slot}, type))
                    continue;
                const int model = *reinterpret_cast<const uint16_t*>(ped + EntityModelOffset);
                if (actor != m_Player.m_nActor && !m_ModelInfo.IsStoryPed(model) &&
                    !store.Source({eElement::Ped, actor}, model))
                    continue;
                int source = m_ModelInfo.WeaponSource(actor, type, slot);
                // Native NPC grants have a real donor model but no SCM operand.
                // A stock M4 identifies the rifle, never the M60/M249 action alias.
                if (source < 0 && actor != m_Player.m_nActor)
                {
                    const int held = *reinterpret_cast<const int*>(ped + PedWeaponModel);
                    const int donor = held > 0 ? CWeapon::ToScript(type, held) : -1;
                    if (donor > 0)
                        source = IsVcs() ? donor : CWeapon::ToLiberty(type);
                }
                if (source > 0 && m_ModelInfo.WeaponVisual(source) >= CModelBindings::ExtendedStart)
                    m_ModelInfo.RecordWeapon(actor, type, source);
            }
        }
        // SA's ambient streaming list covers the stock weapon models. Stories pickups
        // have independent clumps, and the inventory action also needs the SA model.
        if (m_Player.m_bSpawned && IsPedValid(m_Player.m_nActor))
        {
            const auto player = GetPosition(m_Player.m_nActor);
            using namespace sa::addr;
            const auto request = [](int model)
            {
                const auto info = model > 0 ? host::ModelInfo(model) : nullptr;
                if (info && !*reinterpret_cast<void**>(info + ModelRwObject))
                    reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(model, 0);
            };
            for (const auto& [handle, source] : m_DroppedWeapons)
            {
                const auto* pickup = sa::tPickup::Resolve(handle);
                if (!pickup || pickup->model != m_ModelInfo.WeaponVisual(source))
                    continue;
                const CVector pos{pickup->x / 8.f, pickup->y / 8.f, pickup->z / 8.f};
                if ((pos - player).GetLength() > 60.f)
                    continue;
                request(pickup->model);
                const int type = IsVcs() ? CWeapon::ToNative(source) : CWeapon::FromLiberty(source);
                const auto weapon = reinterpret_cast<const u8*(__cdecl*)(int, int)>(GetWeaponInfo)(type, 1);
                if (weapon)
                    request(*reinterpret_cast<const int*>(weapon + WeaponModel));
            }
            for (const auto& [handle, owner] : m_Pickups.Entries())
            {
                const auto* pickup = sa::tPickup::Resolve(handle);
                if (!pickup || pickup->model < CModelBindings::ExtendedStart)
                    continue;
                const CVector pos{pickup->x / 8.f, pickup->y / 8.f, pickup->z / 8.f};
                if ((pos - player).GetLength() > 60.f)
                    continue;
                const auto* binding = store.Find({eElement::Pickup, handle});
                if (!binding || binding->native != pickup->model)
                    continue;
                request(pickup->model);
                const auto info = host::ModelInfo(pickup->model);
                const auto stock = host::ModelInfo(346);
                if (!info || !stock || *reinterpret_cast<void**>(info) != *reinterpret_cast<void**>(stock))
                    continue;
                const int type = *reinterpret_cast<const int*>(info + WeaponModelType);
                if (type <= 0 || type > 46)
                    continue;
                const auto weapon = reinterpret_cast<const u8*(__cdecl*)(int, int)>(GetWeaponInfo)(type, 1);
                if (weapon)
                    request(*reinterpret_cast<const int*>(weapon + WeaponModel));
            }
        }
        for (int i = 0; i < objects.Capacity(); ++i)
        {
            const int ref = objects.Handle(i);
            const auto item = objects.Resolve(ref);
            if (!item)
                continue;
            // A hit on SA damage type 20 only removes the mesh. Use
            // regenerating fragments when the bound PS2 mesh supports them.
            if (item[sa::addr::ObjectDamageEffect] == 20 && host::BindBreakable(item))
                item[sa::addr::ObjectDamageEffect] = 200;
            if (item[sa::addr::ObjectSource] != 1)
                continue;
            const int parent = dummies.HandleOf(*reinterpret_cast<void**>(item + sa::addr::ObjectDummy));
            auto placement = dummies.Identify(parent, store.Game(), models);
            if (!placement || placement->native != *reinterpret_cast<uint16_t*>(item + sa::addr::EntityModelOffset))
                continue;
            store.Bind({eElement::Dummy, parent}, placement->id.source, placement->native);
            store.Bind({eElement::Object, ref, parent + 1}, placement->id.source, placement->native);
        }
    }

    void CWorld::ObservePickupRewards()
    {
        if (!m_Player.m_bSpawned || !IsPedValid(m_Player.m_nActor))
            return;
        // IsPickUpPickedUp clears the matched entry. Observe SA's collection
        // buffer without consuming it or giving ammo a second time.
        const auto events = reinterpret_cast<const int*>(sa::addr::CollectedPickups);
        for (unsigned i = 0; i < m_ObservedPickups.size(); ++i)
        {
            const int ref = events[i];
            if (std::exchange(m_ObservedPickups[i], ref) == ref || !ref)
                continue;
            if (auto drop = m_DroppedWeapons.find(ref); drop != m_DroppedWeapons.end())
            {
                const int source = drop->second;
                const int type = IsVcs() ? CWeapon::ToNative(source) : CWeapon::FromLiberty(source);
                m_ModelInfo.RecordWeapon(m_Player.m_nActor, type, source);
                m_DroppedWeapons.erase(drop);
                continue;
            }
            if (!m_Pickups.Contains(ref))
                continue;
            const auto* pickup = m_ModelInfo.m_Elements.Find({eElement::Pickup, ref});
            if (!pickup)
                continue;
            int source = -1;
            for (const auto& [id, weapon] : m_ModelInfo.m_SourceWeapons)
            {
                if (weapon.model < 0)
                    continue;
                if (pickup->id.source != weapon.model &&
                    !(IsVcs() && pickup->id.source < 0 && m_ModelInfo.GetModelId(weapon.model) == pickup->native))
                    continue;
                if (source != -1)
                {
                    // A shared primary model can represent a plain pickup
                    // or an explicitly identified alternate weapon.
                    const int type = IsVcs() ? CWeapon::ToNative(id) : CWeapon::FromLiberty(id);
                    const int resolved = m_ModelInfo.WeaponSource(m_Player.m_nActor, type);
                    // A different held model sharing the same SA action must
                    // not override the actual pickup (e.g. M4 versus M60).
                    if (resolved == id)
                        source = id;
                    break;
                }
                source = id;
            }
            if (source <= 0)
                continue;
            const int native = IsVcs() ? CWeapon::ToNative(source) : CWeapon::FromLiberty(source);
            const int slot = m_ModelInfo.RecordWeapon(m_Player.m_nActor, native, source);
            if (slot >= 0)
                m_Scripts.m_Log << "PICKUP collected=" << ref << " source=" << source << " slot=" << slot << "\n";
        }
        std::erase_if(m_DroppedWeapons, [](const auto& drop) { return !sa::tPickup::Resolve(drop.first); });
    }

    void CWorld::UpdateFrenzy(bool leaving)
    {
        if (!m_FrenzyMessage)
            return;
        using namespace sa::addr;
        auto& message = *reinterpret_cast<const char**>(FrenzyStartMessage);
        if (message == m_FrenzyMessage->c_str())
        {
            if (reinterpret_cast<bool(__cdecl*)()>(FrenzyOnGoing)())
            {
                if (!leaving)
                    return;
                reinterpret_cast<void(__cdecl*)()>(FailKillFrenzy)();
            }
            message = nullptr;
        }
        // CDarkel restores the native weapon. Recover its source identity
        // only if that action is actually in the player's inventory again.
        if (!leaving && m_InterruptedWeapon && m_Player.m_bSpawned)
            m_ModelInfo.RecordWeapon(m_Player.m_nActor, m_InterruptedWeapon->native, m_InterruptedWeapon->id.source);
        m_InterruptedWeapon.reset();
        m_FrenzyMessage.reset();
    }

    void CWorld::UpdateElementBindings()
    {
        UpdateFrenzy(false);
        using namespace sa::addr;
        auto& store = m_ModelInfo.m_Elements;
        if (m_Player.m_bSpawned && m_Player.m_nActor >= 0 &&
            !store.Source({eElement::Player, 0}, m_Player.m_nActor))
            store.Bind({eElement::Player, 0}, 0, m_Player.m_nActor);
        const sa::CPlacementPool dummies(eElement::Dummy);
        store.Sweep([&](CElementStore::tInstance instance, const CElementStore::tBinding& binding)
        {
            const int handle = instance.handle;
            switch (instance.kind)
            {
            case eElement::Weapon:
            {
                auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(handle);
                if (!ped || unsigned(instance.slot) >= 13 ||
                    *reinterpret_cast<int*>(ped + PedWeapons + instance.slot * WeaponSize) != binding.native)
                    return false;
                if (instance.slot == ped[PedActiveWeaponSlot])
                    m_ModelInfo.RefreshWeapon(handle, binding.id.source);
                return true;
            }
            case eElement::Player:
                return m_Player.m_bSpawned && m_Player.m_nActor == binding.native;
            case eElement::Pickup:
            {
                if (!m_Pickups.Contains(handle))
                    return false;
                const int visual = m_ModelInfo.GetPickupVisual(binding.id.source, binding.native);
                if (visual >= 0)
                {
                    const auto pickup = sa::tPickup::Resolve(handle);
                    if (pickup && pickup->model == binding.native && pickup->ApplyVisual(visual))
                        m_Scripts.m_Log << "PICKUP visual=" << visual << " source=" << binding.id.source
                                        << " effect=" << binding.native << " handle=" << handle << "\n";
                }
                return true;
            }
            case eElement::Projectile:
                return binding.launch && CWeapon::ProjectileAlive(handle, binding.native, binding.launch->expires);
            case eElement::Dummy:
            {
                auto entity = dummies.Resolve(handle);
                return entity && *reinterpret_cast<uint16_t*>(entity + EntityModelOffset) == binding.native;
            }
            case eElement::Ped:
            case eElement::Object:
            case eElement::Vehicle:
            {
                const auto lookup = instance.kind == eElement::Ped ? GetPed :
                                    instance.kind == eElement::Object ? GetObjectFromPool : GetVehicle;
                auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(lookup)(handle);
                if (entity && instance.kind == eElement::Object && instance.slot > 0 &&
                    dummies.HandleOf(*reinterpret_cast<void**>(entity + ObjectDummy)) != instance.slot - 1)
                    return false;
                return entity && *reinterpret_cast<uint16_t*>(entity + EntityModelOffset) == binding.native;
            }
            default:
                return true;
            }
        });
    }

    void CWorld::Process(unsigned dt, bool restored)
    {
        if (IsLcs())
        {
            CObject::ProcessFlameContacts();
            ProcessShortcutTaxi();
            const bool onMission = m_nMissionFlag >= 0 && m_Scripts.m_VM.m_aScriptSpace.at(m_nMissionFlag).AsInt();
            m_Garages.ProcessImports(*this, onMission);
            for (const int id : m_Markers.SetOnMission(onMission))
            {
                const int display = onMission ? 0 : 2;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, id, display);
                m_Scripts.m_Log << "RADAR contact=" << id << " display=" << display << std::endl;
            }
        }
        ObservePickupRewards();
        UpdateElementBindings();
        // LCS CColStore::LoadCollision selects the first non-generic level
        // in addition to the player's normal streaming area. The SA collision
        // store finds the converted COL by the original LevelPos point.
        if (const int level = m_AllowedCollision[0] ? m_AllowedCollision[0] : m_AllowedCollision[1])
        {
            static const CVector levels[] = {
                {1060.f, -800.f, 0.f}, {350.f, -624.f, 0.f}, {-670.f, -511.f, 0.f}};
            reinterpret_cast<void(__cdecl*)(const CVector&, int)>(sa::addr::SetCollisionRequired)(levels[level - 1], 0);
        }
        UpdateStreamedObjects(dt);
        if (m_nFrozenPedZoom >= 0)
            *reinterpret_cast<int*>(sa::addr::PedZoom) = m_nFrozenPedZoom;
        if (m_nRemoteCar >= 0 && GetRemoteVehicle() != m_nRemoteCar)
            RestoreRemoteDetonation();
        if (m_OnscreenTimer.index >= 0)
        {
            auto& value = m_Scripts.m_VM.m_aScriptSpace.at(m_OnscreenTimer.index);
            value = m_OnscreenTimer.Process(value.AsInt(), dt);
        }
        if (m_fWorldTimer >= 0.f)
            m_fWorldTimer += dt * .001f;
        if (m_bFreezeClock)
            *reinterpret_cast<u32*>(sa::addr::LastClockTick) =
                *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds);
        m_Hud.Process(dt, m_bHudHidden || m_CutsceneMgr.m_bPlaying || !m_bHandedOff);
        m_PathFind.UpdateBridge(dt);
        if (IsLcs() && restored)
            m_Trains.Process(*this, dt);
        if (restored)
            m_Planes.Process(*this);
        m_Ferry.Process(*this, dt);
        m_DollarParticle.Process(dt);
        ProcessParticleEmitters();
        for (const auto& [id, light] : m_Markers.Coronas())
            CCoronas::RegisterScriptLight(reinterpret_cast<uintptr_t>(&light), light.position, light.size,
                                          m_apCoronaTextures[light.texture], light.flare, light.red, light.green,
                                          light.blue);
        m_Vehicles.Process(*this, dt);
        if (!m_Cranes.empty())
            ProcessCranes(dt);
        m_Winch.Process(*this);
        m_Objects.ProcessAttachments();
        m_Objects.UpdateScenery(m_nArea, m_nSharedArea, dt, m_Scripts.m_Log);
        m_Peds.ProcessCombat(*this, m_Scripts.m_VM.m_nClock);
        if (m_Player.m_bSpawned && IsPedValid(m_Player.m_nActor))
        {
            const auto position = GetPosition(m_Player.m_nActor);
            if (IsVcs())
                m_FerrisWheel.Process(*this, position, dt);
            m_Zones.Update(*this, position);
            // Scripts can lock the pad and still request traffic in the active exterior.
            if (restored && m_bControlReady && CanSeeOutside() && !m_CutsceneMgr.m_bPlaying)
                m_Population.Process(*this, position);
            else
                m_Population.Clear();
            m_Radio.UpdateZone(m_CutsceneMgr.m_bPlaying ? nullptr : &position);
        }
        else
        {
            m_Population.Clear();
            m_Radio.UpdateZone(nullptr);
        }
        if (m_Rubbish.m_bVisible && CanSeeOutside() && !m_CutsceneMgr.m_bPlaying && m_Player.m_bSpawned)
            m_Rubbish.Process(GetPosition(m_Player.m_nActor), dt);
        m_Camera.Process(m_ScriptEngine, m_Scripts.m_VM.m_nClock);
    }

    void CWorld::RestoreShells()
    {
        RestoreSharedArea();
        for (auto [item, mask] : m_HiddenShells)
            item[0x1c] = (item[0x1c] & ~0x81u) | mask;
        m_HiddenShells.clear();
    }

    void CWorld::HideStaticCopy(int slot, int area, CVector position)
    {
        // Free-roam interiors can contain the same decoration in the IPL.
        // A script-created breakable must own both collision and visibility.
        auto pool = *reinterpret_cast<u8**>(sa::addr::BuildingPool);
        if (!pool || !area)
            return;
        const int size = *reinterpret_cast<int*>(pool + 8);
        const auto flags = *reinterpret_cast<const u8**>(pool + 4);
        const auto base = *reinterpret_cast<u8**>(pool);
        Require(size > 0 && size < 500000 && flags && base, "building pool");
        for (int k = 0; k < size; ++k)
        {
            auto item = base + k * 0x38;
            if ((flags[k] & 128) || *reinterpret_cast<uint16_t*>(item + 0x22) != slot)
                continue;
            if (item[sa::addr::EntityAreaOffset] != area &&
                !(area == m_nSharedArea && m_SharedEntities.contains({eElement::Building, (k << 8) | flags[k]})))
                continue;
            auto matrix = *reinterpret_cast<u8**>(item + 0x14);
            CVector p;
            std::memcpy(&p, matrix ? matrix + 0x30 : item + 4, sizeof p);
            if ((p - position).GetLength() > .1f)
                continue;
            if (m_HiddenShells.emplace(item, item[0x1c] & 0x81).second)
                m_Scripts.m_Log << "SHELL script model=" << slot << " area=" << area << "\n";
            item[0x1c] &= ~0x81u;
        }
    }

    void CWorld::SwapShells(int id, CVector at)
    {
        // The SA renderer respects areas, but some collision queries still hit the
        // exterior volume. Suppress only the exact exterior entity selected by the
        // PS2 swap, preserving its original visibility and collision bits.
        RestoreShells();
        auto pool = *reinterpret_cast<u8**>(sa::addr::BuildingPool);
        auto size = *reinterpret_cast<int*>(pool + 8);
        auto flags = *reinterpret_cast<const u8**>(pool + 4);
        auto base = *reinterpret_cast<u8**>(pool);
        Require(size > 0 && size < 500000 && flags && base, "building pool");
        // SA's vertical line query considers other areas. In overlapping PS2
        // rooms the upper floor of a different variant can intercept the ray.
        for (int k = 0; k < size; k++)
        {
            if (flags[k] & 128)
                continue;
            auto item = base + k * 0x38;
            if (!item[0x2f] || item[0x2f] == 13 || item[0x2f] == id || !(item[0x1c] & 1))
                continue;
            m_HiddenShells.emplace(item, item[0x1c] & 0x81);
            item[0x1c] &= ~1u;
        }
        // SA can draw a linked low-detail parent when the last visible
        // child disappears. Keep the whole replacement reversible.
        const sa::CPlacementPool buildings(eElement::Building);
        std::map<u8*, unsigned> hiddenChildren;
        auto hide = [&](u8* item)
        {
            using namespace sa::addr;
            if (!item || !m_HiddenShells.emplace(item, item[EntityFlagsOffset] & 0x81).second)
                return;
            item[EntityFlagsOffset] &= ~0x81u;
            auto* lod = *reinterpret_cast<u8**>(item + EntityLod);
            if (lod && buildings.HandleOf(lod) >= 0 && ++hiddenChildren[lod] >= lod[EntityLodChildren])
            {
                m_HiddenShells.emplace(lod, lod[EntityFlagsOffset] & 0x81);
                lod[EntityFlagsOffset] &= ~0x81u;
            }
        };
        for (const auto& [key, entries] : m_ExteriorSwaps)
        {
            const int state = m_States.contains(key) ? m_States.at(key) : 0;
            for (auto [variant, handle] : entries)
                if (variant != state)
                    hide(buildings.Resolve(handle));
        }
        if (!id)
            return;
        auto others = m_HiddenShells.size();
        for (const auto& [object, state] : m_Objects.m_State)
            if (state.sceneryArea == id && state.scenerySlot >= 0 && IsObjectValid(object))
                HideStaticCopy(state.scenerySlot, id, state.sceneryPosition);
        for (auto& shell : m_Shells)
        {
            if (shell.area != id || (at - shell.position).GetLength() > 500.f)
                continue;
            for (int k = 0; k < size; k++)
            {
                if (flags[k] & 128)
                    continue;
                auto item = base + k * 0x38;
                if (*reinterpret_cast<unsigned short*>(item + 0x22) != shell.slot || item[0x2f] != 0)
                    continue;
                auto matrix = *reinterpret_cast<u8**>(item + 0x14);
                CVector p;
                memcpy(&p, matrix ? matrix + 0x30 : item + 4, sizeof p);
                if ((p - shell.position).GetLength() > .1f)
                    continue;
                hide(item);
            }
        }
        m_Scripts.m_Log << "SHELL disabled=" << m_HiddenShells.size() - others << " area=" << id << "\n"
                        << std::flush;
    }

    static void RestoreDoorHeading(CEntryExitManager::Gate& route, const CEntryExitManager::Gate& target)
    {
        const float angle = target.yaw * .0174532925f;
        const CVector outward{-std::sin(angle), std::cos(angle), 0.f};
        if ((route.land - target.entry + outward * 2.f).GetLength() < .001f &&
            std::abs(std::remainder(route.heading - target.yaw - 180.f, 360.f)) < .001f)
        {
            route.land = target.entry + outward * 2.f;
            route.heading = target.yaw;
        }
    }

    void CWorld::LoadWorld()
    {
        std::ifstream f(ResourcePath("ROOMS")), e(ResourcePath("ENEX"));
        std::ifstream shellFile(ResourcePath("SHELLS"));
        Shell s;
        while (shellFile >> s.area >> s.slot >> s.position.x >> s.position.y >> s.position.z)
            m_Shells.push_back(s);
        u32 hash;
        int state;
        Room a;
        CEntryExitManager::Gate g;
        while (f >> hash >> state >> a.area >> a.center.x >> a.center.y >> a.center.z >> a.radius)
            m_Rooms[{hash, state}] = a;
        while (e >> g.name >> g.from >> g.entry.x >> g.entry.y >> g.entry.z >> g.width >> g.depth >> g.yaw >>
               g.to >> g.land.x >> g.land.y >> g.land.z >> g.heading)
        {
            auto& gates = m_EntryExitMgr.m_Gates;
            // Only migrate the exact two-metre offset emitted by the old
            // converter. Leave hand-authored coordinates and headings intact.
            if (!g.to && !gates.empty())
            {
                auto& street = gates.back();
                if (!street.from && street.to == g.from && street.name == g.name)
                {
                    RestoreDoorHeading(g, street);
                    // Nearby paired doors use script headings on both sides.
                    // Remote shop templates use a model marker facing the wall.
                    const auto separation = street.entry - g.entry;
                    if (std::hypot(separation.x, separation.y) < 64.f)
                        RestoreDoorHeading(street, g);
                }
            }
            gates.push_back(g);
        }
        Require(!m_Rooms.empty() && !m_EntryExitMgr.m_Gates.empty() && e.eof(), "invalid VCS world metadata");
        // The PS2 mall and reusable shop sets are separate stages. Do not
        // expose the unrelated street above or below their remote landings.
        for (const auto& gate : m_EntryExitMgr.m_Gates)
            if (!gate.from && gate.to && (gate.entry - gate.land).GetLength() > 64.f)
                m_DetachedAreas.insert(gate.to);
        // Alternate states of a staged building share the same swap key.
        for (const auto& [key, room] : m_Rooms)
            if (m_DetachedAreas.contains(room.area))
                for (const auto& [other, variant] : m_Rooms)
                    if (key.first == other.first)
                        m_DetachedAreas.insert(variant.area);
        m_Scripts.m_Log << "WORLD swaps=" << m_Rooms.size() << " enex=" << m_EntryExitMgr.m_Gates.size() / 2;
        for (auto addr : {sa::addr::BuildingPool, sa::addr::ObjectPool, sa::addr::DummyPool})
        {
            auto pool = *reinterpret_cast<u8**>(addr);
            if (!pool)
                continue;
            auto size = *reinterpret_cast<int*>(pool + 8);
            auto slots = *reinterpret_cast<const u8**>(pool + 4);
            if (slots && size > 0 && size < 500000)
            {
                int used = 0;
                for (int k = 0; k < size; k++)
                    used += !(slots[k] & 128);
                m_Scripts.m_Log << " pool=" << used << "/" << size;
            }
        }
        m_Scripts.m_Log << "\n" << std::flush;
    }

    // SA considers area 13 visible in every scene. Only assign it to
    // members of the active room, never to the entire exterior IPL.
    static constexpr int SharedEntityArea = 13;

    bool CWorld::CanSeeOutside() const
    {
        return *reinterpret_cast<const int*>(sa::addr::CurrentArea) == 0;
    }

    int CWorld::EntityArea(eElement kind, int handle, int area)
    {
        if (!m_nSharedArea || area != m_nSharedArea)
            return area;
        m_SharedEntities.insert({kind, handle});
        return SharedEntityArea;
    }

    void CWorld::RestoreSharedArea()
    {
        if (!m_nSharedArea)
            return;
        const sa::CPlacementPool buildings(eElement::Building), dummies(eElement::Dummy), objects(eElement::Object);
        for (const auto& entry : m_SharedEntities)
        {
            // Resolve generation-bearing handles again. A script may have
            // deleted the original actor or object and reused its pool slot.
            u8* item = nullptr;
            switch (entry.kind)
            {
            case eElement::Building: item = buildings.Resolve(entry.handle); break;
            case eElement::Dummy: item = dummies.Resolve(entry.handle); break;
            case eElement::Object: item = objects.Resolve(entry.handle); break;
            case eElement::Ped:
                item = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(entry.handle);
                break;
            default: break;
            }
            if (item && item[sa::addr::EntityAreaOffset] == SharedEntityArea)
                item[sa::addr::EntityAreaOffset] = u8(m_nSharedArea);
        }
        if (IsLcs())
            m_Buildings.SetInteriorView(false);
        m_SharedEntities.clear();
        m_nSharedArea = 0;
    }

    int CWorld::ApplySceneArea(int id)
    {
        using namespace sa::addr;
        RestoreSharedArea();
        // LCS swaps already use shared IPL cells. VCS supplies separate
        // room IPLs and SwapShells removes only the matching closed facade.
        const bool shared = id > 0 && id != SharedEntityArea &&
                            (IsLcs() || (!m_DetachedAreas.contains(id) &&
                                          std::any_of(m_Shells.begin(), m_Shells.end(),
                                                      [id](const Shell& s) { return s.area == id; })));
        if (shared)
        {
            m_nSharedArea = id;
            if (IsLcs())
                m_Buildings.SetInteriorView(true);
            const auto include = [&](eElement kind, int handle, u8* item)
            {
                if (item && item[EntityAreaOffset] == id)
                    item[EntityAreaOffset] = u8(EntityArea(kind, handle, id));
            };
            for (auto kind : {eElement::Building, eElement::Dummy, eElement::Object})
            {
                if (IsLcs() && kind != eElement::Object)
                    continue;
                const sa::CPlacementPool pool(kind);
                for (int i = 0; i < pool.Capacity(); ++i)
                {
                    const int handle = pool.Handle(i);
                    include(kind, handle, pool.Resolve(handle));
                }
            }
            // Actors can be created before the player is warped into the room.
            if (auto pool = *reinterpret_cast<u8**>(PedPool))
            {
                const int count = *reinterpret_cast<const int*>(pool + PoolCapacity);
                const auto slots = *reinterpret_cast<const u8**>(pool + PoolFlags);
                Require(count > 0 && count < 500000 && slots, "ped pool");
                for (int i = 0; i < count; ++i)
                {
                    const int handle = (i << 8) | slots[i];
                    if (!(slots[i] & 128) && handle != m_Player.m_nActor)
                        include(eElement::Ped, handle, reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(handle));
                }
            }
        }
        const int hostArea = shared ? 0 : id;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_AREA_VISIBLE, hostArea);
        if (m_Player.m_bSpawned)
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, m_Player.m_nActor, hostArea);
        m_Scripts.m_Log << "SCENE room=" << id << " host=" << hostArea << " shared=" << m_SharedEntities.size()
                        << "\n";
        return hostArea;
    }

    void CWorld::SetVisibleArea(int id)
    {
        m_nArea = id;
        ApplySceneArea(id);
    }

    void CWorld::SelectArea(int id, CVector at)
    {
        if (IsVcs())
            SwapShells(id, at);
        SetVisibleArea(id);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, at.x, at.y);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
        m_Scripts.m_Log << "AREA " << id << " xyz=" << at.x << "," << at.y << "," << at.z << "\n" << std::flush;
    }

    static int FindInteriorBuilding(CVector at)
    {
        // Script placements may enter static interiors far from every ENEX.
        // Look up the installed IPL and collision bounds even while the room
        // is hidden. Do not allocate a placeable matrix for compact buildings.
        using namespace sa::addr;
        const auto pool = *reinterpret_cast<u8**>(BuildingPool);
        if (!pool)
            return 0;
        const int count = *reinterpret_cast<const int*>(pool + 8);
        const auto slots = *reinterpret_cast<const u8**>(pool + 4);
        const auto base = *reinterpret_cast<u8**>(pool);
        Require(count > 0 && count < 500000 && slots && base, "building pool");
        int area = 0;
        float nearest = std::numeric_limits<float>::max();
        for (int i = 0; i < count; ++i)
        {
            if (slots[i] & 128)
                continue;
            auto item = base + i * BuildingStride;
            const int id = item[EntityAreaOffset];
            if (!id || id == 13)
                continue;
            const auto matrix = *reinterpret_cast<const u8**>(item + PlaceableMatrix);
            const auto origin =
                *reinterpret_cast<const CVector*>(matrix ? matrix + MatrixPosition : item + SimplePosition);
            if (!CWorld::HasExplicitHeight(origin))
                continue;
            const auto bounds = reinterpret_cast<const CVector*(__thiscall*)(void*)>(GetEntityColModel)(item);
            if (!bounds)
                continue;
            const auto delta = at - origin;
            CVector local;
            if (matrix)
            {
                const auto project = [&](unsigned axis)
                {
                    const auto& v = *reinterpret_cast<const CVector*>(matrix + axis);
                    return v.x * delta.x + v.y * delta.y + v.z * delta.z;
                };
                local = {project(0), project(16), project(MatrixUp)};
            }
            else
            {
                const float heading = *reinterpret_cast<const float*>(item + SimpleHeading);
                const float c = std::cos(heading), s = std::sin(heading);
                local = {c * delta.x + s * delta.y, c * delta.y - s * delta.x, delta.z};
            }
            if (local.x < bounds[0].x || local.x > bounds[1].x || local.y < bounds[0].y || local.y > bounds[1].y ||
                local.z < bounds[0].z - .1f || local.z > bounds[1].z + 2.f)
                continue;
            const float distance = (local - (bounds[0] + bounds[1]) * .5f).GetLength();
            if (distance < nearest)
            {
                area = id;
                nearest = distance;
            }
        }
        return area;
    }

    int CWorld::GetActiveArea(CVector at) const
    {
        if (IsLcs())
            return m_nArea;
        // A swap may precede a warp from outside the room's bounds. Resolve
        // the destination against active shells, including actors created before the player.
        float nearest = std::numeric_limits<float>::max();
        int area = m_nArea;
        for (auto& [hash, state] : m_States)
        {
            auto it = m_Rooms.find({hash, state});
            if (it == m_Rooms.end())
                continue;
            auto& room = it->second;
            float distance = (at - room.center).GetLength();
            if (distance <= room.radius && distance < nearest)
            {
                nearest = distance;
                area = room.area;
            }
        }
        if (nearest != std::numeric_limits<float>::max())
            return area;

        // Static underground interiors have ENEX landings but no building
        // swap. A script can place actors directly inside or back outside.
        // Use the span of each area's landings, including its upper floors.
        const bool deep = at.z < -100.f && at.z > -250.f;
        if (deep)
            if (const int id = FindInteriorBuilding(at))
                return id;
        for (const auto& gate : m_EntryExitMgr.m_Gates)
        {
            if (gate.from || !gate.to || !HasExplicitHeight(gate.land))
                continue;
            if (m_nArea == gate.to && !deep)
                return 0;
            if (!deep)
                continue;
            auto low = gate.land, high = low;
            for (const auto& other : m_EntryExitMgr.m_Gates)
            {
                if (other.from || other.to != gate.to || !HasExplicitHeight(other.land))
                    continue;
                low.x = std::min(low.x, other.land.x);
                low.y = std::min(low.y, other.land.y);
                low.z = std::min(low.z, other.land.z);
                high.x = std::max(high.x, other.land.x);
                high.y = std::max(high.y, other.land.y);
                high.z = std::max(high.z, other.land.z);
            }
            const float pad = gate.width + gate.depth;
            if (at.x >= low.x - pad && at.x <= high.x + pad && at.y >= low.y - pad && at.y <= high.y + pad &&
                at.z >= low.z - pad && at.z <= high.z + pad)
                return gate.to;
        }
        return area;
    }

    bool CWorld::SetSwap(u32 hash, int state)
    {
        // US PS2 0x23D3A0 walks the swap table. An exterior scene may pass
        // an unregistered key. No entry changes and no state is allocated.
        const auto first = m_Rooms.lower_bound({hash, std::numeric_limits<int>::min()});
        if (first == m_Rooms.end() || first->first.first != hash)
        {
            if (auto it = m_ExteriorSwaps.find(hash); it != m_ExteriorSwaps.end() &&
                (state == 0 || std::any_of(it->second.begin(), it->second.end(),
                                           [state](auto entry) { return entry.first == state; })))
            {
                m_States[hash] = state;
                SwapShells(m_nArea, m_Player.m_bSpawned ? GetPosition(m_Player.m_nActor) : CVector{});
                ApplySceneArea(m_nArea);
                m_Scripts.m_Log << "SWAP exterior hash=" << hash << " state=" << state
                                << " placements=" << it->second.size() << "\n";
                return true;
            }
            m_Scripts.m_Log << "SWAP unmatched hash=" << hash << " state=" << state << "\n";
            return true;
        }
        const auto current = m_States.find(hash);
        const int old = current == m_States.end() ? 0 : current->second;
        auto from = m_Rooms.find({hash, old}), to = m_Rooms.find({hash, state});
        // State zero restores the base IPL, which has no separate room entry.
        if (from == m_Rooms.end() && to == m_Rooms.end() && state != 0)
            return false;
        m_States[hash] = state;
        if (m_Player.m_bSpawned)
        {
            auto p = GetPosition(m_Player.m_nActor);
            if (to != m_Rooms.end() && (p - to->second.center).GetLength() <= to->second.radius + 3.f)
                SelectArea(to->second.area, to->second.center);
            else if (from != m_Rooms.end() && m_nArea == from->second.area)
                SelectArea(0, p);
        }
        m_Scripts.m_Log << "SWAP " << hash << " state=" << state << " area=" << m_nArea << "\n" << std::flush;
        return true;
    }

    CVector CWorld::ResolveScriptGround(CVector p)
    {
        // US 0x3D0424 (create car), 0x3D0EE8 (move car), 0x412B54 (move ped), 0x416AD8 (exit car).
        // These commands retain negative interior heights between the sentinels.
        if (IsLcs() && p.z <= -100.f)
        {
            // Retry with the scene loaded first. A title transition can
            // leave only interior collision in memory.
            const CVector at{p.x, p.y, 0.f};
            auto find = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, void**)>(
                sa::addr::FindGroundZFor3DCoord);
            bool hit = false;
            reinterpret_cast<void(__cdecl*)(const CVector&)>(sa::addr::EnsureCollisionInMemory)(at);
            p.z = find(p.x, p.y, 1000.f, &hit, nullptr);
            if (!hit)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, p.x, p.y);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, p.x, p.y, at.z);
                reinterpret_cast<void(__cdecl*)(const CVector&)>(sa::addr::EnsureCollisionInMemory)(at);
                p.z = find(p.x, p.y, 1000.f, &hit, nullptr);
            }
            // SLUS-21423 CWorld::FindGroundZForCoord (0x1794F8) and SA's
            // 2D query both return 20 on a miss. Scripts can create a ped
            // over open water and attach it to a boat in the same frame.
            if (!hit)
                p.z = reinterpret_cast<float(__cdecl*)(float, float)>(sa::addr::FindGroundZForCoord)(p.x, p.y);
            m_Scripts.m_Log << "GROUND query " << p.x << "," << p.y << " z=" << p.z << " hit=" << hit
                            << " area=" << m_nArea
                            << " host=" << *reinterpret_cast<const int*>(sa::addr::CurrentArea) << std::endl;
        }
        else if (p.z == -100.f || p.z <= -250.f)
            p.z = reinterpret_cast<float(__cdecl*)(float, float)>(sa::addr::FindGroundZForCoord)(p.x, p.y);
        return p;
    }

    bool CWorld::HasExplicitHeight(CVector p)
    {
        return p.z <= -100.f && p.z > -1000.f;
    }

    void CWorld::PlaceDeep(NativeEntity type, int handle, CVector at, bool useBase)
    {
        auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(uintptr_t(type))(handle);
        Require(entity != nullptr, "missing underground entity");
        if (useBase && type != NativeEntity::Object)
            at.z += reinterpret_cast<float(__thiscall*)(void*)>(
                sa::addr::GetDistanceFromCentreOfMassToBaseOfModel)(entity);
        auto methods = *reinterpret_cast<uintptr_t**>(entity);
        reinterpret_cast<void(__thiscall*)(void*, CVector, bool)>(methods[0x38 / sizeof(void*)])(entity, at,
                                                                                                 false);
    }

    void CWorld::PlacePed(int h, CVector at, bool detach)
    {
        if (HasExplicitHeight(at))
        {
            if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h))
            {
                if (detach)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, h, at.x, at.y, at.z);
                else
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, h,
                                                  sa::tScriptOutput{0});
                    PlaceVehicle(m_ScriptEngine.GetResult(), at);
                    return;
                }
            }
            PlaceDeep(NativeEntity::Ped, h, at);
        }
        else
            m_ScriptEngine.ExecuteCommand(detach &&
                                                  m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h)
                                              ? sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD
                                              : sa::COMMAND_SET_CHAR_COORDINATES,
                                          h, at.x, at.y, at.z);
    }

    void CWorld::PlaceVehicle(int h, CVector at, bool useBase)
    {
        // Both Leeds coordinate commands teleport with a fresh orientation
        // (SLUS-21590 0x3D0C80 -> 0x1402D8). SA keeps the previous rotation.
        // Reset it before placement so road rejoining and occupants see the new basis.
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_VEHICLE_QUATERNION, h, 0.f, 0.f, 0.f, 1.f);
        if (HasExplicitHeight(at))
            PlaceDeep(NativeEntity::Vehicle, h, at, useBase);
        else if (!useBase)
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES_NO_OFFSET, h, at.x, at.y, at.z);
        else
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COORDINATES, h, at.x, at.y, at.z);

        // SA normally seats occupants on their next process tick. A script can
        // lock controls immediately after moving a car. KeepAreaAroundPlayerClear
        // would then remove vehicles near the old seat during moving-list iteration.
        for (const auto& [ped, state] : m_Peds.m_State)
        {
            if (!IsPedValid(ped) || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, ped, h))
                continue;
            auto actor = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(ped);
            if (actor)
                reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::SetPedPositionInCar)(actor);
        }
    }

    void CWorld::SetWidescreen(bool enabled, uint64_t owner)
    {
        m_nWidescreenOwner = enabled ? owner : 0;
        m_bHudHidden = enabled;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_WIDESCREEN, int(enabled));
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, int(!enabled && !m_nHiddenHudOwner));
        UpdateRadar();
    }

    void CWorld::UpdateRadar()
    {
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR,
                                      int(!m_bHudHidden && !m_bRadarHidden && !m_bInteriorRadarHidden));
    }

    void CWorld::SampleWeaponUse()
    {
        using namespace sa::addr;
        // SA can select another slot during the same update that consumes
        // the detonator. Keep the actual discharge visible for one SCM tick.
        const bool ready = m_bDetonatorReady;
        m_bDetonatorReady = false;
        if (!m_Player.m_bSpawned)
            return;
        const auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(GetPed)(m_Player.m_nActor);
        if (!ped)
            return;
        const auto gun = ped + PedWeapons + DetonatorSlot * WeaponSize;
        if (*reinterpret_cast<const int*>(gun) != WeaponDetonator)
            return;
        const auto ammo = *reinterpret_cast<const u32*>(gun + WeaponTotalAmmo);
        const auto state = *reinterpret_cast<const u32*>(gun + WeaponState);
        m_bDetonatorReady = ped[PedActiveWeaponSlot] == DetonatorSlot && ammo > 0;
        if (ready && !ammo && (state == WeaponFiring || state == WeaponEmpty))
        {
            m_bDetonatorUsed = true;
            m_Scripts.m_Log << "WEAPON detonator discharged actor=" << m_Player.m_nActor << std::endl;
        }
    }

    int CWorld::CurrentWeaponType(int actor)
    {
        if (m_bDetonatorUsed && actor == m_Player.m_nActor)
            return sa::addr::WeaponDetonator;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, actor, sa::tScriptOutput{0});
        return m_ScriptEngine.GetResult();
    }

    void CWorld::BeginPadFrame()
    {
        if (m_bPadRead)
            m_bPadWasDown = m_bPadPressed;
        m_bPadRead = false;
        m_bPadPressed = m_bSkipPending && !m_bPadWasDown;
    }

    bool CWorld::AddExplosion(const CVector& position, int type)
    {
        // SLUS-21590 002E1140, jump table 004B4180. The two aircraft
        // effects have distinct blast radii. SA gives both a 25 m blast.
        if (type < 0 || type > 11)
            return false;
        if (type != 6 && type != 7 && type != 9 && type != 11)
        {
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_EXPLOSION, position.x, position.y, position.z, type);
            return true;
        }

        struct tExplosion
        {
            int type;
            CVector position;
            float radius, propagation;
            void *creator, *victim;
            float expiry, damage;
            uint8_t active, flags[3];
            float created;
            uint32_t detonateAt;
            float power;
            uint8_t rest[0x7C - 0x38];
        };
        static_assert(sizeof(tExplosion) == 0x7C && offsetof(tExplosion, active) == 0x28 &&
                      offsetof(tExplosion, detonateAt) == 0x30);
        auto* pool = reinterpret_cast<tExplosion*>(sa::addr::ExplosionArray);
        auto* end = pool + sa::addr::ExplosionCount;
        auto* blast = std::find_if(pool, end, [](const auto& e) { return !e.active; });
        if (blast == end)
            return false;

        // Ask SA to build the native sound, particles and queryable entry
        // with deferred damage. Dispatch that damage once, synchronously,
        // with the PS2 radius and power before returning to the next opcode.
        using Add = void(__cdecl*)(void*, void*, int, CVector, uint32_t, uint8_t, float, uint8_t);
        reinterpret_cast<Add>(sa::addr::AddExplosion)(nullptr, nullptr, type, position, 1, 1, -1.0f, 0);
        if (!blast->active || blast->type != type || !blast->detonateAt)
            return false;
        blast->detonateAt = 0;
        blast->expiry = float(*reinterpret_cast<const uint32_t*>(sa::addr::TimeInMilliseconds)) + 750.0f;
        blast->propagation = 0.5f;
        blast->radius = type == 6 ? 6.0f : type == 7 ? 12.0f : type == 9 ? 7.0f : 8.0f;
        blast->power = type == 6 ? 300.0f : type == 7 ? 500.0f : type == 9 ? 150.0f : 50.0f;
        using Trigger = void(__cdecl*)(const CVector&, float, float, void*, void*, bool, float);
        reinterpret_cast<Trigger>(sa::addr::TriggerExplosion)(position, blast->radius, blast->power, nullptr,
                                                              nullptr, type == 9 || type == 11, blast->damage);
        return true;
    }

    int CWorld::GetRemoteVehicle()
    {
        auto remote = *reinterpret_cast<void**>(sa::addr::RemoteVehicle);
        if (remote)
            for (const auto& [car, owner] : m_Vehicles.m_Cars.Entries())
                if (reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetVehicle)(car) == remote &&
                    IsVehicleValid(car))
                    return car;
        return -1;
    }

    CVector CWorld::GetPosition(int h, bool vehicle)
    {
        m_ScriptEngine.ExecuteCommand(vehicle ? sa::COMMAND_GET_CAR_COORDINATES : sa::COMMAND_GET_CHAR_COORDINATES,
                                      h, sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
        return {m_ScriptEngine.GetFloatResult(0), m_ScriptEngine.GetFloatResult(1),
                m_ScriptEngine.GetFloatResult(2)};
    }

    float CWorld::Ground(const CVector& p, const char* origin)
    {
        bool hit = false;
        u8* building = nullptr;
        float z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
            sa::addr::FindGroundZFor3DCoord)(p.x, p.y, p.z + .25f, &hit, &building);
        auto pedBase = *reinterpret_cast<u8**>(sa::addr::PlayerPed);
        m_Scripts.m_Log << "GROUND " << origin << " player=" << std::setprecision(8) << p.x << "," << p.y << ","
                        << p.z << " z=" << z
                        << " model=" << (building ? *reinterpret_cast<unsigned short*>(building + 0x22) : 0)
                        << " area=" << int(pedBase[0x2f]) << " collision=" << int(pedBase[0x1c] & 1) << "\n"
                        << std::setprecision(6) << std::flush;
        return hit ? z : p.z;
    }

    void CWorld::SkipCutscene()
    {
        if (!m_Player.m_bSpawned || (m_bHandedOff && !m_CutsceneMgr.m_bPlaying && !m_bHudHidden))
            return;
        if (m_Hud.m_Credits.IsActive())
            m_Hud.m_Credits.Stop();
        else if (m_CutsceneMgr.m_bPlaying)
            m_CutsceneMgr.SkipCutscene();
        else
        {
            m_bSkipPending = true;
            // Keep the voice alive until the script's audio wait sees the
            // pad edge. Resetting it here exits that loop before GET_PAD_STATE.
        }
    }
} // namespace stories

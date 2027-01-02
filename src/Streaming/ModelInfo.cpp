#include "Core/GameResources.h"
#include "Streaming/ModelInfo.h"
#include "Audio/Audio.h"
#include "Platform/SA/GameAudio.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/VehicleFeatures.h"
#include "Installer/VehicleColours.h"
#include "Platform/SA/Addresses.h"
#include "Entities/Weapon.h"
#include "Core/FileMgr.h"
namespace stories
{
    namespace
    {
        // CPickup and its CObject keep these SA effect IDs. The rendered
        // geometry comes from a separate, title-specific model binding.
        struct tPickupEffect
        {
            int native;
            int vcsSource;
            bool lcs;
        };
        const std::map<std::string, tPickupEffect> pickupEffects = {
            {"INFO", {1239, 465, true}},        {"HEALTH", {1240, 466, true}},    {"ADRENALINE", {1241, -1, true}},
            {"BODYARMOUR", {1242, 468, true}},  {"BRIBE", {1247, 474, true}},     {"KILLFRENZY", {1254, 482, false}},
            {"PICKUPSAVE", {1277, 507, false}}};
    } // namespace

    void CModelInfo::MountArchive(std::ostream& log)
    {
        m_pStore = std::make_unique<lcs::CModelStore>(CGameResources::Active());
        m_nMobilePhoneModel = m_pStore->GetObjectModel(m_pStore->FindModel("cellphone"));
        LoadWeapons();
        for (const auto& [name, effect] : pickupEffects)
        {
            if (!effect.lcs)
                continue;
            const int source = m_pStore->FindModel(name);
            m_PickupEffects.emplace(source, tPickupModel{effect.native, m_pStore->GetObjectModel(source)});
        }
        m_Models = m_pStore->VehicleModels();
        LoadLibertyPaint(log);
        const auto& profiles = CGameResources::Active().m_Handling;
        for (const auto& [source, model] : m_Models)
        {
            const auto& config = m_pStore->m_Configs.at(source);
            tVehicleData vehicle{};
            vehicle.name = config.name;
            vehicle.vehicleClass = config.vehicleClass;
            vehicle.frequency = config.frequency;
            vehicle.chassis = int(CElementStore::DecodeChassis(eStory::LCS, config.type));
            if (!m_VehicleSources.emplace(model, source).second)
                m_VehicleSources[model] = -1;
            vehicle.handling = profiles.at(config.handling);
            m_SourceVehicles.emplace(source, vehicle);
            m_Vehicles.try_emplace(model, vehicle);
        }
        std::ifstream models(ResourcePath("PED_MODELS"));
        std::string type, key;
        int slot;
        while (models >> type >> key >> slot)
        {
            Require(((slot >= 25 && slot < 265) ||
                     (slot >= CModelBindings::ExtendedStart && slot < CModelBindings::ReservedStart)) &&
                        m_TwoSidedPeds.insert(slot).second, "Invalid character slot");
            if (type == "ped")
                Require(m_Models.emplace(std::stoi(key), slot).second, "Duplicate character slot");
            else
                Require(type == "extra" && m_SpecialCharacters.emplace(key, slot).second,
                        "Invalid character name");
        }
        Require(models.eof() && m_SpecialCharacters.size() == 57 &&
                    m_Models.size() == m_pStore->VehicleModels().size() + 93,
                "Incomplete character bindings");
        CGameAudio::Open(*this, log);
    }
    const lcs::CModelStore& CModelInfo::Store() const
    {
        Require(bool(m_pStore), "No indexed model archive mounted");
        return *m_pStore;
    }

    void CModelInfo::LoadLibertyPaint(std::ostream& log)
    {
        using namespace sa::addr;
        std::map<u32, int> keys;
        std::ifstream vehicles(ResourcePath("VEHICLES"));
        for (std::string line; std::getline(vehicles, line);)
        {
            int source;
            if (std::istringstream(line) >> source)
                keys.emplace(install::ModelKey("lcm" + std::to_string(source)), source);
        }
        std::ifstream colours(ResourcePath("CARCOLS"));
        const auto palette = install::ReadCarColours(colours, keys, 256);
        int pairs = 0, unmapped = 0;
        for (const auto& [slot, rgb] : palette)
        {
            const auto it = m_Models.find(slot.first);
            if (it == m_Models.end() || it->second < CModelBindings::ExtendedStart)
                continue;
            auto* info = host::ModelInfo(it->second);
            if (!info)
                continue;
            const int primary = CarColour(rgb[0]);
            const int secondary = CarColour(rgb[1]);
            if (primary < 0 || secondary < 0)
            {
                ++unmapped;
                continue;
            }
            auto [saved, first] = m_OriginalPaint.try_emplace(it->second);
            if (first)
            {
                std::memcpy(saved->second.data(), info + VehicleModelColours, saved->second.size());
                std::memset(info + VehicleModelColours, 0, saved->second.size());
            }
            const auto index = info[VehicleModelColourCount]++;
            info[VehicleModelColours + index] = u8(primary);
            info[VehicleModelColours + 8 + index] = u8(secondary);
            ++pairs;
        }
        log << "LCS vehicle paint models=" << m_OriginalPaint.size() << " pairs=" << pairs
            << " unavailable=" << unmapped << "\n" << std::flush;
    }

    CModelInfo::~CModelInfo()
    {
        for (auto& [model, paint] : m_OriginalPaint)
            if (auto* info = host::ModelInfo(model))
                std::memcpy(info + sa::addr::VehicleModelColours, paint.data(), paint.size());
        CGameAudio::Close(*this);
        if (!m_Bindings.empty() && *reinterpret_cast<void**>(sa::addr::VehiclePool))
            for (auto& [index, binding] : m_Bindings)
            {
                auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(binding.handle);
                if (car)
                    binding.RestoreDynamics(car);
                if (binding.boat)
                    binding.boat->Restore(car);
                if (car && *reinterpret_cast<u8**>(car + sa::addr::VehicleHandling) == binding.applied)
                {
                    auto& mass = *reinterpret_cast<float*>(car + sa::addr::PhysicalMass);
                    auto& turn = *reinterpret_cast<float*>(car + sa::addr::PhysicalTurnMass);
                    if (mass == *reinterpret_cast<float*>(binding.applied + sa::addr::HandlingMass))
                        mass = binding.mass;
                    const auto appliedTurn = *reinterpret_cast<float*>(binding.applied + sa::addr::HandlingTurnMass);
                    if (turn == (binding.boat ? CBoat::TurnMass(appliedTurn) : appliedTurn))
                        turn = binding.turn;
                    *reinterpret_cast<u8**>(car + sa::addr::VehicleHandling) = binding.original;
                }
            }
        for (auto [slot, colour] : m_CustomColours)
            if (*slot == colour)
                *slot = 0;
    }

    int CModelInfo::VehicleSource(int handle, int native) const
    {
        if (auto source = m_Elements.Source({eElement::Vehicle, handle}, native))
            return *source;
        auto found = m_VehicleSources.find(native);
        return found == m_VehicleSources.end() ? -1 : found->second;
    }

    int CModelInfo::RecordWeapon(int actor, int type, int source)
    {
        using namespace sa::addr;
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        if (ped && type > 0)
            for (int slot = 0; slot < 13; ++slot)
                if (*reinterpret_cast<int*>(ped + PedWeapons + slot * WeaponSize) == type)
                {
                    const CElementStore::tInstance key{eElement::Weapon, actor, slot};
                    const bool changed = m_Elements.Source(key, type) != source;
                    m_Elements.Bind(key, source, type);
                    if (changed)
                    {
                        // SA initialises a new gun before the source element exists.
                        // A subsequent ammo grant must not refill a partial clip.
                        auto gun = ped + PedWeapons + slot * WeaponSize;
                        const auto it = m_SourceWeapons.find(source);
                        if (it != m_SourceWeapons.end() && it->second.fire == 1)
                            *reinterpret_cast<int*>(gun + WeaponClip) = std::min(
                                it->second.clip, *reinterpret_cast<const int*>(gun + WeaponTotalAmmo));
                        const int visual = WeaponVisual(source);
                        if (visual >= CModelBindings::ExtendedStart)
                            reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(visual, 0);
                    }
                    return slot;
                }
        return -1;
    }

    int CModelInfo::WeaponSource(int actor, int type, int slot) const
    {
        if (type == 0)
            return 0;
        if (slot < 0)
        {
            for (int i = 0; i < 13; ++i)
                if (auto id = m_Elements.Source({eElement::Weapon, actor, i}, type))
                    return *id;
        }
        else if (auto id = m_Elements.Source({eElement::Weapon, actor, slot}, type))
            return *id;
        const bool vcs = m_Elements.Game() == eStory::VCS;
        // A stock Micro Uzi grant has no Stories element. Only an explicit
        // script, pickup or save binding can identify the silenced Ingram.
        if (type == 28)
            return vcs ? CWeapon::ToScript(type) : CWeapon::ToLiberty(type);
        int result = -1;
        for (int i = 1; i < (vcs ? 40 : 37); ++i)
        {
            if ((vcs ? CWeapon::ToNative(i) : CWeapon::FromLiberty(i)) != type)
                continue;
            if (result == -1)
            {
                result = i;
                continue;
            }
            // An ordinary SA pickup supplies only the primary weapon. The
            // grenade rows share that model and all its handling data. LCS
            // also names a detonator on the alternate row. Explicit element
            // bindings above always win, including when restoring a save.
            const auto a = m_SourceWeapons.find(result), b = m_SourceWeapons.find(i);
            if (a == m_SourceWeapons.end() || b == m_SourceWeapons.end())
                return -1;
            auto first = a->second, next = b->second;
            if (first.secondModel >= 0 && next.secondModel >= 0)
                return -1;
            if (first.secondModel >= 0)
                result = i;
            first.secondModel = next.secondModel = -1;
            if (first.model < 0 || first != next)
                return -1; // Different profiles sharing an SA action, e.g. M4 and M249.
        }
        return result;
    }

    void CModelInfo::LoadWeapons()
    {
        const auto& manifest = CGameResources::Active().m_Manifest;
        const bool vcs = manifest.m_Story == eStory::VCS;
        const auto* path = manifest.Find("WEAPONS");
        if (!path && !vcs)
            return; // Earlier LCS manifests do not declare the table.
        std::ifstream input(manifest.Get("WEAPONS").absolute);
        int id;
        for (std::string line; std::getline(input, line);)
        {
            std::istringstream row(line);
            tWeaponData w{};
            Require((row >> id >> w.fire >> w.range >> w.interval >> w.reload >> w.clip >> w.damage >> w.model) &&
                        (vcs || (row >> w.secondModel)) && (row >> w.slot) && (vcs || (row >> w.flags)) &&
                        (row >> std::ws).eof() && id == int(m_SourceWeapons.size()) &&
                        w.range > 0 && w.range < 1000 && w.interval > 0 && w.interval <= 60000 &&
                        w.reload > 0 && w.reload <= 60000 && unsigned(w.clip) <= 65535 &&
                        unsigned(w.damage) <= 65535, "invalid Stories weapon.dat entry");
            m_SourceWeapons.emplace(id, w);
        }
        Require(input.eof() && m_SourceWeapons.size() == (vcs ? 40 : 37), "incomplete weapon definitions");
        if (const auto* extra = vcs ? manifest.Find("WEAPON_FIELDS") : nullptr)
        {
            std::ifstream fields(extra->absolute);
            for (auto& [index, w] : m_SourceWeapons)
            {
                int model, secondary, flags;
                Require((fields >> id >> model >> secondary >> flags) && id == index, "invalid VCS weapon fields");
                // A replacement weapon.dat can assign a different primary model.
                if (w.model == model)
                {
                    w.secondModel = secondary;
                    w.flags = flags;
                }
            }
            Require((fields >> std::ws).eof(), "extra VCS weapon fields");
        }

        // CPickups reads the action from the streamed CWeaponModelInfo. Only
        // initialize title-owned clumps. SA's own weapon table stays intact.
        std::map<int, int> actions;
        for (const auto& [source, w] : m_SourceWeapons)
        {
            const int model = WeaponVisual(source);
            const int type = vcs ? CWeapon::ToNative(source) : CWeapon::FromLiberty(source);
            if (model < CModelBindings::ExtendedStart || type <= 0)
                continue;
            const auto [it, added] = actions.try_emplace(model, type);
            Require(added || it->second == type, "Ambiguous Stories weapon action");
            const auto info = host::ModelInfo(model);
            const auto stock = host::ModelInfo(346);
            Require(info && stock && info != stock && *reinterpret_cast<void**>(info) == *reinterpret_cast<void**>(stock),
                    "Invalid Stories weapon model class");
            *reinterpret_cast<int*>(info + sa::addr::WeaponModelType) = type;
            m_PickupEffects.try_emplace(w.model, tPickupModel{model, -1});
        }
    }

    void CModelInfo::LoadConfig(std::ostream& log)
    {
        std::ifstream vehicles(ResourcePath("VEHICLES"));
        auto records = CGameResources::Active().m_Handling;
        int id;
        tVehicleData v{};
        while (vehicles >> id)
        {
            Require((vehicles >> v.name >> v.chassis >> v.front >> v.rear >> v.wheel >> v.frequency >>
                     v.vehicleClass) &&
                        records.contains(id) && v.name.size() <= 8 && v.chassis >= 0 && v.chassis <= 9 &&
                        v.front >= 0 && v.rear >= 0 && v.frequency >= 0 && v.frequency <= 255,
                    "invalid VCS vehicles.tsv entry");
            v.handling = records.extract(id).mapped();
            const int model = GetModelId(id);
            m_VehicleSources.emplace(model, id);
            m_SourceVehicles.emplace(id, v);
            if (model >= 0)
                Require(model >= 400 && m_Vehicles.emplace(model, v).second,
                        "bad VCS vehicle slot");
        }
        Require(vehicles.eof() && records.empty() && m_Vehicles.size() == 111, "incomplete VCS vehicle bindings");
        LoadWeapons();
        unsigned hitscan = 0;
        for (const auto& [id, w] : m_SourceWeapons)
            if (w.fire == 1)
            {
                Require(CWeapon::ToNative(id) > 0 && WeaponVisual(id) >= CModelBindings::ExtendedStart,
                        "unbound VCS hitscan weapon");
                ++hitscan;
            }
        CGameAudio::Open(*this, log);
        log << "CONFIG PS2 vehicles=" << m_Vehicles.size() << " weaponTypes=" << hitscan
            << " sourceWeapons=" << m_SourceWeapons.size() << "\n";
    }

    int CModelInfo::WeaponVisual(int source) const
    {
        const auto data = m_SourceWeapons.find(source);
        if (data == m_SourceWeapons.end() || data->second.model < 0)
            return -1;
        if (!m_pStore)
            return GetModelId(data->second.model);
        const auto& weapons = CGameResources::Active().m_Bindings.m_WeaponModels;
        const auto found = weapons.find(data->second.model);
        return found == weapons.end() ? -1 : found->second;
    }

    void CModelInfo::RefreshWeapon(int actor, int source) const
    {
        using namespace sa::addr;
        const int visual = WeaponVisual(source);
        if (visual < CModelBindings::ExtendedStart)
            return;
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        if (!ped || ped[PedActiveWeaponSlot] >= 13)
            return;
        const int active = *reinterpret_cast<int*>(ped + PedWeapons + ped[PedActiveWeaponSlot] * WeaponSize);
        const int current = *reinterpret_cast<int*>(ped + PedWeaponModel);
        // Respect holstering and deferred weapon changes. SA owns the attached
        // clump and its reference. Never replace the shared CWeaponInfo model.
        if (active != (m_pStore ? CWeapon::FromLiberty(source) : CWeapon::ToNative(source)) ||
            current < 0 || current == visual)
            return;
        const auto info = host::ModelInfo(visual);
        if (!info || !*reinterpret_cast<void**>(info + ModelRwObject))
        {
            reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(visual, 0);
            return;
        }
        reinterpret_cast<void(__thiscall*)(void*, int)>(AddWeaponModel)(ped, visual);
    }

    void CModelInfo::UpdateVehicles(CAERadioTrackManager* radio)
    {
        // Parked cars and restored vehicles can bypass CREATE_CAR. Track the
        // generation of each pool slot without keeping entity pointers alive.
        using namespace sa::addr;
        auto pool = *reinterpret_cast<u8**>(VehiclePool);
        if (!pool || m_Vehicles.empty())
            return;
        auto flags = *reinterpret_cast<const u8**>(pool + PoolFlags);
        const auto count = *reinterpret_cast<const unsigned*>(pool + PoolCapacity);
        if (!flags || count > 65535)
            return;
        m_PoolFlags.resize(count, 0x80);
        for (unsigned i = 0; i < count; ++i)
        {
            const auto flag = flags[i];
            if (std::exchange(m_PoolFlags[i], flag) == flag)
                continue;
            const int handle = int(i << 8) | flag;
            if (radio && i < radio->m_Receivers.size() && radio->m_Receivers[i].handle != handle)
                radio->m_Receivers[i] = {};
            const auto binding = m_Bindings.find(i);
            if (binding != m_Bindings.end() && binding->second.handle != handle)
                m_Bindings.erase(binding);
            if (!(flag & 0x80))
                ApplyHandling(handle);
        }
        for (auto& [slot, binding] : m_Bindings)
        {
            if (!radio && !binding.boat)
                continue;
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(binding.handle);
            if (car && radio)
                radio->ObserveVehicle(*this, binding.handle, car);
            if (car && binding.boat && *reinterpret_cast<u8**>(car + VehicleHandling) == binding.applied)
                binding.boat->ProcessControl(car);
        }
    }

    namespace
    {
        using namespace sa::addr;
        constexpr unsigned PhysicalFields[] = {VehicleHandlingFlags, PhysicalAirResistance, PhysicalBuoyancy,
                                               PhysicalCentre, PhysicalCentre + 4, PhysicalCentre + 8};
    }

    void CModelInfo::tHandlingBinding::RestoreDynamics(u8* vehicle)
    {
        if (specialOffset)
        {
            auto& ptr = *reinterpret_cast<void**>(vehicle + specialOffset);
            if (ptr == special.data())
                ptr = originalSpecial;
            specialOffset = 0;
        }
        for (unsigned i = 0; i < count; ++i)
        {
            auto* field = vehicle + PhysicalFields[i];
            if (!memcmp(field, &installed[i], 4))
                memcpy(field, &previous[i], 4);
        }
        count = 0;
    }

    void CModelInfo::tHandlingBinding::BindDynamics(u8* vehicle, const tHandlingData& h, bool water,
                                                    int type, int subtype)
    {
        using namespace sa::addr;
        if (!h.hasDynamics)
            return;
        // CBoat separately owns buoyancy and the centre, including JetSki rider lean.
        count = water ? 1 : 6;
        const float drag = h.drag <= .01f ? h.drag : h.drag / 2000.f;
        installed = {h.handlingFlags, std::bit_cast<u32>(drag), std::bit_cast<u32>(h.mass * .8f / h.submerged),
                     std::bit_cast<u32>(h.centre[0]), std::bit_cast<u32>(h.centre[1]), std::bit_cast<u32>(h.centre[2])};
        for (unsigned i = 0; i < count; ++i)
        {
            auto* field = vehicle + PhysicalFields[i];
            memcpy(&previous[i], field, 4);
            memcpy(field, &installed[i], 4);
        }
        if (h.bike && subtype == 2)
            specialOffset = QuadHandling;
        else if (h.bike && (type == 9 || type == 10))
            specialOffset = BikeHandling;
        else if (h.flight && (subtype == 3 || subtype == 4))
            specialOffset = FlyingHandling;
        if (!specialOffset)
            return;
        auto& ptr = *reinterpret_cast<void**>(vehicle + specialOffset);
        if (!ptr)
        {
            specialOffset = 0;
            return;
        }
        originalSpecial = ptr;
        if (specialOffset == BikeHandling || specialOffset == QuadHandling)
        {
            memcpy(special.data(), ptr, 4);
            memcpy(special.data() + 1, h.bike->data(), 15 * sizeof(float));
        }
        else
        {
            // SA inserts gear-up, gear-down and wind multipliers before move resistance.
            memcpy(special.data(), ptr, sizeof(special));
            memcpy(special.data() + 1, h.flight->data(), 11 * sizeof(float));
            memcpy(special.data() + 15, h.flight->data() + 11, 7 * sizeof(float));
        }
        ptr = special.data();
    }

    void CModelInfo::ApplyHandling(int handle, int source)
    {
        using namespace sa::addr;
        auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car)
            return;
        const int model = *reinterpret_cast<const uint16_t*>(car + EntityModelOffset);
        auto it = m_Vehicles.find(model);
        if (it == m_Vehicles.end())
            return;
        if (source < 0)
            source = VehicleSource(handle, model);
        if (source < 0 || !m_SourceVehicles.contains(source) || GetModelId(source) != model)
            return;
        const auto previous = m_Elements.Source({eElement::Vehicle, handle}, model);
        m_Elements.Bind({eElement::Vehicle, handle}, source, model);
        const int type = *reinterpret_cast<const int*>(car + VehicleType);
        auto existing = m_Bindings.find(handle >> 8);
        if (previous == source && existing != m_Bindings.end() && existing->second.handle == handle &&
            existing->second.applied == *reinterpret_cast<u8**>(car + VehicleHandling))
            return;
        const auto& vehicle = m_SourceVehicles.at(source);
        const int chassis = vehicle.chassis;
        // A CHeli inherits the automobile class. Its subtype identifies the
        // rotorcraft even when the donor's base type is still automobile.
        const int subtype = *reinterpret_cast<const int*>(car + VehicleSubType);
        const bool aircraft = (chassis == 4 && subtype == 3) || (chassis == 5 && subtype == 4) ||
                              (vehicle.handling.flight && (subtype == 3 || subtype == 4));
        const auto kind = static_cast<eChassis>(chassis);
        const bool water = vehicle.handling.boat && CBoat::Supports(kind) && CBoat::CanBind(car);
        // CQuadBike retains CAutomobile's base type and CBmx retains CBike's.
        if (!(water || aircraft || (kind == eChassis::Car && type == 0) ||
              (kind == eChassis::Train && type == 6) || (kind == eChassis::Ferry && type == 5) ||
              (kind == eChassis::Bike && type == 9) || (kind == eChassis::BMX && subtype == 10) ||
              (kind == eChassis::Quad && subtype == 2)))
            return;
        auto& original = *reinterpret_cast<u8**>(car + VehicleHandling);
        if (!original)
            return;
        const auto& h = vehicle.handling;
        sa::CVehicleFeatures::SetSourceFlags(uint16_t(model), h.useSourceFlags);
        // Keep SA's animation group and chassis identity in a private transmission copy.
        const bool first = m_Handling.empty();
        auto& storage = m_Handling[{model, source}];
        if (storage.empty())
        {
            storage.resize(HandlingSize / 4);
            auto data = reinterpret_cast<u8*>(storage.data());
            memcpy(data, original, HandlingSize);
            auto write = [data](unsigned offset, float value) { memcpy(data + offset, &value, 4); };
            write(HandlingMass, h.mass);
            write(HandlingInverseMass, 1.f / h.mass);
            write(HandlingTurnMass, h.turn);
            if (h.hasDynamics)
            {
                write(HandlingDrag, h.drag);
                memcpy(data + HandlingCentre, h.centre.data(), sizeof(h.centre));
                data[HandlingSubmerged] = u8(h.submerged);
                write(HandlingBuoyancy, h.mass * .8f / h.submerged);
                memcpy(data + HandlingSuspension, h.suspension.data(), sizeof(h.suspension));
                data[HandlingAbs] = u8(h.abs);
                write(HandlingSeat, h.seat);
                // SA owns chassis type and seat layout. CTaskComplexEnterCar
                // selects the car shuffle animation for a right-side entry
                // without TANDEM_SEATS, but tandem groups have no such clip.
                constexpr u32 chassisAndSeats = 0x0f000000u | 0x200u;
                auto& flags = *reinterpret_cast<u32*>(data + HandlingModelFlags);
                flags = (flags & chassisAndSeats) | (h.modelFlags & ~chassisAndSeats);
                memcpy(data + HandlingFlags, &h.handlingFlags, 4);
                memcpy(data + HandlingGearFlags, &h.handlingFlags, 4);
                memcpy(data + HandlingMonetaryValue, &h.value, 4);
                data[HandlingLights] = u8(h.front);
                data[HandlingLights + 1] = u8(h.rear);
            }
            if (water)
                CBoat::WriteHandling(data, *h.boat);
            write(HandlingTraction, h.traction);
            write(HandlingAcceleration, h.acceleration);
            write(HandlingInertia, h.inertia);
            write(HandlingMaxSpeed, h.maxSpeed);
            write(HandlingFlatSpeed, h.flatSpeed);
            write(HandlingReverse, h.reverse);
            write(HandlingBrake, h.brake);
            write(HandlingBrakeBias, h.brakeBias);
            write(HandlingSteer, h.steer);
            write(HandlingLoss, h.loss);
            write(HandlingBias, h.bias);
            write(HandlingCollision, h.collision);
            data[HandlingDriveType] = u8(h.drive);
            data[HandlingEngineType] = u8(h.engine);
            data[HandlingGears] = u8(h.gears);
            // Six tTransmissionGear records, each max/upshift/downshift.
            if (h.useCompiledGears)
                memcpy(data + HandlingTransmission, h.ratios.data(), sizeof(h.ratios));
            else
                reinterpret_cast<void(__thiscall*)(void*)>(InitGearRatios)(data + HandlingTransmission);
        }
        auto applied = reinterpret_cast<u8*>(storage.data());
        if (original == applied)
            return;
        // One live reference per SA pool slot, even after handle recycling.
        auto& binding = m_Bindings[handle >> 8];
        if (binding.handle == handle)
        {
            binding.RestoreDynamics(car);
            if (binding.boat)
                binding.boat->Restore(car);
        }
        if (binding.handle != handle || original != binding.applied)
            binding = {handle, original, applied, *reinterpret_cast<float*>(car + PhysicalMass),
                       *reinterpret_cast<float*>(car + PhysicalTurnMass)};
        // Extended models do not inherit a carcols entry from their former SA name.
        // Set the initial paint once, before script colour commands or garage restores.
        if (!m_pStore && model >= CModelBindings::ExtendedStart && previous != source)
        {
            const auto paint = m_CarColours.find({model, 0});
            if (paint != m_CarColours.end())
            {
                const auto primary = CarColour(paint->second[0]);
                const auto secondary = CarColour(paint->second[1]);
                if (primary >= 0 && secondary >= 0)
                {
                    car[VehiclePaint] = u8(primary);
                    car[VehiclePaint + 1] = u8(secondary);
                }
            }
        }
        binding.applied = applied;
        binding.BindDynamics(car, h, water, type, subtype);
        binding.boat.reset();
        if (water)
        {
            binding.boat = std::make_unique<CBoat>(kind, *h.boat);
            binding.boat->Bind(car);
        }
        original = applied;
        // A moving donor or restored vehicle may have more forward gears.
        car[VehicleCurrentGear] = std::min(car[VehicleCurrentGear], u8(h.gears));
        *reinterpret_cast<float*>(car + PhysicalMass) = h.mass;
        *reinterpret_cast<float*>(car + PhysicalTurnMass) = water ? CBoat::TurnMass(h.turn) : h.turn;
        // Constructors calculate the springs and road height before our per-source
        // handling is installed. Rebuild only for private models with real axles.
        if (model >= CModelBindings::ExtendedStart && h.hasDynamics && h.suspension[0] > 0.f &&
            h.suspension[3] > h.suspension[4] && (subtype == 0 || subtype == 2 || subtype == 9 || subtype == 10))
        {
            const auto setup = subtype == 9 || subtype == 10 ? BikeSuspensionLines : AutomobileSuspensionLines;
            reinterpret_cast<void(__thiscall*)(void*)>(setup)(car);
        }
        if (first || (h.hasDynamics && (water || binding.specialOffset)))
            host::LogLine("DYNAMICS title=%s source=%d model=%d extended=%d gears=%d boat=%d special=%x "
                          "drag=%g centreZ=%g suspension=%g", m_pStore ? "LCS" : "VCS", source, model, h.hasDynamics,
                          h.useCompiledGears, water, binding.specialOffset, double(h.drag), double(h.centre[2]),
                          double(h.suspension[0]));
        if (first)
        {
            const auto live = *reinterpret_cast<u8**>(car + VehicleHandling);
            host::LogLine("HANDLING applied title=%s source=%d model=%d name=%s mass=%.4f acceleration=%.8f "
                          "gears=%u speed=%.6f",
                          m_pStore ? "LCS" : "VCS", source, model, vehicle.name.c_str(),
                          *reinterpret_cast<float*>(live + HandlingMass),
                          *reinterpret_cast<float*>(live + HandlingAcceleration), unsigned(live[HandlingGears]),
                          *reinterpret_cast<float*>(live + HandlingMaxSpeed));
        }
    }

    int CModelInfo::CarColour(u32 rgb)
    {
        // The limit adjuster relocates the table. Verify the render and garage references agree.
        auto table = *reinterpret_cast<u32**>(sa::addr::CarColoursOperand);
        if (!table || table != *reinterpret_cast<u32**>(sa::addr::GarageColoursOperand))
            return -1;
        int available = -1;
        const int count = uintptr_t(table) == sa::addr::DefaultCarColours ? 128 :
                          GetModuleHandleA("SALF.asi") ? 256 : 255;
        const u32 rgba = rgb | 0xff000000;
        for (int i = 0; i < count; ++i)
        {
            if (table[i] == rgba)
                return i;
            if (!table[i] && available < 0)
                available = i;
        }
        if (available >= 0)
        {
            table[available] = rgba;
            m_CustomColours.emplace(&table[available], rgba);
        }
        return available;
    }

    int CModelInfo::FindModel(const std::string& name) const
    {
        const u32 key = install::ModelKey(name);
        auto it = m_Keys.find(key);
        return it == m_Keys.end() ? -1 : it->second;
    }

    void CModelInfo::Initialise(scm::CTheScripts& r)
    {
        std::ifstream f(ResourcePath("MODEL_TABLE"));
        int src, dst;
        std::string kind;
        while (f >> src >> dst >> kind)
        {
            Require(src >= 0 && src < 370 && dst > 0 &&
                        (dst <= 611 || ((kind == "vehicle" || kind == "ped" || kind == "weapon") &&
                                        dst >= CModelBindings::ExtendedStart &&
                                        dst < CModelBindings::ReservedStart && host::SupportsExtendedModels())) &&
                        m_Models.emplace(src, dst).second,
                    "bad model binding");
            if (kind == "ped")
                m_PedModels.insert(dst);
        }
        Require(m_Models.size() >= 306, "incomplete model table");
        std::ifstream names(ResourcePath("MODEL_KEYS"));
        u32 key;
        while (names >> key >> src)
            Require(src >= 0 && src < 370 && m_Keys.emplace(key, src).second, "invalid VCS model key");
        Require(names.eof() && m_Keys.size() == 312, "incomplete VCS model key table");
        m_nMobilePhoneModel = GetModelId(FindModel("cellphone"));
        std::ifstream colours(ResourcePath("SCRIPT_COL"));
        std::string record;
        while (std::getline(colours, record))
        {
            std::istringstream row(record);
            std::array<u32, 4> rgb{};
            int set;
            Require(bool(row >> src >> set >> rgb[0] >> rgb[1]), "bad script colour table");
            row >> rgb[2] >> rgb[3];
            if (m_Models.contains(src))
                m_Colours[{m_Models.at(src), set}] = rgb;
        }
        std::ifstream cars(ResourcePath("CARCOLS"));
        for (const auto& [slot, rgb] : install::ReadCarColours(cars, m_Keys))
            if (m_Models.contains(slot.first))
                m_CarColours[{m_Models.at(slot.first), slot.second}] = rgb;
        std::ifstream objectsFile(ResourcePath("OBJECTS"));
        std::map<std::string, int> objectsByName;
        std::string line;
        while (std::getline(objectsFile, line))
        {
            std::istringstream row(line);
            if (!(row >> kind >> dst))
                continue;
            objectsByName.emplace(kind, dst);
            if (row >> src && src > 0)
                m_Models.emplace(src, dst);
        }
        // Dedicated script assets take priority over canonical map slots.
        for (const auto& [source, model] : CGameResources::Active().m_Bindings.m_Models)
            if (source >= 370 && source < 7941)
                m_Models.try_emplace(source, model);
        auto& im = r.m_VM.m_Image;
        for (u32 i = 1; i < im.GetModelCount(); ++i)
        {
            const auto& name = im.GetModelName(-int(i));
            const auto effect = pickupEffects.find(name);
            if (effect != pickupEffects.end() && effect->second.vcsSource >= 0)
            {
                const int source = effect->second.vcsSource;
                const tPickupModel model{effect->second.native, GetModelId(source)};
                m_PickupEffects.emplace(source, model);
                m_PickupEffects.emplace(-int(i), model);
                // Older generated packages only have some numeric models.
                m_Models.emplace(-int(i), model.visual >= 0 ? model.visual : model.native);
            }
            else if (objectsByName.contains(name))
                m_Models.emplace(-int(i), objectsByName.at(name));
            if (!_stricmp(name.c_str(), "PICKUPSAVE"))
                m_nSaveModel = -int(i);
        }
        LoadConfig(r.m_Log);
        r.m_Log << "MODELS bound=" << m_Models.size() << "\n" << std::flush;
    }

    int CModelInfo::GetPickupModel(int source) const
    {
        const auto effect = m_PickupEffects.find(source);
        if (effect != m_PickupEffects.end())
            return effect->second.native;
        return m_pStore ? m_pStore->GetObjectModel(source) : GetModelId(source);
    }

    int CModelInfo::GetPickupVisual(int source, int native) const
    {
        const auto effect = m_PickupEffects.find(source);
        return effect != m_PickupEffects.end() && effect->second.native == native ? effect->second.visual : -1;
    }

    bool CModelInfo::IsStoryPed(int model) const
    {
        return m_PedModels.contains(model) || m_TwoSidedPeds.contains(model);
    }

    int CModelInfo::GetModelId(int vcs) const
    {
        auto it = m_Models.find(vcs);
        return it == m_Models.end() ? -1 : it->second;
    }
} // namespace stories

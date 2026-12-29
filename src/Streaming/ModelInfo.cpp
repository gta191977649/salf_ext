#include "Streaming/ModelInfo.h"
#include "Platform/SA/GameAudio.h"
#include "Installer/VehicleColours.h"
#include "Platform/SA/Addresses.h"
#include "Entities/Weapon.h"
#include "Core/FileMgr.h"
namespace stories
{
    void CModelInfo::MountArchive(const fs::path& root)
    {
        m_pStore = std::make_unique<lcs::CModelStore>(root);
        m_Models = m_pStore->VehicleModels();
        std::ifstream models(root / "data/pedmodels.tsv");
        std::string type, key;
        int slot;
        while (models >> type >> key >> slot)
        {
            Require(slot >= 25 && slot < 265, "Invalid character slot");
            m_TwoSidedPeds.insert(slot);
            if (type == "ped")
                Require(m_Models.emplace(std::stoi(key), slot).second, "Duplicate character slot");
            else
                Require(type == "extra" && m_SpecialCharacters.emplace(key, slot).second,
                        "Invalid character name");
        }
        Require(models.eof() && m_SpecialCharacters.size() == 57 &&
                    m_Models.size() == m_pStore->VehicleModels().size() + 93,
                "Incomplete character bindings");
    }
    const lcs::CModelStore& CModelInfo::Store() const
    {
        Require(bool(m_pStore), "No indexed model archive mounted");
        return *m_pStore;
    }

    CModelInfo::~CModelInfo()
    {
        CGameAudio::Close(*this);
        for (auto [p, change] : m_WeaponChanges)
        {
            u32 value;
            memcpy(&value, p, 4);
            if (value == change.second)
                memcpy(p, &change.first, 4);
        }
        if (!m_Bindings.empty() && *reinterpret_cast<void**>(sa::addr::VehiclePool))
            for (auto [index, binding] : m_Bindings)
            {
                auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(binding.handle);
                if (car && *reinterpret_cast<u8**>(car + sa::addr::VehicleHandling) == binding.applied)
                {
                    auto& mass = *reinterpret_cast<float*>(car + sa::addr::PhysicalMass);
                    auto& turn = *reinterpret_cast<float*>(car + sa::addr::PhysicalTurnMass);
                    if (mass == *reinterpret_cast<float*>(binding.applied + sa::addr::HandlingMass))
                        mass = binding.mass;
                    if (turn == *reinterpret_cast<float*>(binding.applied + sa::addr::HandlingTurnMass))
                        turn = binding.turn;
                    *reinterpret_cast<u8**>(car + sa::addr::VehicleHandling) = binding.original;
                }
            }
        for (auto [slot, colour] : m_CustomColours)
            if (*slot == colour)
                *slot = 0;
    }

    void CModelInfo::LoadConfig(std::ostream& log)
    {
        const auto base = fs::path(rootDir) / "data/vcs";
        std::ifstream weapons(base / "weapon.dat"), handling(base / "handling.cfg"),
            vehicles(base / "vehicles.ide");
        if (!weapons && !handling && !vehicles)
        {
            log << "CONFIG legacy installation, insert the PS2 disc to extract vehicle and weapon data\n";
            return;
        }
        std::map<int, tHandlingData> records;
        tHandlingData h{};
        int id;
        while (handling >> id)
        {
            Require((handling >> h.mass >> h.turn >> h.acceleration >> h.inertia >> h.maxSpeed >> h.flatSpeed >>
                     h.reverse >> h.brake >> h.brakeBias >> h.steer >> h.loss >> h.bias >> h.traction >>
                     h.collision >> h.drive >> h.engine >> h.gears) &&
                        id >= 170 && id <= 280 && h.mass >= 1 && h.mass <= 100000 && h.turn > 0 &&
                        h.acceleration > 0 && h.acceleration < 1 && h.maxSpeed > 0 && h.maxSpeed < 10 &&
                        h.brake > 0 && h.brake < 1 && h.gears > 0 && h.gears <= 5 &&
                        (h.drive == 'F' || h.drive == 'R' || h.drive == '4') &&
                        (h.engine == 'P' || h.engine == 'D' || h.engine == 'E'),
                    "invalid VCS handling record");
            for (float& ratio : h.ratios)
                Require((handling >> ratio) && std::abs(ratio) < 10, "invalid VCS gear speed");
            Require(records.emplace(id, h).second, "duplicate VCS handling record");
        }
        Require(handling.eof() && records.size() == 111, "incomplete VCS handling.cfg");
        tVehicleData v{};
        while (vehicles >> id)
        {
            Require((vehicles >> v.name >> v.chassis >> v.front >> v.rear >> v.wheel >> v.frequency >>
                     v.vehicleClass) &&
                        records.contains(id) && v.name.size() <= 8 && v.chassis >= 0 && v.chassis <= 9 &&
                        v.front >= 0 && v.rear >= 0 && v.frequency >= 0 && v.frequency <= 255,
                    "invalid VCS vehicles.ide entry");
            v.handling = records.extract(id).mapped();
            const int model = GetModelId(id);
            if (model >= 0)
                Require(model >= 400 && model <= 611 && m_Vehicles.emplace(model, v).second,
                        "bad VCS vehicle slot");
        }
        Require(vehicles.eof() && records.empty() && m_Vehicles.size() == 111, "incomplete VCS vehicle bindings");
        tWeaponData w{};
        for (int i = 0; i < 40; ++i)
        {
            Require((weapons >> id >> w.fire >> w.range >> w.interval >> w.reload >> w.clip >> w.damage >>
                     w.model >> w.slot) &&
                        id == i && w.range > 0 && w.range < 1000 && w.interval > 0 && w.interval <= 60000 &&
                        w.reload > 0 && w.reload <= 60000 && unsigned(w.clip) <= 65535 &&
                        unsigned(w.damage) <= 65535,
                    "invalid VCS weapon.dat entry");
            const int type = CWeapon::ToNative(id);
            // Only one-to-one hitscan bindings. SA applies damage per pellet and
            // some heavy weapons share an action with a different VCS gun.
            if (w.fire == 1 && type >= 0 && w.slot != 4 && GetModelId(w.model) >= 0)
                m_Weapons.try_emplace(type, w);
        }
        auto set = [&](u8* address, u32 value)
        {
            auto& change = m_WeaponChanges[address];
            memcpy(&change.first, address, 4);
            change.second = value;
            memcpy(address, &value, 4);
        };
        using GetInfo = u8*(__cdecl*)(int, int);
        for (const auto& [type, weapon] : m_Weapons)
            for (int skill : {0, 1, 2, 3})
            {
                if (skill != 1 && (type < 22 || type > 32))
                    continue;
                auto info = reinterpret_cast<GetInfo>(sa::addr::GetWeaponInfo)(type, skill);
                if (!info || m_WeaponChanges.contains(info + sa::addr::WeaponRange) ||
                    *reinterpret_cast<const int*>(info + sa::addr::WeaponModel) != GetModelId(weapon.model))
                    continue;
                set(info + sa::addr::WeaponTargetRange, std::bit_cast<u32>(weapon.range));
                set(info + sa::addr::WeaponRange, std::bit_cast<u32>(weapon.range));
                set(info + sa::addr::WeaponClipDamage, u32(weapon.clip) | (u32(weapon.damage) << 16));
            }
        CGameAudio::Open(*this, log);
        log << "CONFIG PS2 vehicles=" << m_Vehicles.size() << " weaponTypes=" << m_Weapons.size()
            << " weaponProfiles=" << m_WeaponChanges.size() / 3 << "\n";
    }

    void CModelInfo::UpdateVehicles()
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
            if (flag & 0x80)
                m_Bindings.erase(i);
            else
                ApplyHandling(int(i << 8) | flag);
        }
    }

    void CModelInfo::ApplyHandling(int handle)
    {
        using namespace sa::addr;
        auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car)
            return;
        const int model = *reinterpret_cast<const uint16_t*>(car + EntityModelOffset);
        auto it = m_Vehicles.find(model);
        if (it == m_Vehicles.end())
            return;
        const int type = *reinterpret_cast<const int*>(car + VehicleType);
        const int chassis = it->second.chassis;
        // A CHeli inherits the automobile class. Its subtype identifies the
        // rotorcraft even when the donor's base type is still automobile.
        const bool helicopter = chassis == 4 && *reinterpret_cast<const int*>(car + VehicleSubType) == 3;
        if (!(helicopter || (chassis == 0 && type == 0) || (chassis == 6 && type == 9) ||
              (chassis == 8 && type == 10) || (chassis == 9 && type == 2)))
            return;
        auto& original = *reinterpret_cast<u8**>(car + VehicleHandling);
        if (!original)
            return;
        const auto& h = it->second.handling;
        // SA shares donors across models. Keep its suspension, flags and
        // animation group, and never rewrite another model's transmission.
        auto& storage = m_Handling[model];
        if (storage.empty())
        {
            storage.resize(HandlingSize / 4);
            auto data = reinterpret_cast<u8*>(storage.data());
            memcpy(data, original, HandlingSize);
            auto write = [data](unsigned offset, float value) { memcpy(data + offset, &value, 4); };
            write(HandlingMass, h.mass);
            write(HandlingInverseMass, 1.f / h.mass);
            write(HandlingTurnMass, h.turn);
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
            memcpy(data + HandlingTransmission, h.ratios.data(), sizeof(h.ratios));
        }
        auto applied = reinterpret_cast<u8*>(storage.data());
        if (original == applied)
            return;
        // One live reference per SA pool slot, even after handle recycling.
        m_Bindings[handle >> 8] = {handle, original, applied, *reinterpret_cast<float*>(car + PhysicalMass),
                                   *reinterpret_cast<float*>(car + PhysicalTurnMass)};
        original = applied;
        *reinterpret_cast<float*>(car + PhysicalMass) = h.mass;
        *reinterpret_cast<float*>(car + PhysicalTurnMass) = h.turn;
    }

    int CModelInfo::CarColour(u32 rgb)
    {
        // The limit adjuster relocates the table. Verify the render and garage references agree.
        auto table = *reinterpret_cast<u32**>(sa::addr::CarColoursOperand);
        if (!table || table != *reinterpret_cast<u32**>(sa::addr::GarageColoursOperand))
            return -1;
        int available = -1;
        const int count = uintptr_t(table) == sa::addr::DefaultCarColours ? 128 : 256;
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
        std::ifstream f(fs::path(rootDir) / "data/models.tsv");
        int src, dst;
        std::string kind;
        while (f >> src >> dst >> kind)
        {
            Require(src >= 0 && src < 370 && dst > 0 && dst <= 611 && m_Models.emplace(src, dst).second,
                    "bad model binding");
        }
        Require(m_Models.size() >= 306, "incomplete model table");
        std::ifstream names(fs::path(rootDir) / "data/modelkeys.tsv");
        u32 key;
        while (names >> key >> src)
            Require(src >= 0 && src < 370 && m_Keys.emplace(key, src).second, "invalid VCS model key");
        Require(names.eof() && m_Keys.size() == 312, "incomplete VCS model key table");
        std::ifstream colours(fs::path(rootDir) / "data/scriptcol.dat");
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
        std::ifstream cars(fs::path(rootDir) / "data/carcols.dat");
        for (const auto& [slot, rgb] : install::ReadCarColours(cars, m_Keys))
            if (m_Models.contains(slot.first))
                m_CarColours[{m_Models.at(slot.first), slot.second}] = rgb;
        std::ifstream objectsFile(fs::path(rootDir) / "data/objects.tsv");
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
        // Bind the canonical vcw<ID> entry when a script references an
        // installed map model by positive PS2 ID. Dedicated script assets
        // take precedence over map assets and their split LOD variants.
        std::ifstream city(fs::path(rootDir) / "data/maps/city.ide");
        while (std::getline(city, line))
        {
            std::istringstream row(line);
            char comma, v, c, w;
            if (row >> dst >> comma >> v >> c >> w >> src && comma == ',' && v == 'v' && c == 'c' && w == 'w' &&
                row.peek() == ',' && dst > 0 && dst < 20000 && src >= 370 && src < 7941)
                m_Models.try_emplace(src, dst);
        }
        auto& im = r.m_VM.m_Image;
        for (u32 i = 1; i < im.GetModelCount(); ++i)
        {
            const auto& name = im.GetModelName(-int(i));
            // Special pickup models are selected by SA's pickup logic by their native model ID.
            static const std::map<std::string, int> pickups = {{"INFO", 1239},       {"HEALTH", 1240},
                                                               {"BODYARMOUR", 1242}, {"BRIBE", 1247},
                                                               {"KILLFRENZY", 1254}, {"PICKUPSAVE", 1277}};
            if (pickups.contains(name))
                m_Models.emplace(-int(i), pickups.at(name));
            else if (objectsByName.contains(name))
                m_Models.emplace(-int(i), objectsByName.at(name));
            if (!_stricmp(name.c_str(), "PICKUPSAVE"))
                m_nSaveModel = -int(i);
        }
        LoadConfig(r.m_Log);
        r.m_Log << "MODELS bound=" << m_Models.size() << "\n" << std::flush;
    }

    int CModelInfo::GetPickupModel(int vcs) const
    {
        // Positive GAME.DTZ indices for the same six native pickup keys
        // as the SCM name table. Ordinary props keep their converted model.
        switch (vcs)
        {
        case 465:
            return 1239; // INFO
        case 466:
            return 1240; // HEALTH
        case 468:
            return 1242; // BODYARMOUR
        case 474:
            return 1247; // BRIBE
        case 482:
            return 1254; // KILLFRENZY
        case 507:
            return 1277; // PICKUPSAVE
        default:
            return GetModelId(vcs);
        }
    }

    int CModelInfo::GetModelId(int vcs) const
    {
        auto it = m_Models.find(vcs);
        return it == m_Models.end() ? -1 : it->second;
    }
} // namespace stories

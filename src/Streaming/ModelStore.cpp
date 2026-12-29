#include "Streaming/ModelStore.h"
#include "Installer/Installer.h"
#include "Installer/VehicleColours.h"

namespace stories::lcs
{
    CModelStore::CModelStore(const fs::path& root) : m_Archive(root / "models/gta3.img")
    {
        const auto directory = install::SmallFile(root / "models/gta3.dir");
        Require(!directory.empty() && directory.size() % 32 == 0, "Invalid LCS model directory");
        for (size_t row = 0; row < directory.size(); row += 32)
        {
            const auto first = install::Word(directory, row), length = install::Word(directory, row + 4);
            Require(m_Members.emplace(install::NameAt(directory, row + 8, 24), std::pair{first, length}).second,
                    "Duplicate LCS model member");
        }
        std::ifstream input(root / ".install/roster.tsv");
        std::string line;
        Require(bool(std::getline(input, line)), "Missing LCS roster");
        while (std::getline(input, line))
        {
            const bool extra = line.starts_with("extra\t");
            if (!extra && !line.starts_with("mdl\t"))
                continue;
            std::istringstream row(line);
            std::array<std::string, 8> columns;
            for (auto& column : columns)
                Require(bool(std::getline(row, column, '\t')), "Truncated LCS roster");
            auto slot = std::stoi(columns[1]);
            if (extra)
            {
                Require(columns[7] == "lce" + columns[1] + ".dff" && m_Members.contains(columns[7]),
                        "Invalid LCS extra model");
                const int texture = columns[5].empty() ? -1 : std::stoi(columns[5]);
                auto [it, added] = m_Extras.emplace(columns[2], std::pair{slot, texture});
                if (!added)
                    it->second.first = -1;
                continue;
            }
            const auto key = u32(std::stoul(columns[4], nullptr, 16));
            if (!m_Keys.emplace(key, slot).second)
                m_Keys[key] = -1;
            Require(columns[7] == "lcm" + columns[1] + ".dff" && m_Members.contains(columns[7]) &&
                        m_Textures.emplace(slot, std::stoi(columns[5])).second,
                    "Invalid LCS model slot");
        }
        std::ifstream definitions(root / "data/maps/lcworld.ide");
        while (std::getline(definitions, line))
        {
            std::istringstream row(line);
            int model;
            char comma;
            std::string name;
            if (!(row >> model >> comma >> name) || comma != ',' || !name.starts_with("lcm"))
                continue;
            const int slot = std::stoi(name.substr(3));
            Require(model > 0 && model < 20000 && m_Textures.contains(slot) &&
                        name == "lcm" + std::to_string(slot) + "," && m_ObjectModels.emplace(slot, model).second,
                    "Invalid LCS object definition");
        }
        Require(!m_ObjectModels.empty(), "Missing LCS object definitions");
        // Keep pickup effects in the host's native pickup model domain. The LCS-only
        // package and other scripted props keep their own mesh and collection handle.
        for (const auto& [name, id] : std::map<std::string, int>{
                 {"INFO", 1239}, {"HEALTH", 1240}, {"ADRENALINE", 1241}, {"BODYARMOUR", 1242}, {"BRIBE", 1247}})
            m_Pickups.emplace(FindModel(name), id);
        // SA's car generator requires a loaded vehicle IDE slot. Resolve the matching
        // GXT key first, then explicit host chassis for names absent from SA.
        std::map<std::string, int> chassis;
        std::ifstream host(root.parent_path().parent_path() / "data/vehicles.ide");
        while (std::getline(host, line))
        {
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream row(line);
            std::string model, texture, type, handling, key;
            int id;
            if (row >> id >> model >> texture >> type >> handling >> key && id >= 400 && id <= 611)
                chassis.try_emplace(key, id);
        }
        Require(!chassis.empty(), "Missing host vehicle definitions");
        const std::map<std::string, int> alternatives{
            {"SPIDER", 480},  {"IDAHO", 549},   {"STINGER", 555}, {"INFERNS", 411}, {"BLISTA", 418},
            {"KURUMA", 516},  {"HEARSE", 442},  {"BELLYUP", 498}, {"MRWONGS", 498}, {"MAFIACR", 405},
            {"YAKUZCR", 506}, {"BORGNIN", 438}, {"TOYZ", 459},    {"CAMPVAN", 482}, {"SHELBY", 475},
            {"PONTIAC", 603}, {"ESPRIT", 506},  {"HOTROD", 434},  {"FORELLI", 405}, {"ANGEL", 463},
            {"NOODLBO", 448}, {"SANCH2", 468},  {"FBICAR", 490},  {"TRAIN", 538},   {"BARRACK", 433}};
        chassis.insert(alternatives.begin(), alternatives.end());
        std::ifstream vehicles(root / "data/vehicles.tsv");
        while (std::getline(vehicles, line))
        {
            std::istringstream row(line);
            std::string name;
            int slot;
            if (row >> slot >> name && chassis.contains(name))
            {
                m_Vehicles.emplace(slot, chassis.at(name));
                if (name == "TAXI" || name == "CABBIE" || name == "BORGNINE" || name == "KAUFMAN")
                    m_Taxis.insert(chassis.at(name));
            }
        }
    }

    bool CModelStore::IsTaxi(int hostModel) const
    {
        return m_Taxis.contains(hostModel);
    }

    int CModelStore::GetVehicleModel(int slot) const
    {
        if (slot == -1)
            return -1;
        Require(m_Vehicles.contains(slot), "No LCS vehicle binding for " + std::to_string(slot));
        return m_Vehicles.at(slot);
    }

    int CModelStore::GetPickupModel(int slot) const
    {
        return m_Pickups.contains(slot) ? m_Pickups.at(slot) : GetObjectModel(slot);
    }

    int CModelStore::GetObjectModel(int slot) const
    {
        auto model = m_ObjectModels.find(slot);
        Require(model != m_ObjectModels.end(), "No LCS object binding for slot " + std::to_string(slot));
        return model->second;
    }

    Bytes CModelStore::ReadMember(const std::string& member, u32 type) const
    {
        const auto [sector, count] = m_Members.at(member);
        Require(count && count <= 8192, "Invalid LCS streaming size");
        std::ifstream file(m_Archive, std::ios::binary);
        Bytes data(count * 2048);
        Require(
            bool(
                file.seekg(std::streamoff(sector) * 2048).read(reinterpret_cast<char*>(data.data()), data.size())),
            "Cannot stream " + member);
        const auto size = install::Word(data, 4);
        Require(install::Word(data, 0) == type && size <= data.size() - 12, "Invalid LCS RenderWare stream");
        data.resize(12 + size);
        return data;
    }

    int CModelStore::FindModel(std::string_view name) const
    {
        const auto it = m_Keys.find(install::ModelKey(name));
        Require(it != m_Keys.end(), "Unknown LCS model " + std::string(name));
        Require(it->second >= 0, "Ambiguous LCS model " + std::string(name));
        return it->second;
    }

    CModelStore::tAsset CModelStore::ReadCastModel(const std::string& name) const
    {
        auto it = m_Extras.find(name);
        if (it == m_Extras.end())
            return Read(FindModel(name));
        const auto [slot, texture] = it->second;
        Require(slot >= 0, "Ambiguous LCS cast model " + name);
        return {slot, texture, ReadMember("lce" + std::to_string(slot) + ".dff", 16),
                texture >= 0 ? ReadMember("lct" + std::to_string(texture) + ".txd", 22) : Bytes{}};
    }

    CModelStore::tAsset CModelStore::Read(int slot) const
    {
        tAsset result;
        result.slot = slot;
        result.texture = m_Textures.at(result.slot);
        result.dff = ReadMember("lcm" + std::to_string(result.slot) + ".dff", 16);
        if (result.texture >= 0)
            result.txd = ReadMember("lct" + std::to_string(result.texture) + ".txd", 22);
        return result;
    }
} // namespace stories::lcs

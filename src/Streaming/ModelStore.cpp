#include "Streaming/ModelStore.h"
#include "Installer/Installer.h"
#include "Installer/VehicleColours.h"

namespace stories::lcs
{
    CModelStore::CModelStore(const CGameResources& resources)
        : m_Archive(resources.m_Manifest.Get("MODELS").absolute)
    {
        const auto& manifest = resources.m_Manifest;
        std::ifstream archive(m_Archive, std::ios::binary);
        u32 header[2];
        Require(archive.read(reinterpret_cast<char*>(header), 8) && header[0] == 0x32524556 && header[1] &&
                    header[1] <= 65535,
                "Invalid LCS IMG");
        Bytes directory(header[1] * 32);
        Require(bool(archive.read(reinterpret_cast<char*>(directory.data()), directory.size())),
                "Truncated LCS IMG");
        const auto lengthBytes = fs::file_size(m_Archive);
        for (size_t row = 0; row < directory.size(); row += 32)
        {
            const auto first = install::Word(directory, row), length = install::Word(directory, row + 4);
            Require(
                length && (uint64_t(first) + length) * 2048 <= lengthBytes &&
                    m_Members.emplace(install::NameAt(directory, row + 8, 24), std::pair{first, length}).second,
                "Duplicate LCS model member");
        }
        std::ifstream input(manifest.Get("ROSTER").absolute);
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
        for (const auto& [source, model] : resources.m_Bindings.m_Models)
            Require(m_Textures.contains(source) && m_ObjectModels.emplace(source, model).second,
                    "Invalid LCS object binding");
        Require(!m_ObjectModels.empty(), "Missing LCS object definitions");
        // SA's car generator requires a loaded vehicle IDE slot. Resolve the matching
        // GXT key first, then explicit host chassis for names absent from SA.
        std::map<std::string, int> chassis;
        std::ifstream host(manifest.m_Root.parent_path().parent_path() / "data/vehicles.ide");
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
        std::ifstream vehicles(manifest.Get("VEHICLES").absolute);
        while (std::getline(vehicles, line))
        {
            std::istringstream row(line);
            std::string name;
            int slot;
            if (!(row >> slot >> name))
                continue;
            const auto independent = resources.m_Bindings.m_LibertyVehicles.find(slot);
            const bool mapped = independent != resources.m_Bindings.m_LibertyVehicles.end();
            if (mapped || chassis.contains(name))
            {
                int type, wheel, handling, doors, category, frequency;
                float scale;
                Require((row >> type >> scale >> wheel >> handling >> doors >> category >> frequency) &&
                            handling >= 0 && handling < 81 && category >= -1 && category <= 10 &&
                            frequency >= 0 && frequency <= 65535 &&
                            m_Configs.emplace(slot, tVehicleConfig{type, handling, category, frequency, name}).second,
                        "Invalid LCS vehicle metadata");
                const int native = mapped ? independent->second.first : chassis.at(name);
                m_Vehicles.emplace(slot, native);
                if (name == "TAXI" || name == "CABBIE" || name == "BORGNIN" || name == "BORGNINE" ||
                    name == "KAUFMAN")
                    m_Taxis.insert(native);
            }
        }
        for (const auto& [source, binding] : resources.m_Bindings.m_LibertyVehicles)
            Require(m_Vehicles.contains(source) && m_Members.contains("lsv" + std::to_string(source) + ".dff") &&
                        m_Members.contains("lsv" + std::to_string(source) + ".txd"),
                    "Missing LCS vehicle asset");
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

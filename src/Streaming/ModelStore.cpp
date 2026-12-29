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
            if (!line.starts_with("mdl\t"))
                continue;
            std::istringstream row(line);
            std::array<std::string, 8> columns;
            for (auto& column : columns)
                Require(bool(std::getline(row, column, '\t')), "Truncated LCS roster");
            auto slot = std::stoi(columns[1]);
            const auto key = u32(std::stoul(columns[4], nullptr, 16));
            if (!m_Keys.emplace(key, slot).second)
                m_Keys[key] = -1;
            Require(columns[7] == "lcm" + columns[1] + ".dff" && m_Members.contains(columns[7]) &&
                        m_Textures.emplace(slot, std::stoi(columns[5])).second,
                    "Invalid LCS model slot");
        }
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

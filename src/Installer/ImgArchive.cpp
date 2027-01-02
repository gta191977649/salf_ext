#include "Installer/ImgArchive.h"
#include "Installer/TextureConverter.h"

namespace stories::install
{
    CImgArchive::CImgArchive(const fs::path& path) : m_File(path, std::ios::binary)
    {
        const auto length = fs::file_size(path);
        m_Directory.resize(8);
        Require(length % 2048 == 0 && m_File.read(reinterpret_cast<char*>(m_Directory.data()), 8) &&
                    NameAt(m_Directory, 0, 4) == "VER2",
                "Invalid IMG " + path.string());
        const auto count = Word(m_Directory, 4);
        Require(count && count <= 65535 && 8 + count * 32 <= length, "Bad IMG directory");
        m_Directory.resize(8 + count * 32);
        Require(bool(m_File.read(reinterpret_cast<char*>(m_Directory.data() + 8), count * 32)),
                "Truncated IMG directory");
        for (size_t at = 8; at < m_Directory.size(); at += 32)
        {
            const auto name = NameAt(m_Directory, at + 8, 24);
            const Size start = Size(Word(m_Directory, at)) * 2048;
            const u32 blocks = Word(m_Directory, at + 4) & 65535;
            Require(blocks && start >= m_Directory.size() && start + blocks * 2048 <= length,
                    "Invalid IMG member " + name);
            m_Entries.try_emplace(name, tDiscExtent{start, blocks * 2048});
        }
    }

    const Bytes& CImgArchive::Directory() const
    {
        return m_Directory;
    }

    Bytes CImgArchive::ReadMember(const std::string& name)
    {
        const auto entry = m_Entries.find(name);
        Require(entry != m_Entries.end(), "Missing IMG member " + name);
        const auto [offset, size] = entry->second;
        Bytes data(size);
        m_File.seekg(offset);
        Require(bool(m_File.read(reinterpret_cast<char*>(data.data()), size)), "Truncated IMG member " + name);
        return data;
    }

    Bytes CImgArchive::ReadModel(const std::string& name)
    {
        auto data = ReadMember(name);
        Require(Word(data, 0) == 16 && Word(data, 4) <= data.size() - 12, "Invalid DFF " + name);
        data.resize(12 + Word(data, 4));
        return data;
    }

    Bytes CImgArchive::Pack(const std::map<std::string, Bytes>& models)
    {
        std::vector<std::pair<std::string, View>> entries;
        for (const auto& [name, data] : models)
            entries.emplace_back(name, data);
        return Pack(entries);
    }

    Bytes CImgArchive::Pack(std::span<const std::pair<std::string, View>> models)
    {
        Require(!models.empty() && models.size() <= 65535, "Bad IMG member count");
        Bytes result = AsBytes("VER2");
        Number(result, models.size());
        result.resize((8 + 32 * models.size() + 2047) & ~size_t(2047));
        unsigned at = 8;
        for (const auto& [name, data] : models)
        {
            const u32 sector = result.size() / 2048, blocks = (data.size() + 2047) / 2048;
            Require(!name.empty() && name.size() < 24 && blocks && blocks <= 65535, "Invalid IMG entry " + name);
            memcpy(result.data() + at, &sector, 4);
            memcpy(result.data() + at + 4, &blocks, 4);
            memcpy(result.data() + at + 8, name.data(), name.size());
            at += 32;
            Append(result, data);
            result.resize((sector + blocks) * 2048);
        }
        return result;
    }
} // namespace stories::install

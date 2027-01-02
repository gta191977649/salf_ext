#include "Installer/StoryArchive.h"
#include "Installer/Installer.h"
#include "Installer/TextureConverter.h"

namespace stories::install
{
    CStoryArchive::CStoryArchive(const fs::path& path, u32 count)
    {
        Safe(path);
        Require(count && count <= 65535, "Invalid streaming archive count");
        m_Index = AsBytes("VER2");
        Number(m_Index, count);
        m_Stream.open(path, std::ios::binary);
        m_Stream.seekp((8 + 32 * count + 2047) & ~2047u);
        Require(bool(m_Stream), "Cannot create " + path.string());
    }
    void CStoryArchive::Add(const std::string& name, View data)
    {
        const auto blocks = (data.size() + 2047) / 2048;
        Require(!name.empty() && name.size() < 24 && blocks && blocks < 65536 && m_Names.insert(name).second,
                "Invalid or duplicate IMG member " + name);
        Number(m_Index, Size(m_Stream.tellp()) / 2048);
        Number(m_Index, blocks);
        const auto at = m_Index.size();
        m_Index.resize(at + 24);
        memcpy(m_Index.data() + at, name.data(), name.size());
        static constexpr char zeros[2048]{};
        m_Stream.write(reinterpret_cast<const char*>(data.data()), data.size());
        m_Stream.write(zeros, blocks * 2048 - data.size());
        Require(bool(m_Stream), "Cannot write IMG member " + name);
    }
    void CStoryArchive::Close()
    {
        Require(m_Index.size() == 8 + 32 * Word(m_Index, 4), "Incomplete IMG directory");
        m_Stream.seekp(0);
        m_Stream.write(reinterpret_cast<const char*>(m_Index.data()), m_Index.size());
        m_Stream.close();
        Require(bool(m_Stream), "Could not finalize IMG directory");
    }
    std::vector<std::string> CStoryArchive::Names(View index)
    {
        Require(NameAt(index, 0, 4) == "VER2" && 8 + 32ull * Word(index, 4) == index.size(),
                "Invalid IMG directory");
        std::vector<std::string> result;
        for (u32 at = 8; at < index.size(); at += 32)
            result.push_back(NameAt(index, at + 8, 24));
        return result;
    }
} // namespace stories::install

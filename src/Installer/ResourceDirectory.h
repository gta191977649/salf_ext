#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    enum class eResourceType : u8
    {
        Model,
        Texture,
        Collision,
        Animation,
        Extra
    };

    struct tResourceEntry
    {
        eResourceType type;
        u32 id, sector, sectors;
        std::string name;
    };

    class CResourceDirectory
    {
        CISOReader& m_Disc;
        tDiscExtent m_Image;
        std::vector<tResourceEntry> m_Entries;
        eStory m_Story;
        void ReadLibertyDirectory();
        Bytes VerifyLiberty(const std::function<void()>& poll) const;

    public:
        explicit CResourceDirectory(CISOReader& disc, eStory story);
        const std::vector<tResourceEntry>& Entries() const;
        Bytes Read(const tResourceEntry& entry) const;
        Bytes Verify(const std::function<void()>& poll) const;
    };
} // namespace stories::install

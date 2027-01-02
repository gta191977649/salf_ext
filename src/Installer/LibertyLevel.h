#pragma once
#include "Installer/LeedsMesh.h"
#include <bitset>
#include <optional>

namespace stories::install::liberty
{
    using Mask = std::bitset<40 * 46>;
    using Pair = std::array<int, 2>;
    using Window = std::optional<Pair>;

    struct tInstance
    {
        int slot, state;
        u32 id, resource, layer, sector, flag;
        leeds::Matrix matrix;
        Window swap, hours;
        int lod = 0;
        Mask mask;
        bool duplicate = false;
    };
    struct tStrip
    {
        u32 texture;
        int bias;
        std::vector<leeds::tVertex> vertices;
    };
    struct tTexture
    {
        std::string name;
        Bytes native;
        int maximum, clamp;
    };
    struct tRegion
    {
        std::string name;
        std::vector<tInstance> instances;
        Mask coverage;
    };

    class CLibertyLevel
    {
        struct tResource
        {
            View data;
            u32 ptr;
        };
        CISOReader& m_Disc;
        tDiscExtent m_Archive;
        Bytes m_Level;
        mutable Bytes m_Buffer;
        std::vector<tDiscExtent> m_Sectors;
        std::vector<std::pair<int, u32>> m_Resources;
        std::vector<std::array<u32, 4>> m_Swaps;
        std::map<u32, Bytes> m_Images;
        std::map<u32, tTexture> m_Textures;
        View Sector(u32 sector) const;
        tResource Resource(u32 id) const;
        void Strips(u32 id, const std::function<void(View, View)>& visit) const;
        leeds::tRaster Raster(u32 id) const;
        void ReadInstances(tRegion& region);

    public:
        CLibertyLevel(CISOReader& disc, tRegion& region);
        std::string Signature(u32 id);
        std::vector<tStrip> Mesh(u32 id) const;
        const tTexture& Texture(u32 id, const std::string& region, bool runtime);
        void Export(const tRegion& region, const fs::path& root, int& next, std::string& list,
                    const std::function<void()>& poll);
    };

    using Assets = std::vector<std::pair<std::string, Bytes>>;
    void WriteArchive(const fs::path& path, const Assets& members);
    void Write(const fs::path& path, const std::string& text);
    std::string Placement(const leeds::Matrix& matrix, const char* separator, leeds::Basis* scale = nullptr);
    void Pages(const fs::path& root, const std::string& base, const std::vector<std::string>& rows, u32 count,
               std::string& list);
} // namespace stories::install::liberty

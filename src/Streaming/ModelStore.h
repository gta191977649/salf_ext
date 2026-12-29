#pragma once
#include "Core/General.h"
#include <string_view>

namespace stories::lcs
{
    class CModelStore
    {
    public:
        struct tAsset
        {
            int slot = -1, texture = -1;
            Bytes dff, txd;
        };

        explicit CModelStore(const fs::path& root);
        int FindModel(std::string_view name) const;
        tAsset Read(int slot) const;

    private:
        fs::path m_Archive;
        std::map<std::string, std::pair<u32, u32>> m_Members;
        std::map<u32, int> m_Keys;
        std::map<int, int> m_Textures;
        Bytes ReadMember(const std::string& member, u32 type) const;
    };
} // namespace stories::lcs

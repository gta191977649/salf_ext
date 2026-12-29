#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    // VCS PS2 sResourceImage is immediately after the 32-byte chunk header.
    // Its 32-bit pointer fields must occur in the image's relocation table.
    class CResourceImage
    {
        View m_Image;
        size_t m_DataEnd;
        std::vector<bool> m_Relocations;

    public:
        explicit CResourceImage(View image);
        size_t Resolve(size_t field, size_t length) const;
        size_t Root(unsigned slot, size_t length) const;
        void Copy(size_t offset, void* dst, size_t length) const;
    };
} // namespace stories::install

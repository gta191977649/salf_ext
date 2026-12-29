#include "Installer/ResourceImage.h"

namespace stories::install
{
    CResourceImage::CResourceImage(View image) : m_Image(image), m_DataEnd(Word(image, 12))
    {
        // g3DTZ leeds/Base.cpp::cRelocatableChunk::Load. Resolve offsets
        // relative to the immutable chunk instead of overwriting shared bytes.
        const size_t table = Word(image, 16), count = Word(image, 20);
        Require(NameAt(image, 0, 4) == "GATG" && Word(image, 8) == image.size() && m_DataEnd >= 32 &&
                    m_DataEnd <= table && table <= image.size() && count <= (image.size() - table) / 4,
                "invalid GAME.DTZ relocation table");
        m_Relocations.resize(table / 4);
        for (size_t i = 0; i < count; i++)
        {
            const auto pos = Word(image, table + 4 * i);
            if (pos < 32 || (pos & 3) || pos > table - 4 || m_Relocations[pos / 4] ||
                Word(image, pos) >= m_DataEnd)
                throw std::runtime_error("invalid GAME.DTZ relocation");
            m_Relocations[pos / 4] = true;
        }
    }

    size_t CResourceImage::Resolve(size_t field, size_t length) const
    {
        Require(!(field & 3) && field / 4 < m_Relocations.size() && m_Relocations[field / 4],
                "missing GAME.DTZ relocation");
        const size_t pos = Word(m_Image, field);
        Require(pos >= 32 && pos <= m_DataEnd && length <= m_DataEnd - pos, "invalid GAME.DTZ reference");
        return pos;
    }

    size_t CResourceImage::Root(unsigned slot, size_t length) const
    {
        Require(slot < (m_DataEnd - 32) / 4, "invalid GAME.DTZ root");
        return Resolve(32 + 4 * slot, length);
    }

    void CResourceImage::Copy(size_t offset, void* dst, size_t length) const
    {
        Require(offset >= 32 && offset <= m_DataEnd && length <= m_DataEnd - offset, "invalid resource span");
        std::memcpy(dst, m_Image.data() + offset, length);
    }
} // namespace stories::install

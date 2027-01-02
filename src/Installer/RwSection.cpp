#include "Installer/RwSection.h"

namespace stories::install
{
    std::vector<tRwSection> tRwSection::Read(View bytes)
    {
        std::vector<tRwSection> result;
        while (!bytes.empty())
        {
            const auto type = Word(bytes, 0), size = Word(bytes, 4);
            Require(bytes.size() >= 12 && size <= bytes.size() - 12, "Truncated RW section");
            result.push_back({type, bytes.first(12 + size), bytes.subspan(12, size)});
            bytes = bytes.subspan(12 + size);
        }
        return result;
    }

    View tRwSection::Find(View bytes, u32 type)
    {
        for (const auto& section : Read(bytes))
            if (section.type == type)
                return section.body;
        throw std::runtime_error("Missing RW section " + std::to_string(type));
    }
} // namespace stories::install

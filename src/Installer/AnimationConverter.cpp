#include "Installer/AnimationConverter.h"
#include <cctype>

namespace stories::install
{
    Bytes ConvertAssociations(View game)
    {
        // g3DTZ AnimManager.h, VCS PS2 layout. Group ordinals are distinct from action IDs.
        const auto manager = Word(game, 0x80);
        constexpr unsigned groupSize = 52, descriptorSize = 56, maxGroups = 200, maxEntries = 990;
        constexpr unsigned tableSize = groupSize * maxGroups + descriptorSize * maxEntries;
        Require(manager && manager <= game.size() && game.size() - manager >= tableSize + 12,
                "Truncated animation manager");
        const auto descriptors = manager + maxGroups * groupSize;
        const auto counts = manager + tableSize;
        const auto groups = Word(game, counts), entries = Word(game, counts + 4), actions = Word(game, counts + 8);
        Require(groups && groups <= maxGroups && actions && actions <= entries && entries <= maxEntries,
                "Invalid animation association counts");
        auto text = [&](u32 pos, u32 length)
        {
            auto value = NameAt(game, pos, length);
            Require(!value.empty() &&
                        std::ranges::all_of(value, [](unsigned char c) { return c >= 33 && c < 127; }),
                    "Invalid animation identifier");
            return value;
        };
        std::ostringstream out;
        std::set<u32> seen;
        unsigned cursor = 0;
        for (unsigned i = 0; i < groups; ++i)
        {
            auto p = manager + i * groupSize;
            auto style = text(p, 24), block = text(p + 24, 20);
            auto first = Word(game, p + 44), n = Word(game, p + 48);
            Require(first == cursor && n && n <= entries - first, "Invalid animation group range");
            std::set<u32> local;
            for (unsigned j = 0; j < n; ++j, ++cursor)
            {
                auto row = descriptors + cursor * descriptorSize;
                auto action = Word(game, row);
                Require(action < actions && local.insert(action).second, "Invalid action ID in animation group");
                auto name = text(row + 4, 45);
                for (char& c : name)
                    c = char(std::tolower(static_cast<unsigned char>(c)));
                out << i << '\t' << action << '\t' << Word(game, row + 52) << '\t' << name << '\t' << style << '\t'
                    << block << "\tv" << action;
                if (!seen.insert(action).second)
                    out << 'g' << i;
                out << '\t' << cursor << "\r\n";
            }
        }
        Require(cursor == entries && seen.size() == actions, "Incomplete animation associations");
        return AsBytes(out.str());
    }
} // namespace stories::install

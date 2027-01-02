#include "Installer/ViceLevel.h"
#include "Installer/CollisionConverter.h"
#include "Installer/StoryNames.h"
#include <format>
extern "C"
{
#include "../../vendor/puff/puff.h"
}

namespace stories::install::vice
{
    double Float(View data, u32 at)
    {
        return std::bit_cast<float>(Word(data, at));
    }
    uint16_t HalfWord(View data, u32 at)
    {
        Require(Size(at) + 2 <= data.size(), "Truncated Vice City record");
        return data[at] | (data[at + 1] << 8);
    }
    Point Vector(View data, u32 at)
    {
        return {Float(data, at), Float(data, at + 4), Float(data, at + 8)};
    }
    Point Apply(const Matrix& matrix, const Point& pos)
    {
        Point result;
        for (int j = 0; j < 3; ++j)
            result[j] = matrix[12 + j] + pos[0] * matrix[j] + pos[1] * matrix[4 + j] + pos[2] * matrix[8 + j];
        return result;
    }
    double Distance(const Point& a, const Point& b)
    {
        return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
    }
    std::string Decimal(double value)
    {
        auto text = std::format("{}", value);
        if (text.find_first_of(".e") == std::string::npos)
            text += ".0";
        return text;
    }
    std::string Lower(std::string value)
    {
        for (auto& c : value)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        return value;
    }

    static Matrix ReadMatrix(View data, u32 at)
    {
        Matrix matrix;
        for (int i = 0; i < 16; ++i)
            matrix[i] = Float(data, at + i * 4);
        return matrix;
    }

    CViceData::CViceData(CISOReader& disc) : m_Disc(disc), m_Image(disc.Find("GTA3PS2.IMG")), data(disc.GameData())
    {
        Require(Word(data, 56) == 7941, "Unexpected VCS model directory");
        for (int i = 0; i < 7941; ++i)
            if (auto p = Model(i))
                models[p] = i;
        // Resident building, treadable and dummy pools. The upper flag bit marks a free slot.
        for (int group = 0; group < 3; ++group)
        {
            const auto pool = Word(data, 36 + 4 * group), items = Word(data, pool), flags = Word(data, pool + 4),
                       count = Word(data, pool + 8);
            if (!count)
                continue;
            Require(items + 96ull * count <= data.size() && Size(flags) + count <= data.size() && count <= 65536,
                    "Invalid VCS entity pool");
            for (u32 i = 0; i < count; ++i)
            {
                if (data[flags + i] & 128)
                    continue;
                const auto at = items + i * 96;
                const int id = HalfWord(data, at + 86);
                if (Model(id))
                    entities.emplace((group << 16) | i, tEntity{id, ReadMatrix(data, at)});
            }
        }
        const auto stream = Word(data, 124), start = Word(data, stream + 12), end = Word(data, stream + 16);
        for (auto slot = start; slot < end; ++slot)
        {
            auto chunk = Stream(slot);
            if (chunk.empty())
                continue;
            Require(NameAt(chunk, 0, 4) == "2loc", "Invalid VCS collision bank");
            const View bytes = m_Collisions.emplace_back(std::move(chunk));
            for (u32 at = 32; Word(bytes, at) != UINT32_MAX; at += 8)
            {
                const int id = Word(bytes, at);
                const auto col = Word(data, Model(id) + 20);
                if (!m_Shapes.contains(id) || (col && (Word(data, col + 52) >> 24) == slot - start))
                    m_Shapes[id] = {bytes, Word(bytes, at + 4)};
            }
        }
    }
    u32 CViceData::Model(int id) const
    {
        Require(id >= 0 && id < 7941, "Invalid VCS model ID");
        return Word(data, Word(data, 60) + 4 * id);
    }
    Bytes CViceData::Stream(u32 index) const
    {
        const auto at = Word(data, Word(data, 124) + 0xc8) + 24 * index;
        const auto sector = Word(data, at + 16), count = Word(data, at + 20);
        if ((sector >> 24) || !count)
            return {};
        Require((Size(sector) + count) * 2048 <= m_Image.size, "Invalid VCS streaming entry");
        return m_Disc.Read({m_Image.at + Size(sector) * 2048, count * 2048});
    }
    Bytes CViceData::Collision(int model) const
    {
        if (const auto it = m_Shapes.find(model); it != m_Shapes.end())
            return ConvertStoriesWorldCollision(it->second.first, it->second.second, "vcs", false);
        if (auto p = Word(data, Model(model) + 20))
            return ConvertStoriesWorldCollision(data, p, "vcs", false);
        return {};
    }

    Bytes CViceLevel::ReadPack(u32 offset, u32 length, bool sector)
    {
        const u32 prefix = sector ? 32 : 0;
        Require(length >= 40 && length <= 16 * 1024 * 1024 && Size(offset) + length - prefix <= m_Archive.size,
                "Invalid VCS sector extent");
        Bytes bytes(length);
        m_Disc.Fetch(m_Archive.at + offset, bytes.data() + prefix, length - prefix);
        return bytes;
    }

    std::pair<View, u32> CViceLevel::Resource(int id)
    {
        const auto it = m_Sources.find(id);
        if (it == m_Sources.end())
            return {};
        const auto [offset, length, pointer, sector] = it->second;
        if (!length)
            return {m_Level, pointer};
        if (m_Offset != offset)
        {
            m_Pack = ReadPack(offset, length, sector);
            m_Offset = offset;
        }
        Require(pointer < m_Pack.size(), "Missing VCS level resource");
        return {m_Pack, pointer};
    }

    CViceLevel::CViceLevel(CISOReader& disc, CViceData& game, int land, const std::function<void()>& poll)
        : m_Disc(disc)
    {
        const std::string name = land == 1 ? "BEACH" : land == 2 ? "MAINLA" : "MALL";
        const auto packed = disc.Read(disc.Find(name + ".LVZ"));
        m_Archive = disc.Find(name + ".IMG");
        Require(packed.size() > 6, "Truncated VCS level");
        m_Level.resize(8 << 20);
        unsigned long size = m_Level.size(), input = packed.size() - 6;
        Require(puff(m_Level.data(), &size, packed.data() + 2, &input) == 0 && size >= 0x300 &&
                    NameAt(m_Level, 0, 4) == "DLRW" && Word(m_Level, 8) == size,
                "Bad VCS level " + name);
        m_Level.resize(size);
        const View data = m_Level;
        const auto base = Word(data, 32);
        for (u32 i = 0; i < Word(data, 0x14c); ++i)
        {
            const auto pointer = Word(data, base + i * 12);
            if (pointer >= 32 && pointer < size)
                m_Sources[i] = {0, 0, pointer, false};
        }
        const auto area = Word(data, 0x2f4);
        for (u32 i = 0; i < Word(data, 0x2f0); ++i)
        {
            const auto at = area + i * 16, offset = Word(data, at + 4), length = Word(data, at + 8);
            auto bank = ReadPack(offset, length, false);
            const auto count = Word(bank, 32), entries = Word(bank, 36);
            Require(count == Word(data, at + 12) && entries + 8ull * count <= bank.size(),
                    "Invalid VCS area pack");
            for (u32 j = 0; j < count; ++j)
            {
                const int rid = HalfWord(bank, entries + 8 * j);
                const auto pointer = Word(bank, entries + 8 * j + 4);
                if (pointer && (!m_Sources.contains(rid) || m_Sources.at(rid).length))
                    m_Sources[rid] = {offset, length, pointer, false};
            }
        }
        std::map<unsigned, Hours> times;
        for (u32 i = 0; i < Word(data, 0x2d8); ++i)
        {
            const auto value = Word(data, Word(data, 0x2dc) + 4 * i);
            if ((value & 128) && (value & 255) != 255)
                times[value >> 16] = {(value >> 8) & 255, int(value & 127)};
        }
        struct tOrigin
        {
            int x, y, dimension;
        };
        std::map<u32, tOrigin> origins;
        const auto first = Word(data, 36);
        for (int y = 0; y < 36; ++y)
        {
            const auto row = 36 + y * 8;
            int x = Word(data, row + 4);
            for (auto p = Word(data, row); p < Word(data, row + 8); p += 32)
                origins[(p - first) / 32] = {x++, y, land == 3 ? Mall : 0};
        }
        const auto dimension = [land](u32 slot, u32 state)
        { return (land == 2 ? 1024 : 0) + 1 + int(slot * 16 + state); };
        u32 valid = (Word(data, 0x144) - first) / 32;
        for (u32 i = 0; i < Word(data, 0x2e0); ++i)
        {
            const auto at = Word(data, 0x2e4) + i * 6;
            const u32 index = HalfWord(data, at + 4);
            origins[index] = {data[at], data[at + 1], dimension(data[at + 2], data[at + 3])};
            valid = std::max(valid, index + 1);
        }
        std::multimap<std::pair<int, int>, tSwap> swaps;
        for (u32 i = 0; i < Word(data, 0x2d0); ++i)
        {
            const auto at = Word(data, 0x2d4) + 28 * i;
            const int entity = Word(data, at), model = Word(data, at + 16);
            const auto hash = Word(data, at + 4), state = Word(data, at + 8);
            const auto dim = dimension(Word(data, at + 20), state);
            swaps.emplace(std::pair{entity, model}, tSwap{entity, model, dim, hash, state});
            // Preserve the established SA area for the original barracks swap.
            if (land == 2 && hash == 702504715 && state == 1)
                game.office = dim;
        }

        std::map<tKey, tGroup> groups;
        std::vector<tKey> order;
        for (u32 index = 0; first + 32ull * (index + 1) <= size; ++index)
        {
            if (index % 16 == 0)
                poll();
            const auto header = first + index * 32;
            if (NameAt(data, header, 4) != "DLRW")
                break;
            const auto length = Word(data, header + 8), offset = Word(data, header + 24);
            const auto sector = ReadPack(offset, length, true);
            const u32 entries = Word(sector, 32), count = HalfWord(sector, 36);
            Require(entries + 8ull * count <= length || !count, "Invalid VCS sector resources");
            for (u32 j = 0; j < count; ++j)
            {
                const auto rid = Word(sector, entries + 8 * j), pointer = Word(sector, entries + 8 * j + 4);
                if (pointer && pointer < length &&
                    (!m_Sources.contains(rid) || (index < valid && m_Sources.at(rid).length)))
                    m_Sources[rid] = {offset, length, pointer, true};
            }
            if (index >= valid)
                continue;
            const auto [x, y, dim] = origins.at(index);
            for (unsigned pass = 0; pass < 8; ++pass)
            {
                auto begin = Word(sector, 40 + 4 * pass), end = Word(sector, 44 + 4 * pass);
                Require(begin <= end && end <= length && (end - begin) % 80 == 0, "Invalid VCS instance table");
                const auto mode = pass == 0   ? eTier::SuperLod
                                  : pass == 1 ? eTier::Underwater
                                  : pass == 2 ? eTier::Lod
                                              : eTier::High;
                for (u32 at = begin; at < end; at += 80)
                {
                    const auto id = HalfWord(sector, at) & 32767;
                    const auto [entity, model] = CStoryNames::Link((land << 16) | id);
                    Require(model < 7941 && game.Model(model), "Unknown VCS sector model");
                    const tKey key{dim, int(entity), int(model), mode};
                    auto [it, added] = groups.try_emplace(key);
                    if (added)
                        order.push_back(key);
                    auto& group = it->second;
                    const unsigned geometry = HalfWord(sector, at + 2);
                    if (std::any_of(group.parts.begin(), group.parts.end(),
                                    [&](auto& p) { return p.geometry == geometry; }))
                        continue;
                    auto matrix = ReadMatrix(sector, at + 16);
                    matrix[12] += -2337.5 + 125 * x - (y & 1) * 62.5;
                    matrix[13] += -1945.875 + 108.25 * y;
                    matrix[15] = 1.;
                    tPart part{geometry, pass, matrix};
                    for (int j = 0; j < 4; ++j)
                        part.bounds[j] = leeds::Half(HalfWord(sector, at + 4 + 2 * j));
                    if (times.contains(id))
                        part.hours = times.at(id);
                    group.parts.push_back(part);
                    group.land = land;
                    group.swapped = swaps.contains({entity, model});
                }
            }
        }

        // Variant sectors repeat the exterior lists. Retain their distinct geometry only.
        for (const auto& key : order)
        {
            auto& group = groups.at(key);
            auto [dim, entity, model, tier] = key;
            if (dim)
            {
                if (auto exterior = groups.find({0, entity, model, tier}); exterior != groups.end())
                    for (auto& other : exterior->second.parts)
                        std::erase_if(group.parts, [&](const auto& p) { return p.geometry == other.geometry; });
                if (group.parts.empty())
                    continue;
                const auto [begin, end] = swaps.equal_range({entity, model});
                for (auto it = begin; it != end; ++it)
                {
                    auto swap = it->second;
                    if (swap.dimension != dim || land == 3)
                        continue;
                    const auto ptr = Word(game.data, game.Model(model) + 20);
                    if (!ptr)
                        continue;
                    swap.center = Apply(game.entities.at(entity).matrix, Vector(game.data, ptr));
                    swap.radius = Float(game.data, ptr + 12);
                    auto match = std::find_if(game.rooms.begin(), game.rooms.end(), [&](auto& room)
                                              { return room.hash == swap.hash && room.state == swap.state; });
                    if (match != game.rooms.end())
                        *match = swap;
                    else
                        game.rooms.push_back(swap);
                }
            }
            game.represented.insert(entity);
            // The island silhouettes cover already retained terrain LODs.
            if (tier == eTier::SuperLod && (model == 3840 || model == 3841))
                continue;
            auto score = [](auto& item)
            {
                return std::pair{item.parts.size(), std::count_if(item.parts.begin(), item.parts.end(),
                                                                  [](auto& part) { return part.pass != 2; })};
            };
            auto& chosen = game.groups[key];
            if (score(group) > score(chosen) || (land == 2 && model == 2664))
                chosen = group;
        }
    }
} // namespace stories::install::vice

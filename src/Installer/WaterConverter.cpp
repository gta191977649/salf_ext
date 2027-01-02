#include "Installer/WaterConverter.h"
#include <bit>
#include <charconv>
#include <cmath>
#include <iomanip>

namespace stories::install
{
    Bytes ConvertWater(View game, eStory story)
    {
        // g3DTZ CWaterLevel stores coarse cells followed by an X-major fine grid.
        const bool liberty = story == eStory::LCS;
        constexpr int side = 128, scale = 32, originY = -2048;
        const int originX = liberty ? -2048 : -2448;
        constexpr unsigned gridOffset = 12 + 64 * 64;
        const auto water = Word(game, liberty ? 0xa4 : 0xa8);
        Require(water && water <= game.size() && game.size() - water >= gridOffset + side * side,
                "Invalid water table");
        const auto count = Word(game, water), elevations = Word(game, water + 4),
                   rectangles = Word(game, water + 8);
        Require(count > 0 && count <= 48 && elevations && elevations <= game.size() - 48 * 4 &&
                    (liberty || (rectangles && rectangles <= game.size() - 48 * 16)),
                "Invalid water levels");
        std::array<float, 48> heights{};
        for (u32 i = 0; i < count; ++i)
        {
            heights[i] = std::bit_cast<float>(Word(game, elevations + 4 * i));
            Require(std::isfinite(heights[i]), "Non-finite water height");
        }
        auto grid = game.subspan(water + gridOffset, side * side);
        std::array<bool, side * side> used{};
        bool ocean = grid[0] < count;
        for (int x = 0; x < side; ++x)
            for (int y = 0; y < side; ++y)
            {
                const auto cell = grid[x * side + y];
                Require(cell < count || (cell & 128), "Invalid water cell");
                if (!x || !y || x == side - 1 || y == side - 1)
                    ocean &= cell == grid[0];
            }

        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "processed\r\n" << std::fixed << std::setprecision(8);
        auto quad = [&](int x, int y, int right, int top, float z)
        {
            std::string level;
            if (liberty)
            {
                char text[64];
                const auto result = std::to_chars(text, text + sizeof(text), double(z), std::chars_format::fixed);
                Require(result.ec == std::errc(), "Invalid LCS water height");
                level.assign(text, result.ptr);
                if (level.find('.') == std::string::npos)
                    level += ".0";
            }
            for (int cy : {y, top})
                for (int cx : {x, right})
                {
                    out << cx << ' ' << cy << ' ';
                    if (liberty)
                        out << level;
                    else
                        out << z;
                    out << " 0 0 0 0 ";
                }
            out << "1\r\n";
        };
        // Extend only the connected ocean to the SA world boundary.
        if (ocean && !liberty)
        {
            const auto z = heights[grid[0]];
            const int endX = originX + scale * side, endY = originY + scale * side;
            quad(-3000, -3000, originX, 3000, z);
            quad(endX, -3000, 3000, 3000, z);
            quad(originX, -3000, endX, originY, z);
            quad(originX, endY, endX, 3000, z);
        }
        for (int x = 0; x < side; ++x)
            for (int y = 0; y < side; ++y)
            {
                const auto index = x * side + y;
                if (used[index] || grid[index] & 128)
                    continue;
                auto matches = [&](int i, int j)
                {
                    const auto cell = grid[i * side + j];
                    return !used[i * side + j] && (cell == grid[index] || (liberty && cell < count &&
                                                                           heights[cell] == heights[grid[index]]));
                };
                int top = y + 1, right = x + 1;
                while (top < side && matches(x, top))
                    ++top;
                while (right < side)
                {
                    int j = y;
                    while (j < top && matches(right, j))
                        ++j;
                    if (j != top)
                        break;
                    ++right;
                }
                for (int i = x; i < right; ++i)
                    std::fill_n(used.begin() + i * side + y, top - y, true);
                quad(originX + x * scale, originY + y * scale, originX + right * scale, originY + top * scale,
                     heights[grid[index]]);
            }
        return AsBytes(out.str());
    }
} // namespace stories::install

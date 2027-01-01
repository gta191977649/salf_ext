#include "Platform/SA/Pad.h"
#include "Platform/SA/Addresses.h"
#include <cstring>

namespace stories::sa
{
    tPadSnapshot tPadSnapshot::Capture()
    {
        tPadSnapshot pad;
        std::memcpy(&pad, reinterpret_cast<const void*>(addr::PadState), sizeof(pad));
        return pad;
    }

    bool tPadSnapshot::ReadLcsMenu(int action, const int16_t* keys, const int16_t* oldKeys) const
    {
        // CKeyboardState offsets relative to standardKeys. GUI actions remain
        // available when the script locks player movement in a shop.
        constexpr unsigned up = 263, down = 264, left = 265, right = 266, enter = 274, numEnter = 289;
        if (action < 38 || action > 43)
            return false;
        constexpr unsigned menu[]{left, right, up, down, ' ', enter};
        auto pressed = [&](unsigned key) { return keys[key] && !oldKeys[key]; };
        if (pressed(menu[action - 38]) || (action == 43 && pressed(numEnter)))
            return true;
        if (action < 42)
            return ReadVcsAction(action, true).value();
        const unsigned button = action == 42 ? addr::PadCross : addr::PadTriangle;
        return current[button] && !previous[button];
    }

    std::optional<int> tPadSnapshot::ReadVcsAction(int action, bool controlsDisabled) const
    {
        constexpr unsigned left = 5, right = 7, circle = 17, shockR = 19;
        auto pressed = [&](unsigned button) { return current[button] && !previous[button]; };
        switch (action)
        {
        case 0:
            // SLUS-21590 0x286DE8. SA maps TOGGLE_SUBMISSIONS to R3. The script
            // disables control while waiting for release, so read the held state.
            return current[shockR] != 0;
        case 8:
        case 9:
        {
            // 0x285A38 and 0x285BA8, standard driving layout. Looking left or
            // right excludes the first press and the release of a two-button look back.
            const auto side = action == 8 ? left : right;
            const auto other = action == 8 ? right : left;
            return !controlsDisabled && current[side] && previous[side] && !current[other] && !previous[other];
        }
        case 20:
            // 0x286148 returns the pressure, including intermediate values.
            return controlsDisabled ? 0 : current[circle];
        case 24:
        case 25:
            // 0x286408 and 0x286458 read independent weapon-cycle edges.
            return !controlsDisabled && pressed(action == 24 ? left : right);
        case 38:
        case 39:
        case 40:
        case 41:
        {
            // 0x286C08..0x286D04 combines separate stick and D-pad edges.
            constexpr unsigned directions[]{10, 11, 8, 9};
            const unsigned axis = action < 40 ? 0 : 1;
            const bool stick = action == 39   ? current[axis] >= 26 && previous[axis] <= 20
                               : action == 41 ? current[axis] >= 16 && previous[axis] <= 5
                                              : current[axis] < -15 && previous[axis] >= -5;
            return stick || pressed(directions[action - 38]);
        }
        case 42:
            return current[addr::PadCross] != 0;
        case 43:
            // 0x286D18 reads the same field as physical button 15 at 0x258E24.
            return current[addr::PadTriangle] != 0;
        case 44:
            // 0x286DC8 compares the two samples. Multiple readers see the same edge.
            return pressed(addr::PadCross);
        default:
            return std::nullopt;
        }
    }
} // namespace stories::sa

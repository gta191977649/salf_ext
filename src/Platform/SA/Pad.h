#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace stories::sa
{
    // SA 1.0 US CPad starts with NewState and OldState, each a CControllerState.
    struct tPadSnapshot
    {
        using tState = std::array<int16_t, 24>;
        tState current{}, previous{};

        static tPadSnapshot Capture();
        bool ReadLcsMenu(int action, const int16_t* keys, const int16_t* oldKeys) const;
        std::optional<int> ReadVcsAction(int action, bool controlsDisabled) const;
    };

    static_assert(sizeof(tPadSnapshot::tState) == 0x30 && sizeof(tPadSnapshot) == 0x60);
} // namespace stories::sa

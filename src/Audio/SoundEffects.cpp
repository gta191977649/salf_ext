#include "Audio/SoundEffects.h"
#include <algorithm>
#include <iterator>

namespace stories
{
    namespace
    {
        // SA US GENRL event -> SLUS-21590 / SLUS-21423 SFX0_PS.SDT.
        // Entry 22 in Liberty has no VAG header and is omitted from PCM.
        struct tEffect
        {
            int vcs, lcs;
            constexpr int Index(bool liberty) const
            {
                return liberty ? lcs - (lcs > 22) : vcs;
            }
        };

        int Collision(bool liberty, int sound, const tCollisionSounds& bank, unsigned seed)
        {
            // Map SA US GENRL collision events to Stories material numbers.
            // PS2 variants come from the switches following the surface lookup.
            const auto pcm = [liberty](int index) { return index ? tEffect{index, index}.Index(liberty) : -1; };
            if (sound < 4)
                return pcm(bank.loops[sound]);
            const auto hit = [&](unsigned material, unsigned vcs = 1, unsigned lcs = 1)
            {
                const int first = bank.impacts[material];
                return first ? pcm(first + (sound + seed) % (liberty ? lcs : vcs)) : -1;
            };
            if (sound >= 5 && sound <= 9)
                return hit(10, 4, 6); // bike, use panel impacts
            if (sound >= 15 && sound <= 18)
                return tEffect{166, 187}.Index(liberty) + sound - 15;
            if (sound >= 20 && sound <= 24)
                return hit(6, 4, 5);
            if (sound >= 25 && sound <= 28)
                return hit(10, 4, 6);
            switch (sound)
            {
            case 4: case 59: return tEffect{37, 35}.Index(liberty);
            case 10: case 12: case 13: case 14: case 61: return hit(30, 2, 2);
            case 11: case 56: case 68: return tEffect{170, 191}.Index(liberty);
            case 19: return hit(21, 3, 4);
            case 29: case 49: return hit(17, 2, 2);
            case 30: case 38: case 39: case 55: return hit(27);
            case 31: return hit(2);
            case 32: return hit(13);
            case 33: return hit(22);
            case 34: return hit(1, 3, 5);
            case 35: case 36: case 37: return hit(20, 2, 4);
            case 40: return hit(32);
            case 41: case 42: case 43: case 44: case 45: case 63: case 64:
            case 69: case 70: case 71: return hit(16, 2, 4);
            case 46: return hit(9);
            case 47: case 48: return tEffect{225, 237}.Index(liberty) + sound - 47;
            case 50: case 65: return hit(11);
            case 51: case 53: return tEffect{165, 186}.Index(liberty);
            case 52: return hit(25, 3, 5);
            case 54: return hit(14);
            case 57: return tEffect{282, 302}.Index(liberty);
            case 58: return pcm(bank.loops[2]);
            case 60: return hit(29);
            case 62: return hit(8);
            case 66: return tEffect{18, 16}.Index(liberty);
            case 67: return hit(19);
            default: return -1;
            }
        }

        constexpr tEffect weapon[] = {
            {285,305}, {286,306}, {284,304}, {249,269}, {250,270}, {251,271}, {91,99}, {92,100}, {-1,-1},
            {179,201}, {153,174}, {206,218}, {207,219}, {207,219}, {-1,-1}, {206,218}, {207,219},
            {213,225}, {214,226}, {-1,-1}, {-1,-1}, {263,275}, {264,276}, {265,286},
            {273,291}, {274,292}, {261,281}, {262,282}, {179,201}, {134,164}, {-1,-1},
            {2,2}, {243,263}, {135,165}, {10,11}, {11,12}, {148,169}, {149,170}, {150,171}, {151,172},
            {231,169}, {232,170}, {191,171}, {133,172}, {148,169}, {36,34}, {176,197}, {171,192},
            {177,198}, {23,21}, {149,170}, {228,240}, {134,164}, {-1,-1}, {150,171}, {228,240},
            {192,213}, {193,214}, {231,170}, {148,169}, {149,170}, {150,171}, {151,172}, {208,220},
            {-1,-1}, {-1,-1}, {228,240}, {10,11}, {246,266}, {-1,-1}, {-1,-1}, {-1,-1}, {-1,-1},
            {135,165}, {-1,-1}, {176,197}, {134,164}, {-1,-1}, {231,169}, {232,170}, {191,171},
            {193,214}, {269,172}, {134,164}, {228,240}, {-1,-1}, {171,192}, {287,192}, {194,215}
        };
        static_assert(std::size(weapon) == 89);

        constexpr tEffect frontend[] = {
            {-1,-1}, {236,255}, {237,256}, {-1,-1}, {276,295}, {277,296}, {130,153}, {130,153},
            {-1,-1}, {209,221}, {134,164}, {135,165}, {173,194}, {174,195}, {182,205}, {183,206},
            {209,221}, {210,222}, {222,234}, {223,235}, {288,307}, {289,308}, {290,309}, {235,254},
            {-1,248}, {173,194}, {174,195}, {289,308}, {290,309}, {-1,-1}, {-1,-1}
        };
    }

    // SLUS-21423 0x2B4348/0x2B4458 and SLUS-21590 0x312450/0x312560.
    // The surface is the SA contact material opposite the vehicle. The
    // returned carrier selects the mounted title's extracted loop ID.
    tScrape CSoundEffects::Scrape(bool liberty, unsigned surface, float speedSquared, bool starting)
    {
        if (!(speedSquared > 0.0016f) || surface == 62)
            return {};
        const float ratio = (std::min(speedSquared, 0.09f) - 0.0001f) / 0.0899f;
        const auto loop = [&](int sound, int base, int range, int volume)
        {
            return tScrape{sound, base + int(range * ratio), int(volume * ratio) / (starting ? 2 : 1)};
        };
        if ((surface >= 9 && surface <= 17) || surface == 20 || surface == 41)
            return loop(0, 35000, 13000, 55);
        if (surface == 39)
            return loop(3, 16000, 6050, 30);
        if (surface == 6 || surface == 25 || (surface >= 28 && surface <= 33))
            return liberty ? loop(1, 4000, 2000, 55) : loop(1, 5000, 3000, 55);
        return liberty ? loop(2, 10000, 3000, 30) : loop(2, 10000, 10000, 40);
    }

    // SLUS-21423 0x2B3EA8/0x2B46D0 and SLUS-21590 0x312070/0x3127E0.
    int CSoundEffects::VehicleImpact(float impulse, bool pedestrian, int& volume)
    {
        float ratio = std::clamp((impulse - 6.f) / 44.f, 0.f, 1.f);
        if (pedestrian)
            ratio *= 0.25f;
        const bool panel = ratio < 0.6f;
        volume = int(40.f * (panel ? std::min(1.f, 2.f * ratio) : ratio));
        return panel ? 25 : 20;
    }

    int CSoundEffects::Resolve(bool liberty, int slot, int id, const tCollisionSounds& collision, int feet,
                               unsigned seed)
    {
        if (id < 0)
            return -1;
        const auto pick = [liberty](int vcs, int lcs) { return tEffect{vcs, lcs}.Index(liberty); };
        const int gravel = SurfaceBase + 8 + (liberty ? 5 : 4);
        switch (slot)
        {
        case 0: return unsigned(id) < std::size(frontend) ? frontend[id].Index(liberty) : -1;
        case 1:
        {
            constexpr int menu[] = {0, 0, 1, 2, 3, 3, 7, 7};
            return unsigned(id) < std::size(menu) ? SurfaceBase + menu[id] : -1;
        }
        case 2: return Collision(liberty, id, collision, seed);
        case 3:
            if (!id)
                return pick(281, 301);
            if (id >= 22 && id <= 23)
                return pick(31, 29) + id - 22;
            if (id > 21)
                return -1;
            if (id >= 7 && id <= 9)
                return pick(30, 28);
            if (id >= 16 && id <= 18)
                return pick(267, 287);
            return ((id >= 4 && id <= 6) || (id >= 10 && id <= 12) ? pick(25, 23) : pick(33, 31)) + (id-1)%3;
        case 4:
        {
            constexpr int layers[] = {0, 2, 1, 0};
            if (!id)
                return pick(68, 71);
            return id <= 4 ? pick(137, 166) + layers[id - 1] : -1;
        }
        case 5: return unsigned(id) < std::size(weapon) ? weapon[id].Index(liberty) : -1;
        case 6:
            if (id < 2)
                return pick(239, 258);
            return id < 16 ? pick(69, 72) + (id >= 12 ? id - 12 : (id - 2) % 4) : -1;
        case 17:
            if (id >= 2 && id <= 9)
                return pick(43, 43) + id - 2;
            if (id == 10 || id == 11)
                return id == 10 ? pick(229, 251) : pick(257, 277);
            break;
        case 19:
            if (id == 0 || id == 1 || id == 24 || id == 25)
                return pick(260, 280);
            if (id == 4)
                return pick(283, 303);
            if (id >= 6 && id <= 9)
                return pick(175, 196);
            if (id == 19 || id == 20)
                return pick(240, 260) + id - 19;
            if (id == 21 || id == 22)
                return pick(244, 264);
            if (id == 27)
                return pick(272, 290);
            if (id == 28)
                return pick(20, 18);
            if (id == 31 || id == 38 || id == 44)
                return pick(270, 288);
            if (id == 37)
                return pick(90, 95);
            break;
        case 30: // SA FEET bank IDs, not the PS2 archive order
            if (id >= 5)
                break;
            switch (feet)
            {
            case 1: return SurfaceBase + 8 + id % (liberty ? 5 : 4);
            case 2: return gravel + id;
            case 3: return gravel + 10 + id;
            case 4: return gravel + 19 + id % 4;
            case 6: return gravel + 5 + id;
            default: return pick(157, 178) + id;
            }
        case 31: return id < 3 ? pick(162, 183) + id : -1;
        case 32: return id < 5 ? gravel + 15 + id % 4 : -1;
        case 41:
            if (id == 0 || id == 6)
                return pick(21, 19) + (id == 0);
            if (id <= 5)
                return pick(157, 178) + id - 1;
            if (!liberty && (id == 7 || id == 8))
                return 258 + id - 7;
            break;
        case 42: return id < 3 ? pick(28, 26) + id % 2 : -1;
        }
        return -1;
    }

    bool CSoundEffects::Repeats(int slot, int id)
    {
        // SA BankLkup/GENRL. A PS2 loop marker alone is insufficient:
        // e.g. VCS landings and the countdown tone are single events here.
        switch (slot)
        {
        case 0: return id <= 5 || id == 8 || id >= 29;
        case 2: return id < 4;
        case 4:
        case 31: return id == 0;
        case 5: return (id >= 9 && id <= 16) || id == 19 || id == 20 || id == 28;
        case 6: return id < 2;
        case 17: return id < 13;
        case 19: return id < 30;
        default: return false;
        }
    }
} // namespace stories

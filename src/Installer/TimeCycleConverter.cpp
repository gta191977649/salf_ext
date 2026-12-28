#include "Installer/TimeCycleConverter.h"
namespace vcs::install
{
    Bytes ReadGameData(CISOReader& disc)
    {
        auto compressed = disc.Read(disc.Find("PS2/GAME.DTZ"));
        Require(Hash256(compressed) == "570a7504048e8a0187b04b20fec63fc57c404c74b84e7d3ee19df8daab1a365b",
                "invalid GAME.DTZ");
        Bytes game(6591952);
        unsigned long n = game.size(), in = compressed.size() - 6;
        Require(puff(game.data(), &n, compressed.data() + 2, &in) == 0 && in == compressed.size() - 6 &&
                    n == game.size() && NameAt(game, 0, 4) == "GATG" && Word(game, 8) == n,
                "invalid VCS game data");
        return game;
    }

    tClimateData ExtractClimate(CISOReader& disc)
    {
        auto game = ReadGameData(disc);
        // The first 640 bytes are mutable sun and shadow caches, not colour tables.
        const Size p = Size(Word(game, 0xb4)) + 640, w = Word(game, 0xac);
        Require(p + 64 * 192 <= game.size() && w + 512 <= game.size(), "weather extent");
        tClimateData result;
        result.original.assign(game.begin() + p, game.begin() + p + 64 * 192);
        result.weather.assign(game.begin() + w, game.begin() + w + 512);
        Require(Hash256(result.original) == "d5df80db6b2be316ca5ec10132663364ab225b55d757f8d6862e378fcf4900cd" &&
                    Hash256(result.weather) == "27ed84049c64a5e047f2b437a1da2f7180e809e56a1cb8a8791b29e537bfc366",
                "VCS weather tables mismatch");
        auto exe = disc.Find("SLUS_215.90");
        Require(exe.size >= 0x38b118, "wind table extent");
        auto wind = disc.Read({exe.at + 0x38b0f8, 32});
        Require(Hash256(wind) == "d8b55cf2fc46d6037e7fcf18a7c0d5d4a5e9c24ddc0ffd32046be6432efb6059",
                "wind table mismatch");
        result.weather.insert(result.weather.end(), wind.begin(), wind.end());
        const char* names[] = {"SUNNY",      "CLOUDY",    "RAINY",        "FOGGY",
                               "EXTRASUNNY", "HURRICANE", "EXTRACOLOURS", "ULTRASUNNY"};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(9) << "// VCS SLUS-21590, 24 hours per weather, PC column order\r\n"
            << "// Amb AmbObj AmbBL AmbObjBL Dir SkyTop SkyBot SunCore SunCorona SunSz SprSz SprBght Shadow "
               "LightShadow PoleShadow FarClip FogStart RadLimit RadIntensity LightGround LowCloud TopCloud "
               "BottomCloud Blur Water BlurStrength BlurOffset\r\n";
        for (int weather = 0; weather < 8; weather++)
        {
            out << "// " << names[weather] << "\r\n";
            for (int hour = 0; hour < 24; hour++)
            {
                int index = hour * 8 + weather;
                std::array<double, 56> values{};
                size_t cursor = p;
                for (int i = 0; i < 56; i++)
                {
                    if (i >= 54)
                    {
                        values[i] = std::bit_cast<float>(Word(game, cursor + index * 4));
                        cursor += 192 * 4;
                    }
                    else if (i == 33 || i == 34)
                    {
                        int16_t dist;
                        memcpy(&dist, game.data() + cursor + 2 * index, 2);
                        values[i] = dist;
                        cursor += 192 * 2;
                    }
                    else
                    {
                        values[i] = game[cursor + index];
                        cursor += 192;
                        if ((i >= 27 && i <= 29) || i == 37)
                            values[i] /= 10;
                    }
                }
                // PC DAT stores the radiosity limit before the intensity.
                std::swap(values[35], values[36]);
                for (int i = 0; i < 56; i++)
                    out << (i ? "\t" : "") << values[i];
                out << "\r\n";
            }
        }
        result.dat = out.str();
        return result;
    }
} // namespace vcs::install

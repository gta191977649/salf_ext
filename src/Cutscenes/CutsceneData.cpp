#include "Cutscenes/CutsceneData.h"
namespace stories
{
    std::string CCutsceneData::Member(const fs::path& anim, const std::string& name)
    {
        std::ifstream dir(anim / "cuts.dir", std::ios::binary);
        u32 start, sectors;
        char key[24];
        while (dir.read((char*)&start, 4) && dir.read((char*)&sectors, 4) && dir.read(key, 24))
        {
            if (_strnicmp(key, name.c_str(), 24))
                continue;
            Require(sectors && sectors <= 8192, "invalid cuts.dir size");
            std::ifstream img(anim / "cuts.img", std::ios::binary);
            std::string bytes(sectors * 2048, '\0');
            Require(img.seekg(start * 2048ull) && img.read(bytes.data(), bytes.size()), "truncated cuts.img");
            return bytes;
        }
        throw std::runtime_error("missing cuts.img entry " + name);
    }

    void CCutsceneData::ReadClips(const std::string& bytes)
    {
        size_t pos = 0, limit = bytes.size();
        auto chunk = [&](const char* id)
        {
            Require(pos + 8 <= limit && !memcmp(bytes.data() + pos, id, 4), "invalid cutscene IFP chunk");
            u32 size;
            memcpy(&size, bytes.data() + pos + 4, 4);
            Require(size <= limit - pos - 8, "invalid cutscene IFP size");
            std::string_view data(bytes.data() + pos + 8, size);
            pos += 8 + ((size + 3) & ~3u);
            return data;
        };
        limit = 8 + chunk("ANPK").size();
        pos = 8;
        auto info = chunk("INFO");
        Require(info.size() >= 4, "missing cutscene IFP info");
        u32 count;
        memcpy(&count, info.data(), 4);
        Require(count && count <= 256, "invalid IFP animation count");
        for (u32 i = 0; i < count; i++)
        {
            auto text = chunk("NAME");
            Require(text.size() > 1 && text.size() <= 32 && !text.back(), "bad animation name");
            std::string name(text.data());
            for (auto& c : name)
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            Require(m_Clips.insert(name).second && !chunk("DGAN").empty(), "bad IFP animation");
        }
        Require(pos == limit, "invalid cutscene IFP length");
    }

    void CCutsceneData::ReadCut(std::string text)
    {
        text.resize(text.find('\0') == std::string::npos ? text.size() : text.find('\0'));
        std::istringstream all(text);
        std::string line, section;
        bool hasOrigin = false;
        while (std::getline(all, line))
        {
            std::istringstream row(line);
            row.imbue(std::locale::classic());
            std::string first;
            if (!(row >> first))
                continue;
            if (first == "end")
            {
                section.clear();
                continue;
            }
            if (section.empty())
            {
                section = first;
                continue;
            }
            if (section == "info" && first == "offset")
            {
                Require(bool(row >> m_aOrigin[0] >> m_aOrigin[1] >> m_aOrigin[2]), "invalid camera offset");
                hasOrigin = true;
            }
            if (section == "text")
            {
                Caption c;
                row.clear();
                row.seekg(0);
                Require(row >> c.start >> c.stop >> c.key && c.start < c.stop, "invalid caption");
                m_Captions.push_back(c);
            }
        }
        Require(hasOrigin, "missing cutscene origin");
    }

    void CCutsceneData::ReadCamera(std::string text)
    {
        for (char& c : text)
            if (c == ',' || c == 'f' || c == ';' || !c)
                c = ' ';
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        std::array<std::vector<Key>, 4> curves;
        for (int k = 0; k < 4; k++)
        {
            unsigned n;
            Require(in >> n && n >= 2 && n <= 4096, "invalid camera key count");
            auto& curve = curves[k];
            curve.resize(n);
            for (unsigned i = 0; i < n; i++)
            {
                for (int j = 0; j < (k < 2 ? 4 : 10); j++)
                {
                    float x;
                    Require(in >> x && std::isfinite(x), "bad cutscene camera value");
                    curve[i][j] = x;
                }
                Require(!i || curve[i][0] >= curve[i - 1][0], "camera keys out of order");
            }
        }
        double length = curves[2].back()[0];
        Require(length > 0 && length < 600, "bad camera duration");
        m_Frames.resize(size_t(std::round(length * 60)) + 1);
        m_ShotStarts.assign(m_Frames.size(), false);
        for (int k = 0; k < 4; k++)
        {
            auto& curve = curves[k];
            const int width = k < 2 ? 1 : 3, base = k < 2 ? 7 - k : (k - 2) * 3;
            size_t i = 1;
            for (unsigned p = 0; p < m_Frames.size(); p++)
            {
                double t = p + 1 == m_Frames.size() ? length : p / 60.;
                while (i + 1 < curve.size() && (t >= curve[i][0] || curve[i][0] - curve[i - 1][0] < .076))
                {
                    // Short, paired DAT keys separate shots. Never interpolate
                    // between the outgoing and incoming camera poses.
                    if (curve[i][0] - curve[i - 1][0] < .076)
                        m_ShotStarts[p] = true;
                    i++;
                }
                auto& a = curve[i - 1];
                auto& b = curve[i];
                double dt = b[0] - a[0], f = dt > 0 ? std::clamp((t - a[0]) / dt, 0., 1.) : 1., u = 1 - f;
                bool linear = std::equal(a.begin() + 1, a.begin() + 1 + width, a.begin() + 1 + 2 * width);
                for (int j = 1; j <= width; j++)
                {
                    double v = linear ? u * a[j] + f * b[j]
                                      : u * u * u * a[j] + 3 * f * u * u * a[j + 2 * width] +
                                            3 * f * f * u * b[j + width] + f * f * f * b[j];
                    m_Frames[p][base + j - 1] = float(v + (k < 2 ? 0 : m_aOrigin[j - 1]));
                }
            }
        }
    }

    CCutsceneData::CCutsceneData(const fs::path& anim, const std::string& key)
    {
        ReadCut(Member(anim, key + ".CUT"));
        ReadClips(Member(anim, key + ".IFP"));
        ReadCamera(Member(anim, key + ".DAT"));
    }
} // namespace stories

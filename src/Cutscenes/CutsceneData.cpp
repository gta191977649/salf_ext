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

    CCutsceneData::tKeyFrame CCutsceneData::tTrack::Sample(float seconds) const
    {
        // LCS advances in file order while the remaining delta is nonpositive.
        // Some ANPK tracks contain a short backwards step. The first future
        // key still wins, and its immediate predecessor supplies the start pose.
        const auto next = ordered
                              ? std::upper_bound(keys.begin(), keys.end(), seconds,
                                                 [](float t, const tKeyFrame& k) { return t < k.seconds; })
                              : std::find_if(keys.begin(), keys.end(),
                                             [seconds](const tKeyFrame& k) { return k.seconds > seconds; });
        if (next == keys.begin())
            return keys.front();
        if (next == keys.end())
            return keys.back();
        const auto& a = next[-1];
        const auto& b = *next;
        const float u = (seconds - a.seconds) / (b.seconds - a.seconds);
        tKeyFrame result{{}, a.position + (b.position - a.position) * u, seconds};
        float dot = 0;
        for (unsigned i = 0; i < 4; i++)
            dot += a.rotation[i] * b.rotation[i];
        float left = 1 - u, right = u;
        if (std::abs(dot) < .9995f)
        {
            const auto angle = std::acos(std::abs(dot));
            left = std::sin(left * angle) / std::sin(angle);
            right = std::sin(right * angle) / std::sin(angle);
        }
        if (dot < 0)
            right = -right;
        float length = 0;
        for (unsigned i = 0; i < 4; i++)
        {
            auto& q = result.rotation[i];
            q = left * a.rotation[i] + right * b.rotation[i];
            length += q * q;
        }
        for (auto& q : result.rotation)
            q /= std::sqrt(length);
        return result;
    }

    CVector CCutsceneData::tTrack::LocalPosition(const tKeyFrame& key, CVector reset, bool skinned,
                                                 bool extract) const
    {
        // LCS extracts root motion into the clump. Rigid child translations
        // are relative to the DFF frame, while skin tracks replace the bind translation.
        if (extract || !translated)
            return reset;
        return skinned ? key.position : reset + key.position;
    }

    bool CCutsceneData::MatchesRigidChild(const tTracks& tracks, const std::string& child)
    {
        // Some rigid DFFs keep the cutscene prefix on the mesh while the
        // matching IFP omits it. Both translated frames must remain distinct.
        return tracks.size() == 2 && tracks[0].translated && tracks[1].translated && tracks[0].tag < 0 &&
               tracks[1].tag < 0 && !_stricmp(tracks[0].name.c_str(), "DummyRoot") && !tracks[1].name.empty() &&
               !_strnicmp(child.c_str(), "cs", 2) && !_stricmp(child.c_str() + 2, tracks[1].name.c_str());
    }

    bool CCutsceneData::MatchesRigidClump(const tTracks& tracks, const std::string& child)
    {
        if (tracks.size() < 2 || !tracks.front().translated || tracks.front().tag >= 0 ||
            _stricmp(tracks.front().name.c_str(), "DummyRoot") || !_stricmp(child.c_str(), "DummyRoot"))
            return false;
        // A single rigid mesh can carry a clip authored with separate
        // moving parts. Only the named mesh has a frame for local rotation.
        int matches = 0;
        for (size_t i = 1; i < tracks.size(); ++i)
        {
            if (tracks[i].translated || tracks[i].tag >= 0)
                return false;
            if (!_stricmp(tracks[i].name.c_str(), child.c_str()))
                ++matches;
        }
        return matches == 1;
    }

    void CCutsceneData::ReadClips(const std::string& bytes, bool tracks)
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
            auto [clip, added] = m_Clips.try_emplace(name);
            auto group = chunk("DGAN");
            Require(added && !group.empty(), "bad IFP animation");
            if (!tracks)
                continue;
            const auto end = pos, outerLimit = limit;
            pos = group.data() - bytes.data();
            limit = pos + group.size();
            auto header = chunk("INFO");
            u32 bones;
            Require(header.size() >= 4, "invalid clip header");
            memcpy(&bones, header.data(), 4);
            Require(bones && bones <= 512, "invalid clip bone count");
            for (u32 bone = 0; bone < bones; ++bone)
            {
                auto node = chunk("CPAN");
                const auto afterNode = pos, groupLimit = limit;
                pos = node.data() - bytes.data();
                limit = pos + node.size();
                const auto anim = chunk("ANIM");
                Require(anim.size() == 44 || anim.size() == 40, "invalid animation node");
                u32 frames;
                memcpy(&frames, anim.data() + 28, 4);
                if (frames)
                {
                    auto& track = clip->second.emplace_back();
                    track.name = anim.substr(0, std::min<size_t>(24, anim.find(char(0))));
                    if (anim.size() == 44)
                        memcpy(&track.tag, anim.data() + 40, 4);
                    Require(pos + 8 <= limit, "missing animation keys");
                    track.translated = !memcmp(bytes.data() + pos, "KRT0", 4);
                    const auto keys = chunk(track.translated ? "KRT0" : "KR00");
                    const size_t stride = track.translated ? 32 : 20;
                    Require(frames <= 65536 && keys.size() == frames * stride, "invalid animation track size");
                    float previous = -1;
                    for (u32 key = 0; key < frames; ++key)
                    {
                        auto& sample = track.keys.emplace_back();
                        const char* src = keys.data() + key * stride;
                        memcpy(sample.rotation.data(), src, 16);
                        float norm = 0;
                        for (float v : sample.rotation)
                            norm += v * v;
                        Require(std::isfinite(norm) && norm > 1.e-8f, "invalid animation rotation");
                        // ANPK stores the inverse of the RenderWare frame rotation.
                        for (unsigned axis = 0; axis < 4; ++axis)
                            sample.rotation[axis] *= (axis == 3 ? 1.f : -1.f) / std::sqrt(norm);
                        if (track.translated)
                            memcpy(&sample.position, src + 16, 12);
                        memcpy(&sample.seconds, src + stride - 4, 4);
                        Require(std::isfinite(sample.seconds) && sample.seconds >= 0.f &&
                                    std::isfinite(sample.position.GetLength()),
                                "invalid animation sample");
                        track.ordered &= sample.seconds >= previous;
                        previous = sample.seconds;
                    }
                }
                Require(pos == limit, "trailing animation keys");
                pos = afterNode;
                limit = groupLimit;
            }
            Require(pos == limit && !clip->second.empty(), "incomplete animation clip");
            pos = end;
            limit = outerLimit;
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
            if (section == "model")
            {
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream fields(line);
                int group;
                tCastEntry entry;
                if (fields >> group >> entry.name >> entry.clip)
                    m_Cast.push_back(std::move(entry));
            }
            if (section == "info" && first == "offset")
            {
                Require(bool(row >> m_aOrigin[0] >> m_aOrigin[1] >> m_aOrigin[2]), "invalid camera offset");
                hasOrigin = true;
            }
            if (section == "text")
            {
                Caption c;
                if (line.find_first_not_of(" \t0123456789") == line.find(',') &&
                    line.find(',') != std::string::npos)
                {
                    std::replace(line.begin(), line.end(), ',', ' ');
                    std::istringstream caption(line);
                    Require(bool(caption >> c.start >> c.stop >> c.key), "invalid caption");
                    c.stop += c.start;
                }
                else
                {
                    row.clear();
                    row.seekg(0);
                    Require(bool(row >> c.start >> c.stop >> c.key), "invalid caption");
                }
                Require(c.start < c.stop, "invalid caption timing");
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

    CCutsceneData::CCutsceneData(const fs::path& anim, const std::string& key, bool tracks)
    {
        ReadCut(Member(anim, key + ".CUT"));
        ReadClips(Member(anim, key + ".IFP"), tracks);
        ReadCamera(Member(anim, key + ".DAT"));
    }
} // namespace stories

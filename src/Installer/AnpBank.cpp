#include "Installer/AnpBank.h"
#include "Installer/CutsceneConverter.h"
#include "Installer/TextureConverter.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace stories::install
{
    namespace motion
    {
        double Dot(const tRotation& a, const tRotation& b)
        {
            return std::inner_product(a.begin(), a.end(), b.begin(), 0.);
        }

        tRotation Unit(tRotation q)
        {
            const double norm = std::sqrt(Dot(q, q));
            Require(norm > 0 && std::isfinite(norm), "Invalid rotation key");
            const double scale = 1 / norm;
            for (auto& x : q)
                x *= scale;
            return q;
        }

        tRotation Rotate(const tRotation& parent, const tRotation& local)
        {
            const auto [x, y, z, w] = parent;
            const auto [a, b, c, d] = local;
            return Unit({w * a + x * d + y * c - z * b, w * b - x * c + y * d + z * a,
                         w * c + x * b - y * a + z * d, w * d - x * a - y * b - z * c});
        }

        tPosition Transform(const tMotionKey& parent, const tPosition& child)
        {
            const auto& q = parent.rotation;
            auto cross = [&](const tPosition& v) -> tPosition
            { return {q[1] * v[2] - q[2] * v[1], q[2] * v[0] - q[0] * v[2], q[0] * v[1] - q[1] * v[0]}; };
            const auto t = cross(child), u = cross(t);
            auto p = child;
            for (unsigned i = 0; i < 3; ++i)
                p[i] = parent.position[i] + child[i] + 2 * (q[3] * t[i] + u[i]);
            return p;
        }

        void WriteName(Bytes& data, const std::string& name)
        {
            Require(!name.empty() && name.size() <= 24, "Invalid ANP3 name");
            const auto at = data.size();
            data.resize(at + 24);
            memcpy(data.data() + at, name.data(), name.size());
        }

        void WriteShort(Bytes& data, double value)
        {
            const double n = std::nearbyint(value);
            Require(n >= -32768 && n <= 32767, "ANP3 key outside signed short range");
            Number(data, static_cast<uint16_t>(static_cast<int16_t>(n)), 2);
        }
    } // namespace motion

    using namespace motion;

    tMotionTrack tMotionTrack::Read(View source, u32 at, u32 count, bool translated, std::vector<double>* times)
    {
        const u32 stride = translated ? 16 : 10;
        Require(at && count && at <= source.size() && count <= (source.size() - at) / stride,
                "Truncated motion track");
        tMotionTrack result;
        result.translated = translated;
        result.keys.reserve(count);
        double elapsed = 0;
        for (u32 i = 0; i < count; ++i, at += stride)
        {
            const auto value = [&](u32 j)
            {
                uint16_t half;
                memcpy(&half, source.data() + at + 2 * j, 2);
                return double(cuts::Half(half));
            };
            const auto delta = value(4);
            Require(delta >= 0, "Negative motion key time");
            elapsed += delta;
            if (times)
                times->push_back(elapsed * 60);
            Require(elapsed * 60 < 32767.5, "Motion key outside ANP3 duration");
            tMotionKey key{int(std::nearbyint(elapsed * 60)), {value(0), value(1), value(2), value(3)}};
            const auto length = std::sqrt(Dot(key.rotation, key.rotation));
            Require(length > 0, "Empty animation rotation");
            for (auto& f : key.rotation)
                f /= length;
            if (translated)
                key.position = {value(5), value(6), value(7)};
            result.keys.push_back(key);
        }
        return result;
    }

    tMotionKey tMotionTrack::Sample(int tick, const tPosition& bind) const
    {
        Require(!keys.empty(), "Empty ANP3 sequence");
        const auto next =
            std::upper_bound(keys.begin(), keys.end(), tick, [](int t, const auto& key) { return t < key.tick; });
        const auto& a = next == keys.begin() ? keys.front() : *(next - 1);
        tMotionKey result{tick, a.rotation, translated ? a.position : bind};
        if (next == keys.begin() || next == keys.end() || a.tick == tick)
            return result;
        const double f = double(tick - a.tick) / (next->tick - a.tick);
        if (translated)
            for (unsigned i = 0; i < 3; ++i)
                result.position[i] += (next->position[i] - a.position[i]) * f;
        auto right = next->rotation;
        double dot = Dot(a.rotation, right);
        if (dot < 0)
        {
            for (auto& v : right)
                v = -v;
            dot = -dot;
        }
        if (dot > 0.9995)
        {
            for (unsigned i = 0; i < 4; ++i)
                result.rotation[i] += (right[i] - a.rotation[i]) * f;
            result.rotation = Unit(result.rotation);
        }
        else
        {
            const auto angle = std::acos(dot);
            const auto x = std::sin((1 - f) * angle) / std::sin(angle), y = std::sin(f * angle) / std::sin(angle);
            for (unsigned i = 0; i < 4; ++i)
                result.rotation[i] = x * a.rotation[i] + y * right[i];
        }
        return result;
    }

    void tMotionTrack::Reparent(const tMotionTrack& parent, int duration, const tPosition& parentBind,
                                const tPosition& bind)
    {
        Require(duration >= 0 && duration <= 32767, "Invalid animation duration");
        std::vector<tMotionKey> output;
        output.reserve(duration + 1);
        for (int tick = 0; tick <= duration; ++tick)
        {
            const auto base = parent.Sample(tick, parentBind);
            auto key = Sample(tick, bind);
            key.rotation = Rotate(base.rotation, key.rotation);
            if (translated || parent.translated)
                key.position = Transform(base, key.position);
            output.push_back(key);
        }
        translated |= parent.translated;
        keys = std::move(output);
    }

    Bytes CAnpBank::Encode(const std::string& block) const
    {
        Bytes out = AsBytes("ANP3");
        Number(out, 0);
        WriteName(out, block);
        Number(out, m_Clips.size());
        for (const auto& [name, tracks] : m_Clips)
        {
            WriteName(out, name);
            Number(out, tracks.size());
            u32 bytes = 0;
            for (const auto& [id, track] : tracks)
                bytes += track.keys.size() * (track.translated ? 16 : 10);
            Number(out, bytes);
            Number(out, 1);
            // Keep synthetic rest tracks after the original channel list.
            for (bool appended : {false, true})
                for (const auto& [id, track] : tracks)
                {
                    if (track.appended != appended)
                        continue;
                    WriteName(out, "bone_" + std::to_string(id));
                    Number(out, track.translated ? 4 : 3);
                    Number(out, track.keys.size());
                    Number(out, id);
                    tRotation prev{};
                    for (const auto& key : track.keys)
                    {
                        auto q = key.rotation;
                        if (Dot(prev, q) < 0)
                            for (auto& v : q)
                                v = -v;
                        for (const auto v : q)
                            WriteShort(out, v * 4096);
                        WriteShort(out, key.tick);
                        if (track.translated)
                            for (const auto v : key.position)
                                WriteShort(out, v * 1024);
                        prev = q;
                    }
                }
        }
        const u32 size = out.size() - 8;
        memcpy(out.data() + 4, &size, 4);
        return out;
    }
} // namespace stories::install

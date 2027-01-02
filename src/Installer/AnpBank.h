#pragma once
#include "Installer/IsoReader.h"
#include <array>

namespace stories::install
{
    using tRotation = std::array<double, 4>;
    using tPosition = std::array<double, 3>;
    using tBindPose = std::map<u32, tPosition>;

    struct tMotionKey
    {
        int tick;
        tRotation rotation;
        tPosition position{};
    };

    namespace motion
    {
        double Dot(const tRotation& a, const tRotation& b);
        tRotation Unit(tRotation q);
        tRotation Rotate(const tRotation& parent, const tRotation& local);
        tPosition Transform(const tMotionKey& parent, const tPosition& child);
    } // namespace motion

    struct tMotionTrack
    {
        bool translated = false;
        std::vector<tMotionKey> keys;
        bool appended = false;
        tMotionKey Sample(int tick, const tPosition& bind) const;
        static tMotionTrack Read(View source, u32 at, u32 count, bool translated,
                                 std::vector<double>* times = nullptr);
        void Reparent(const tMotionTrack& parent, int duration, const tPosition& parentBind,
                      const tPosition& bind);
    };

    class CAnpBank
    {
    public:
        using Tracks = std::map<u32, tMotionTrack>;
        std::map<std::string, Tracks> m_Clips;
        Bytes Encode(const std::string& block) const;
    };
} // namespace stories::install

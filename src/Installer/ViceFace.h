#pragma once
#include "Installer/AnpBank.h"

namespace stories::install
{
    struct tViceTrack
    {
        std::vector<double> times;
        tMotionTrack motion;
        tMotionKey Sample(double tick, const tPosition& rest = {}, bool linear = false) const;
    };
    using tViceTracks = std::map<u32, tViceTrack>;
    class CViceFace
    {
    public:
        static void Bake(View model, Bytes& mesh, tViceTracks& tracks, const fs::path& file, u32 frames,
                         const std::function<void()>& poll);
    };
} // namespace stories::install

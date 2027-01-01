#pragma once
#include "Audio/VehicleAudioEntity.h"
#include "Installer/SoundBank.h"

namespace stories
{
    class CModelInfo;

    class CVehicleAudio
    {
    public:
        static void Install();
        static void Open(const CModelInfo& models, const std::map<int, tVehicleAudio>& vehicles,
                         const install::tSoundBank& bank, unsigned bytes, std::istream& tuning, std::ostream& log);
        static void Close();
        static void Ferry(int handle, unsigned id, bool moving, bool arrived, int gate);
        static void ReleaseFerry(int handle);
        static void Train(int handle, bool lead, float speed);
        static int Sample(const u8* voice);
    };
} // namespace stories

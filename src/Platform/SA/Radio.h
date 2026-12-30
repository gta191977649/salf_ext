#pragma once
#include "Core/General.h"
namespace stories
{
    class CAERadioTrackManager;
    namespace sa
    {
        class CRadio
        {
        public:
            static void Install();
            static const char* StationNameForMenu(int slot);
            static bool IsOn();
            static void Register(CAERadioTrackManager* owner);
            static void Unregister(CAERadioTrackManager* owner);
            static void Start(CAERadioTrackManager& owner);
            static void Stop(CAERadioTrackManager& owner);
            static int Time(const CAERadioTrackManager& owner);
        };
    } // namespace sa
} // namespace stories

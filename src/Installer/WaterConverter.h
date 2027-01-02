#pragma once
#include "Installer/IsoReader.h"
#include "Core/Story.h"

namespace stories::install
{
    Bytes ConvertWater(View game, eStory story = eStory::VCS);
}

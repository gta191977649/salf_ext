#pragma once
#include "Audio/StoriesDecoder.h"
namespace stories::sa
{
    void* CreateRadioDecoder(std::shared_ptr<tRadioPlayback> source, int carrier);
}

#include "Platform/SA/Addresses.h"
#include "Streaming/Streaming.h"
namespace stories
{
    int CStreaming::StreamArchive(int id)
    {
        // Limit adjusters can relocate the streaming pool at startup.
        auto info = *reinterpret_cast<const u8* const*>(sa::addr::StreamingInfoArray);
        return info && id >= 0 ? int(info[id * 20 + 7]) : -1;
    }
} // namespace stories

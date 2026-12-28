#pragma once
#include <cstdint>
namespace vcs
{
    // The SA velocity callback needs a full-body animation on each ped.
    // A script association that can fade out on either blend or finish must
    // not evict the locomotion layer, even if it is also marked as looped.
    class CAnimBlendAssociation
    {
    public:
        enum eFlags : std::uint16_t
        {
            LOOPED = 0x02,
            REMOVE_ON_BLEND = 0x04,
            REMOVE_ON_FINISH = 0x08,
            PARTIAL = 0x10,
        };
        static constexpr std::uint16_t ToScriptFlags(unsigned source)
        {
            auto flags = source & (LOOPED | REMOVE_ON_BLEND | REMOVE_ON_FINISH | PARTIAL);
            if (flags & (REMOVE_ON_BLEND | REMOVE_ON_FINISH))
                flags |= PARTIAL;
            return static_cast<std::uint16_t>(flags);
        }
    };
} // namespace vcs

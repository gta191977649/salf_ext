#pragma once
#include <cstdint>
#include <cstddef>
namespace stories
{
    // SA 1.0 US x86 association fields used by the hierarchy playback API.
    struct tAnimBlendNode
    {
        float theta, invSinTheta;
        std::int16_t current, previous;
        float remaining;
        void* sequence;
        void* association;
    };
    static_assert(sizeof(tAnimBlendNode) == 0x18 && offsetof(tAnimBlendNode, sequence) == 0x10);

    struct tAssociationState
    {
        std::byte header[0xc];
        std::uint16_t nodeCount;
        std::int16_t group;
        tAnimBlendNode* nodes;
        void* hierarchy;
        float amount, delta, time, speed, step;
        std::uint16_t id, flags;
    };
    static_assert(offsetof(tAssociationState, nodes) == 0x10 && offsetof(tAssociationState, hierarchy) == 0x14);
    static_assert(offsetof(tAssociationState, delta) == 0x1c);
    static_assert(offsetof(tAssociationState, flags) == 0x2e);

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
} // namespace stories

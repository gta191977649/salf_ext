#pragma once
#include "Installer/AnpBank.h"

namespace stories::install
{
    class CPedSkin
    {
    public:
        struct tBone
        {
            u32 tag, flags;
        };
        // SA MAN node indices and hierarchy push/pop flags.
        static constexpr tBone Bones[] = {
            {0, 0},   {1, 0},   {2, 2},  {3, 2},  {4, 2},  {5, 2},  {8, 3},  {6, 3},  {7, 1},  {31, 2}, {32, 0},
            {33, 0},  {34, 0},  {35, 0}, {36, 1}, {21, 0}, {22, 0}, {23, 0}, {24, 0}, {25, 0}, {26, 1}, {302, 3},
            {301, 1}, {201, 1}, {41, 2}, {42, 0}, {43, 0}, {44, 1}, {51, 0}, {52, 0}, {53, 0}, {54, 1}};

    private:
        Bytes m_Frames;
        std::map<u32, u32> m_OldIndices;
        std::map<u32, u32> m_Slots;
        void BuildFrames(View list);
        Bytes Skin(View raw, u32 vertices) const;
        Bytes Rebuild(View source, u32 vertices, unsigned depth) const;

    public:
        tBindPose m_BindPose;
        Bytes Convert(View source);
    };
} // namespace stories::install

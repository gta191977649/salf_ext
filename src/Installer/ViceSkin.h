#pragma once
#include "Installer/AnpBank.h"

namespace stories::install
{
    // Affine column vectors. RW serializes the three axes first, then translation.
    struct tViceMatrix
    {
        double r[3][3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        tPosition p{};
        tPosition Apply(const tPosition& point, bool translate = true) const;
        tViceMatrix operator*(const tViceMatrix& local) const;
        tViceMatrix Inverse() const;
        static tViceMatrix Read(View data, size_t at, size_t stride);
        static tViceMatrix Rotation(tRotation q);
        tRotation Quaternion() const;
        void Write(Bytes& out, size_t at, size_t stride) const;
    };

    struct tViceRig
    {
        std::map<u32, u32> mapping;
        std::map<u32, tRotation> bind;
        tBindPose local;
        bool ped = false;
        u32 slot = 0;
    };

    struct tViceSkeleton
    {
        struct tFrame
        {
            int tag, parent;
            tViceMatrix local;
            View name;
        };
        std::vector<tFrame> frames;
        std::map<u32, u32> tags, slots;
        explicit tViceSkeleton(View model);
        int Parent(u32 tag) const;
    };

    class CViceSkin
    {
    public:
        static Bytes Pedestrian(Bytes model, View info, View palette, const tRotation& neutral);
        static Bytes Actor(View model, const tViceSkeleton& donor, const std::set<u32>& active, tViceRig& rig);
        static void CollapseFace(Bytes& model, const std::vector<u32>& selected);
        static double Radius(View model);
    };
} // namespace stories::install

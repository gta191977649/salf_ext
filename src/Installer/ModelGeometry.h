#pragma once
#include "Installer/ResourceDirectory.h"

namespace stories::install
{
    struct tModelGeometry
    {
        Bytes mesh, textures;
        u32 wheelId = 0;
        bool hasCollision = false;
        std::set<std::string> missingTextures;
    };

    // CPU-only conversion with a separate RW_NULL backend.
    class CModelGeometry
    {
        Bytes m_Resident;

    public:
        static bool HasGeometry(View model, u32 kind);
        static u32 CollisionSource(View game, u32 id);
        explicit CModelGeometry(View game);
        CModelGeometry(const CModelGeometry&) = delete;
        tModelGeometry Convert(View game, u32 id, Bytes model, View textures);
    };
} // namespace stories::install

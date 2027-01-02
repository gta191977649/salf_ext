#pragma once
#include <mutex>
#include "Installer/ResourceDirectory.h"

namespace rw
{
    struct TexDictionary;
}

namespace stories::install
{
    struct tModelGeometry
    {
        Bytes mesh, textures;
        u32 wheelId = 0;
        bool hasCollision = false;
        std::set<std::string> missingTextures;
    };

    // Scratch material names must only resolve within the model being converted.
    // The caller holds CModelGeometry::Mutex for the lifetime of this scope.
    class CModelTextureScope
    {
        rw::TexDictionary* m_Previous;
        rw::TexDictionary* m_Local;

    public:
        CModelTextureScope();
        ~CModelTextureScope();
        CModelTextureScope(const CModelTextureScope&) = delete;
        CModelTextureScope& operator=(const CModelTextureScope&) = delete;
    };

    // CPU-only conversion with a separate RW_NULL backend.
    class CModelGeometry
    {
        Bytes m_Resident;

    public:
        static std::mutex& Mutex();
        static int Initialise();
        static void Relocate(Bytes& image);
        tModelGeometry DecodeActor(Bytes model);
        static Bytes DecodeTextures(Bytes textures);
        static bool HasGeometry(View model, u32 kind);
        static u32 CollisionSource(View game, u32 id);
        explicit CModelGeometry(View game);
        CModelGeometry(const CModelGeometry&) = delete;
        tModelGeometry Convert(View game, u32 id, Bytes model, View textures);
    };
} // namespace stories::install

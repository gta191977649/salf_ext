#pragma once
#include "Streaming/ModelBindings.h"
#include "Streaming/HandlingDataMgr.h"
namespace stories
{
    class CGameResources
    {
    public:
        CGameResources(const fs::path& root, eStory game);
        CResourceManifest m_Manifest;
        CModelBindings m_Bindings;
        std::map<int, tHandlingData> m_Handling;
        std::array<float, 6> m_TyreLimits{};
        static void Activate(std::unique_ptr<CGameResources> session);
        static const CGameResources* Current();
        static const CGameResources& Active();
    };
    fs::path ResourcePath(const std::string& role);
    const char* AbsoluteResource(const std::string& role);
    const char* EngineResource(const std::string& role);
} // namespace stories

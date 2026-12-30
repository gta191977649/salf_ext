#include "Core/GameResources.h"
namespace stories
{
    static std::unique_ptr<CGameResources> session;

    CGameResources::CGameResources(const fs::path& root, eStory game)
        : m_Manifest(CResourceManifest::Load(root, game))
    {
        m_Bindings.Load(m_Manifest);
        m_Handling = CHandlingDataMgr::Load(m_Manifest.Get("HANDLING").absolute, game, root);
    }
    void CGameResources::Activate(std::unique_ptr<CGameResources> next)
    {
        session = std::move(next);
    }
    const CGameResources* CGameResources::Current()
    {
        return session.get();
    }
    const CGameResources& CGameResources::Active()
    {
        if (!session)
            throw std::runtime_error("Stories resources not mounted");
        return *session;
    }
    const char* AbsoluteResource(const std::string& role)
    {
        return CGameResources::Active().m_Manifest.Get(role).absolute.c_str();
    }
    const char* EngineResource(const std::string& role)
    {
        return CGameResources::Active().m_Manifest.Get(role).engine.c_str();
    }
    fs::path ResourcePath(const std::string& role)
    {
        return AbsoluteResource(role);
    }
} // namespace stories

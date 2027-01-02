#include "SaveGame/GenericGameStorage.h"
#include "Installer/PackageLocator.h"
namespace stories
{
    bool CGenericGameStorage::Probe(const char* flag)
    {
        return CFileMgr::HasArgument(" -stories-probe") && CFileMgr::HasArgument(flag);
    }

    const fs::path& CGenericGameStorage::Directory()
    {
        static const fs::path user = CFileMgr::Profile;
        static const fs::path scratch = CFileMgr::Regression;
        static const fs::path liberty = fs::path(CFileMgr::Build) / "lcs-save-regression";
        if (!Probe(" -stories-save-"))
            return user;
        return Probe(" -stories-lcs-story") ? liberty : scratch;
    }

    void CGenericGameStorage::Validate(const Bytes& bytes, eStory game)
    {
        scm::CScriptImage im;
        auto root = install::CPackageLocator::Find(CFileMgr::Lab, game);
        const auto manifest = CResourceManifest::Load(root, game);
        im.LoadFiles(manifest.Get("MAIN_SCM").absolute, manifest.Get("MISSION_INDEX").absolute, true, game);
        auto vm = std::make_unique<scm::CScriptVM>(im);
        save::Unpack(bytes, vm.get(), game);
    }
} // namespace stories

#include "SaveGame/GenericGameStorage.h"
namespace vcs
{
    bool CGenericGameStorage::Probe(const char* flag)
    {
        return CFileMgr::HasArgument(" -vcs-probe") && CFileMgr::HasArgument(flag);
    }

    const fs::path& CGenericGameStorage::Directory()
    {
        static const fs::path user = CFileMgr::Profile;
        static const fs::path scratch = CFileMgr::Regression;
        return Probe(" -vcs-save-") ? scratch : user;
    }

    void CGenericGameStorage::Validate(const Bytes& bytes)
    {
        CScriptImage im;
        im.Load(fs::path(rootDir) / "data", true);
        auto vm = std::make_unique<CScriptVM>(im);
        save::Unpack(bytes, vm.get());
    }
} // namespace vcs

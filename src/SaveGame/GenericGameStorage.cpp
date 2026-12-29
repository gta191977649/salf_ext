#include "SaveGame/GenericGameStorage.h"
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
        return Probe(" -stories-save-") ? scratch : user;
    }

    void CGenericGameStorage::Validate(const Bytes& bytes)
    {
        scm::CScriptImage im;
        im.Load(fs::path(rootDir) / "data", true);
        auto vm = std::make_unique<scm::CScriptVM>(im);
        save::Unpack(bytes, vm.get());
    }
} // namespace stories

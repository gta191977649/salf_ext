#include "Core/FileMgr.h"
#include <windows.h>
#include <cstring>
namespace vcs
{
    bool CFileMgr::HasArgument(const char* flag)
    {
        return std::strstr(GetCommandLineA(), flag) != nullptr;
    }
} // namespace vcs

#include "Core/FileMgr.h"
#include <windows.h>
#include <cstring>
namespace stories
{
    bool CFileMgr::HasArgument(const char* flag)
    {
        return std::strstr(GetCommandLineA(), flag) != nullptr;
    }
} // namespace stories

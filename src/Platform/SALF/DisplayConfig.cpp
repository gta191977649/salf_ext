#include "Core/FileMgr.h"
#include <cstdio>
#include <cstring>

namespace
{
    // The root ASI loads before scripts/SALF.asi rebuilds its flat INI.
    int ReadYPbPr()
    {
        auto* file = std::fopen(VCS_LAB_ROOT "\\scripts\\SALF.ini", "r");
        if (!file)
            return -1;
        char line[1024];
        int value = -1;
        while (std::fgets(line, sizeof(line), file))
        {
            char key[32];
            int setting;
            if (std::sscanf(line, " %31[^ =\t] = %d", key, &setting) == 2 && !_stricmp(key, "VCS.YPbPr"))
                value = setting != 0;
        }
        std::fclose(file);
        return value;
    }

    const int initial = ReadYPbPr();
} // namespace

extern "C" __declspec(dllexport) int VcsDisplaySetting(bool startup)
{
    return startup ? initial : ReadYPbPr();
}

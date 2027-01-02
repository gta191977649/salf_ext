#pragma once
namespace stories
{
// Sandbox defaults. The verified player host resolves its own installation at attachment.
#define VCS_LAB_ROOT "D:\\dev\\salf_ext\\build\\sandbox"
    class CFileMgr
    {
    public:
        // Selected once during host attachment, before any game files are opened.
        static inline const char* Build = R"(D:\dev\salf_ext\build)";
        static inline const char* Lab = VCS_LAB_ROOT;
        static inline const char* Profile = VCS_LAB_ROOT "\\userfiles";
        static inline const char* Regression = R"(D:\dev\salf_ext\build\save-regression)";
        static inline bool MultiInstance = false;
        static bool HasArgument(const char* flag);
    };
} // namespace stories

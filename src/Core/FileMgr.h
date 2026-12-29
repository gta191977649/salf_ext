#pragma once
namespace stories
{
// Runtime paths intentionally remain confined to the single-player lab.
#define VCS_LAB_ROOT "D:\\dev\\salf_ext\\build\\sandbox"
    class CFileMgr
    {
    public:
        static constexpr const char* Build = R"(D:\dev\salf_ext\build)";
        static constexpr const char* Lab = VCS_LAB_ROOT;
        static constexpr const char* Game = VCS_LAB_ROOT "\\update\\gtavcs";
        static constexpr const char* LcsGame = VCS_LAB_ROOT "\\update\\gtalcs";
        static constexpr char Profile[] = VCS_LAB_ROOT "\\userfiles";
        static constexpr const char* Regression = R"(D:\dev\salf_ext\build\save-regression)";
        static bool HasArgument(const char* flag);
    };
    inline constexpr auto rootDir = CFileMgr::Game;
} // namespace stories

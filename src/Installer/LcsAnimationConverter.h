#pragma once
#include "Installer/AnpBank.h"
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsAnimationConverter
    {
        CISOReader& m_Disc;
        CGameInstaller& m_Task;
        tBindPose m_Bind;
        std::map<fs::path, std::string> m_Rows;
        Bytes m_Unbound;
        std::string m_Index;

        void Write(const std::string& name, const Bytes& data);
        void ReadClip(View data, u32 tree, CAnpBank& bank);
        void Blocks();
        void Scenes();

    public:
        CLcsAnimationConverter(CISOReader& disc, CGameInstaller& task, tBindPose bind);
        std::string Convert();
    };
} // namespace stories::install

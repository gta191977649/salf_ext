#pragma once
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
namespace stories::host::setup
{
    using MenuCallback = void(__thiscall*)(void*);
    extern MenuCallback startProcess, pauseProcess, startDraw, pauseDraw;
    extern bool confirming, fromPause;
    extern unsigned mapProbe;
    extern bool reloadProbe;
    extern int vcsRow, lcsRow;
    void SnapMenu(unsigned id);
    void Inspect();
    void Hook();
    bool Down(int);
    void __fastcall OnOption(void*, void*, int, bool*, int);
    inline auto menu = reinterpret_cast<unsigned char*>(sa::addr::FrontEndMenuManager);
    inline auto& screen = menu[0x15d];
    inline auto& row = *reinterpret_cast<int*>(menu + 0x54);

} // namespace stories::host::setup

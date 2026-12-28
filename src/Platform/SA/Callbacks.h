#pragma once
#include <windows.h>
#include <d3d9.h>
extern "C" void VcsSessionEnd(bool reuseWorld = false);
extern "C" bool VcsPauseDisabled();
extern "C" void VcsTick(unsigned ms);
extern "C" void VcsUpdateCutscene();
extern "C" void VcsLighting(bool after);
extern "C" void VcsDraw(IDirect3DDevice9*);
extern "C" void VcsKey(unsigned);
extern "C" void VcsStation();
extern "C" bool VcsInput(unsigned, unsigned);
extern "C" void VcsSnapshot(unsigned);
extern "C" void VcsTestMessage(UINT, WPARAM);
extern "C" void VcsProbe(unsigned, bool, bool, unsigned);
extern "C" void VcsMissionPad();
extern "C" void VcsEntrances();
extern "C" const char* VcsClimatePath();
extern "C" const char* VcsSource(const char* name);

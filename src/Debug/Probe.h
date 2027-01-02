#pragma once
#include "Platform/SA/Callbacks.h"
#include <iosfwd>
namespace stories::scm
{
    class CScriptImage;
}
namespace stories
{
    class CCutsceneMgr;
    struct tMissionDisplay;
}
namespace stories::host::probe
{
    void TestScriptCommands(const scm::CScriptImage& image, std::ostream& log);
    void DiagnosticInput(bool& esc, bool& f10);
    void RepeatDiagnostic();
    void TraceAnimation(const CCutsceneMgr&);
    void TraceWheels(int handle, unsigned ms);
    void TestTrails(unsigned frame);
    bool SampleMissionDisplay(tMissionDisplay& display);
    bool MessageInput(unsigned frames, bool disclaimer);
    void TestTitleSwitch(bool pause);
    void TestHost(bool inGame);
    extern bool enabled, nativeReference;
    extern unsigned requested;
    void Capture(IDirect3DSurface9*, IDirect3DDevice9*);
    void Install();
    void Pad();
} // namespace stories::host::probe

#include "Debug/Console.h"
#include "Debug/FrameCounter.h"
#include <iostream>
#include <stdexcept>

using namespace vcs;

static void Check(bool ok, const char* reason)
{
    if (!ok)
        throw std::runtime_error(reason);
}

static void History(bool quick)
{
    auto& io = ImGui::GetIO();
    CDebugConsole console;
    auto& history = console.System().History();
    const auto frame = [&]
    {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({640, 220});
        ImGui::Begin(quick ? "quick" : "full");
        if (quick)
            console.QuickInput();
        else
            console.EditLine(false);
        ImGui::End();
        ImGui::Render();
    };
    const auto press = [&](ImGuiKey key)
    {
        io.AddKeyEvent(key, true);
        for (int i = 0; i < 120; ++i)
            frame();
        io.AddKeyEvent(key, false);
        frame();
    };
    auto& cursor = quick ? console.m_QuickHistory : console.m_FullHistory;
    frame();
    frame();
    press(ImGuiKey_UpArrow);
    Check(cursor.distance == 0, "empty history moved");
    io.AddInputCharactersUTF8("draft");
    frame();
    for (unsigned i = 0; i < 500; ++i)
        history.PushBack("command_" + std::to_string(i));
    press(ImGuiKey_UpArrow);
    Check(cursor.distance == 1 && cursor.draft == "draft", "up skipped latest or repeated");
    Check(quick ? console.m_QuickBuffer == "command_499" : history.GetNew() == "command_499", "latest command");
    press(ImGuiKey_UpArrow);
    Check(cursor.distance == 2 && (!quick || console.m_QuickBuffer == "command_498"), "second up");
    press(ImGuiKey_DownArrow);
    Check(cursor.distance == 1, "down repeated");
    press(ImGuiKey_DownArrow);
    Check(cursor.distance == 0 && (!quick || console.m_QuickBuffer == "draft"), "draft lost");
}

int main()
try
{
    CFrameCounter fps;
    for (unsigned i = 0; i <= 60; ++i)
        Check(fps.Sample(1000 + (i * 1000 + 60) / 120) == (i < 60 ? 0 : 120), "frame sampling");
    Check(!fps.Sample(5000), "stale fps after pause");
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = {1280.f, 720.f};
    io.DeltaTime = 1.f / 120.f;
    unsigned char* pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    History(true);
    History(false);
    ImGui::DestroyContext();
    std::cout << "Verified T and F10 command history at 120 FPS, key holds, drafts and FPS sampling\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << "\n";
    return 1;
}

#include "Debug/Console.h"
#include "Debug/FrameCounter.h"
#include <iostream>
#include <stdexcept>

using namespace stories;

static void Check(bool ok, const char* reason)
{
    if (!ok)
        throw std::runtime_error(reason);
}

static void History(bool quick)
{
    auto& io = ImGui::GetIO();
    debug::CDebugConsole console;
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

    console.System().RegisterCommand("car", "Spawn", [](const csys::String&) {}, csys::Arg<csys::String>("name"));
    console.System().RegisterCommand("kill", "Test", [](const csys::String&) {}, csys::Arg<csys::String>("enemy"));
    console.System().RegisterCommand("stats", "Stats", [] {});
    console.System().RegisterCommand("strict", "Strict", [] {});
    console.m_Vehicles = {{"sabre", 272}, {"sanchez", 205}, {"pcj600", 212}, {"infernus", 270},
                          {"phoenix", 256}, {"pheonix", 256}, {"speeder", 215}, {"speeder2", 185}};
    using Names = std::vector<std::string>;
    for (const auto* query : {"INF", "fern", "nus", "IN-F_R NS", "inferuns", "infernuz", "infernnus", "infrnus"})
        Check(console.FindVehicles(query) == Names{"infernus"}, query);
    Check(console.FindVehicles("speeder") == Names{"speeder", "speeder2"}, "exact name must rank first");
    Check(console.FindVehicles("nix").size() == 1 && console.FindVehicles("").size() == 7, "duplicate aliases");
    Check(console.FindVehicles("phoenix") == Names{"phoenix"}, "exact alias");
    Check(console.FindVehicles("___").empty() && console.FindVehicles("zzzzzz").empty(), "invalid search");
    const auto text = [&]() -> std::string
    {
        if (quick)
            return console.m_QuickBuffer;
        // Read the active full editor through the shared draft history.
        press(ImGuiKey_UpArrow);
        const auto result = cursor.draft;
        press(ImGuiKey_DownArrow);
        return result;
    };
    const auto type = [&](const char* chars)
    {
        io.AddInputCharactersUTF8(chars);
        frame();
        frame();
    };
    const auto erase = [&]
    {
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        press(ImGuiKey_A);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frame();
        press(ImGuiKey_Backspace);
    };
    erase();
    type("ki");
    press(ImGuiKey_Tab);
    Check(text() == "kill ", "kill command completion");
    type("en");
    press(ImGuiKey_Tab);
    Check(text() == "kill enemy", "enemy argument completion");
    erase();
    type("ca");
    press(ImGuiKey_Tab);
    Check(text() == "car ", "unique command or argument separator");
    type("PCJ-");
    press(ImGuiKey_Tab);
    Check(text() == "car pcj600", "vehicle completion");
    erase();
    type("st");
    press(ImGuiKey_Tab);
    Check(console.m_CompletedLine == "stats", "held Tab repeated");
    press(ImGuiKey_Tab);
    Check(text() == "strict", "command cycling");
    erase();
    type("car fern");
    Check(console.m_Matches == Names{"infernus"}, "missing live fragment preview");
    press(ImGuiKey_Tab);
    Check(text() == "car infernus", "fragment completion");
    erase();
    type("car sanhcez");
    press(ImGuiKey_Tab);
    Check(text() == "car sanchez", "transposition completion");
    erase();
    type("car sa");
    Check(console.m_Matches == Names{"sabre", "sanchez"}, "ambiguous vehicle preview");
    press(ImGuiKey_Tab);
    press(ImGuiKey_Tab);
    Check(text() == "car sanchez", "vehicle cycling");
    erase();
    type("car invalid");
    press(ImGuiKey_Tab);
    Check(text() == "car invalid", "unknown vehicle changed");
    erase();
    type("help ca");
    press(ImGuiKey_Tab);
    Check(text() == "help car", "help completion");
}

int main()
try
{
    debug::CFrameCounter fps;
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
    std::cout << "Verified T and F10 fuzzy vehicle search, command completion and history at 120 FPS, key holds, drafts and FPS sampling\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << "\n";
    return 1;
}

#include "Scripts/Script.h"
#include <iostream>
using namespace stories;
int main(int argc, char** argv)
try
{
    scm::CScriptImage im;
    auto story = eStory::VCS;
    if (argc >= 2 && std::string_view(argv[1]) == "--title")
    {
        Require(argc >= 3, "expected --title vcs or --title lcs");
        const std::string_view title(argv[2]);
        Require(title == "vcs" || title == "lcs", "invalid story");
        story = title == "lcs" ? eStory::LCS : eStory::VCS;
        argc -= 2;
        argv += 2;
    }
    std::string mode = argc > 1 ? argv[1] : "strict";
    if (mode == "catalog")
    {
        auto& format = scm::GetScriptFormat(story);
        for (size_t id = 0; id < format.commands.size(); ++id)
        {
            const auto& item = format.commands[id];
            if (!item.name.empty() || item.arity != -2)
                std::cout << std::hex << std::setw(4) << std::setfill('0') << id << std::dec << '\t'
                          << item.name << '\t' << int(item.arity) << '\t' << scm::Route(item.operation) << '\n';
        }
        return 0;
    }
    im.Load(argc >= 3 ? argv[2] : (story == eStory::LCS ? "build/disc/lcs" : "build/disc"), false, story);
    if (mode == "verify")
    {
        std::cout << im.Profile().release << " entry=" << std::hex << im.m_nEntry << std::dec
                  << " segments=" << im.m_Offsets.size() - 1 << " sha256=" << im.m_Checksum << '\n';
        return 0;
    }
    if (mode == "scan")
    {
        scm::CScriptVM vm(im);
        const bool all = argc > 3 && std::string(argv[3]) == "all";
        const int selected = argc > 3 && !all ? std::stoi(argv[3]) : -2;
        size_t total = 0;
        const int segments = int(im.m_Offsets.size()) - 1;
        for (int id = -1; id < segments; id++)
        {
            scm::CRunningScript t;
            t.m_nMissionId = id;
            t.m_nCurrentIP = id == -1 ? (all ? 0 : im.m_nEntry) : im.m_Offsets[id];
            u32 end = im.m_Offsets[id + 1];
            size_t count = 0;
            while (t.m_nCurrentIP < end)
            {
                try
                {
                    auto d = vm.ReadCommand(t);
                    if (all || selected == id)
                        std::cout << Describe(t, d) << "\n";
                    // The full inventory also includes the executable jumps over the SCM header tables.
                    if (id == -1 && t.m_nCurrentIP < im.m_nEntry)
                    {
                        Require(d.operation == scm::eOperation::Jump, "unexpected SCM header instruction");
                        const auto target = u32(d.args.at(0).AsInt());
                        Require(target >= d.next && target <= im.m_nEntry, "invalid SCM header jump");
                        t.m_nCurrentIP = target;
                    }
                    else
                        t.m_nCurrentIP = d.next;
                    count++;
                }
                catch (const std::exception& e)
                {
                    std::cerr << id << " ip=0x" << std::hex << t.m_nCurrentIP << " " << e.what() << "\n";
                    return 1;
                }
            }
            Require(t.m_nCurrentIP == end, "crossed segment boundary");
            total += count;
        }
        std::cerr << total << " instructions scanned; " << segments << " mission segments\n";
        return 0;
    }
    Require(mode == "strict" || mode == "audit", "expected strict, audit or scan");
    scm::CTheScripts run(im, std::cout, mode == "audit" ? scm::eScriptMode::Exploration : scm::eScriptMode::Strict);
    try
    {
        for (int i = 0; i < (argc > 3 ? std::stoi(argv[3]) : 300) && !run.m_bEnded; i++)
            run.Process(33);
    }
    catch (...)
    {
        run.PrintReport();
        throw;
    }
    run.PrintReport();
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << "\n";
    return 1;
}

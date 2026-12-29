#include <windows.h>
#include "SaveGame/PcSave.h"
#include "Frontend/SavePageInput.h"
#include <iostream>
using namespace stories;
template <class Fn> void reject(Fn fn)
{
    try
    {
        fn();
    }
    catch (const std::exception&)
    {
        return;
    }
    throw std::runtime_error("expected invalid slot to be rejected");
}
int main()
try
{
    using Input = host::setup::CSavePageInput;
    for (int current = 0; current < 4; ++current)
    {
        Require(Input::Next(Input::Next(current, 1), -1) == current, "save page wrap");
        for (int i = 0; i < 4; ++i)
            Require(Input::TitleHit((i - 1.5f) * 9.f, 121.f, 26.f, current) == i, "save page dot");
    }
    Require(Input::TitleHit(-26, 108, 26, 0) == 3 && Input::TitleHit(26, 108, 26, 3) == 0,
            "save page arrows");
    host::setup::tSaveMenuEntry entries[12]{};
    for (int i = 1; i <= 8; ++i)
    {
        entries[i].action = 13;
        entries[i].y = 130 + 20 * i;
    }
    entries[10].action = 13;
    entries[10].y = 310;
    entries[11].action = 2;
    entries[11].y = 380;
    for (int i = 1; i <= 8; ++i)
        Require(Input::RowHit(entries, entries[i].y + 2.f, true) == i, "save row selection");
    Require(!Input::RowHit(entries, 311, true) && Input::RowHit(entries, 385, true) == 9, "autosave or back");
    Input mouse;
    Require(!mouse.Click(4, true) && !mouse.Click(4, true) && mouse.Click(4, false) &&
                !mouse.Click(4, false), "duplicate mouse input");
    Require(!mouse.Click(1, true) && !mouse.Click(2, false), "drag activated a slot");
    host::setup::tSaveMenuEntry confirm[12]{};
    confirm[1].action = 4;
    confirm[2].action = 3;
    confirm[1].y = 215;
    confirm[2].y = 240;
    Require(Input::RowHit(confirm, 220, false) == 1 && Input::RowHit(confirm, 244, false) == 2, "confirmation");
    Require(Input::RowHit(confirm, 175, false) == 0 && Input::RowHit(confirm, 385, false) == 0, "stale list rows");
    std::cout << "Verified four save pages, arrows, slot hover, drag cancel, autosave and confirmation\n";
    auto root = fs::absolute("build") /
                ("test-saves-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    Require(fs::create_directory(root), "test directory exists");
    scm::CScriptImage image;
    image.Load("build/sandbox/update/gtavcs/data", true);
    auto a = std::make_unique<scm::CScriptVM>(image), b = std::make_unique<scm::CScriptVM>(image);
    auto table = image.m_nModelTable;
    auto n = image.Read<u32>(table + 8);
    Require(n == 1092, "unexpected SCM variable table");
    std::set<u32> indices;
    for (unsigned i = 0; i < n; ++i)
        indices.insert(image.Read<uint16_t>(table + 12 + 2 * i) / 4);
    Require(indices.size() == n && indices.contains(4) && !indices.contains(677), "bad VCS global layout");
    for (int i = 0; i < 6400; ++i)
        a->m_aScriptSpace[i] = scm::SCRIPT_VAR(75000 + i);
    a->m_aScriptSpace[4] = scm::SCRIPT_VAR(1);
    a->m_aScriptSpace[166] = scm::SCRIPT_VAR(50);
    save::CPedSaveStructure p;
    p.area = 110;
    p.entrance = "ARMYH";
    p.lastMission = "JER_A01";
    p.cash = 50;
    p.rooms.emplace(12345, 1);
    p.weapons[2] = {22, 75};
    p.selected = 22;
    p.weather.next = 7;
    p.hour = 14;
    p.minute = 16;
    auto buf = save::Pack(p, *a);
    Require(save::Unpack(buf).days == 0, "legacy day counter");
    auto stats = p;
    stats.days = 12;
    stats.largestEmpireEarning = 410;
    stats.empireEarnings = 700;
    auto restored = save::Unpack(save::Pack(stats, *a), b.get());
    Require(restored.days == 12 && restored.largestEmpireEarning == 410 && restored.empireEarnings == 700,
            "VCS economy stats round trip");
    Require(restored.driving == tDrivingStats{}, "legacy saves start without stunt records");
    stats.driving = {115.25f, 9.5f, 2, 720, 6, 3, 16, 3400};
    const auto stunt = save::Unpack(save::Pack(stats, *a), b.get());
    Require(stunt.driving == stats.driving && stunt.days == stats.days, "VCS driving stats round trip");
    Require(stunt.empire == tEmpireStats{}, "legacy save has no empire battles");
    stats.empire = {2, 3, 5, 7};
    const auto battle = save::Unpack(save::Pack(stats, *a), b.get());
    Require(battle.empire == stats.empire && battle.driving == stats.driving, "VCS empire stats round trip");
    stats.driving.height = -1.f;
    reject([&] { save::Pack(stats, *a); });
    auto loaded = save::Unpack(buf, b.get());
    Require(loaded.hour == 14 && loaded.cash == 50 && loaded.area == 110 && loaded.rooms == p.rooms &&
                loaded.selected == 22 && loaded.weapons[2].ammo == 75 && loaded.weather.next == 7,
            "bad player state");
    for (u32 i = 0; i < 6400; i++)
        Require(b->m_aScriptSpace[i].AsInt() == (indices.contains(i) ? a->m_aScriptSpace[i].AsInt() : 0),
                "bad persistent global");
    reject([&] { save::Path(root, 0); });
    reject([&] { save::Path(root, 9); });
    const auto foreign = {"GTASAsf", "GTAVCsf", "GTA3sf"};
    for (auto prefix : foreign)
    {
        std::ofstream file(root / (std::string(prefix) + "1.b"), std::ios::binary);
        file << "foreign";
    }
    for (int i = 1; i <= 8; i++)
        save::Commit(root, i, buf, false);
    reject([&] { save::Commit(root, 1, buf, false); });
    auto wrong = buf;
    wrong[0] ^= 1;
    reject([&] { save::Commit(root, 1, wrong, true); });
    Require(save::Read(save::Path(root, 1)) == buf, "failed overwrite damaged original");
    // Even a valid checksum must not load into a different SCM.
    const auto expected = image.m_Checksum;
    image.m_Checksum = "different";
    reject([&] { save::Unpack(buf, b.get()); });
    image.m_Checksum = expected;
    wrong.resize(10);
    reject([&] { save::Unpack(wrong); });
    p.cash = 100;
    save::Commit(root, 1, save::Pack(p, *a), true);
    Require(save::Unpack(save::Read(save::Path(root, 1))).cash == 100, "overwrite");
    for (int i = 2; i <= 8; i++)
        Require(save::Read(save::Path(root, i)) == buf, "wrong slot changed");
    for (int i = 1; i <= 8; i++)
        save::Erase(root, i);
    const auto first = save::Path(root, 1);
    {
        std::ofstream bad(first, std::ios::binary);
        bad << "not a VCS save";
    }
    const auto before = save::Read(first);
    reject([&] { save::Commit(root, 1, buf, true); });
    reject([&] { save::Erase(root, 1); });
    Require(save::Read(first) == before && fs::remove(first), "bad slot not preserved");
    fs::create_hard_link(root / "GTASAsf1.b", first);
    reject([&] { save::Commit(root, 1, buf, true); });
    reject([&] { save::Erase(root, 1); });
    Require(fs::remove(first), "clean test link");
    for (auto prefix : foreign)
    {
        const auto original = root / (std::string(prefix) + "1.b");
        Require(save::Read(original) == Bytes({'f', 'o', 'r', 'e', 'i', 'g', 'n'}), "foreign file changed");
        Require(fs::remove(original), "clean test fixture");
    }
    Require(fs::remove(root), "clean test slot directory");
    std::cout << "PASS VCS slots 1-8, overwrite, corruption, deletion, isolation and " << n
              << " persistent globals\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << "\n";
    return 1;
}

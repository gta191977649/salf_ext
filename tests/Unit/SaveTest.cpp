#include <windows.h>
#include "SaveGame/PcSave.h"
#include "Game/VCS/ScriptCommands.h"
#include "Entities/ElementStore.h"
#include "Entities/Boat.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/ScriptOpcodes.h"
#include <cmath>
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
static void TestActivities(scm::CScriptVM& source, scm::CScriptVM& target, save::CPedSaveStructure player)
{
    using enum vcs::eScriptCommands;
    using scm::SCRIPT_VAR;
    auto& activities = player.activities;
    player.maxHealth = 150;
    player.maxArmour = 125;
    const auto limits = save::Unpack(save::Pack(player, source), &target);
    Require(limits.maxHealth == 150 && limits.maxArmour == 125 && limits.activities == tActivityStats{},
            "standalone player limits");
    player.pendingKills = 3;
    player.legitimateKills = 42;
    const auto& format = scm::GetScriptFormat(eStory::VCS);
    const auto& oddJob = format.commands[COMMAND_REGISTER_ODDJOB_MISSION_PASSED];
    Require(oddJob.arity == 0 && oddJob.operation == scm::eOperation::RegisterOddjobMissionPassed &&
                sa::COMMAND_REGISTER_ODDJOB_MISSION_PASSED == 0x0595 &&
                sa::COMMAND_CANCEL_OVERRIDE_RESTART == 0x01F6,
            "VCS odd job and native SA command domains");
    auto submit = [&](vcs::eScriptCommands opcode, std::initializer_list<SCRIPT_VAR> values)
    {
        const auto& spec = format.commands[opcode];
        Require(values.size() == size_t(spec.arity), "activity signature");
        scm::tScriptCommand command;
        command.operation = spec.operation;
        command.op = opcode;
        for (const auto& value : values)
            command.args.push_back({value});
        return activities.ProcessCommand(command);
    };
    Require(submit(COMMAND_REGISTER_LIFE_SAVED, {}) && submit(COMMAND_REGISTER_LIFE_SAVED, {}) &&
                submit(COMMAND_REGISTER_CRIMINAL_CAUGHT, {}) && submit(COMMAND_REGISTER_FIRE_EXTINGUISHED, {}) &&
                activities.livesSaved == 2 && activities.criminalsCaught == 1 && activities.firesExtinguished == 1,
            "service totals");
    Require(submit(COMMAND_REGISTER_EMPIRE_JOB_COMPLETED, {1}) &&
                submit(COMMAND_REGISTER_EMPIRE_JOB_COMPLETED, {6}) &&
                !submit(COMMAND_REGISTER_EMPIRE_JOB_COMPLETED, {0}) &&
                !submit(COMMAND_REGISTER_EMPIRE_JOB_COMPLETED, {7}) &&
                activities.empireJobs == std::array<uint32_t, 6>{1, 0, 0, 0, 0, 1},
            "one-based job counts");
    auto high = [&](vcs::eScriptCommands opcode, const int& record)
    { Require(!record && submit(opcode, {37}) && submit(opcode, {15}) && record == 37, "activity high score"); };
    high(COMMAND_REGISTER_AMBULANCE_LEVEL, activities.ambulance);
    high(COMMAND_REGISTER_FIRE_LEVEL, activities.fire);
    high(COMMAND_SAVE_HIGHEST_VIGILANTE_LEVEL, activities.vigilante);
    high(COMMAND_REGISTER_AIR_AMBULANCE_LEVEL, activities.airAmbulance);
    high(COMMAND_REGISTER_BEACH_PATROL_LEVEL, activities.beachPatrol);
    high(COMMAND_REGISTER_FIRE_COPTER_LEVEL, activities.fireCopter);
    high(COMMAND_REGISTER_VICE_SIGHTS_LEVEL, activities.viceSights);
    high(COMMAND_REGISTER_MOST_DAMAGE_CAUSED_ON_CRASH_MISSION, activities.crashDamage);
    high(COMMAND_REGISTER_RUSH_DAMAGE_VALUE, activities.rushDamage);
    high(COMMAND_REGISTER_SHRANGE_ACCURACY, activities.rangeAccuracy);
    high(COMMAND_REGISTER_SHRANGE_SCORE, activities.rangeScore);
    auto low = [&](vcs::eScriptCommands opcode, const int& record)
    {
        Require(record == INT32_MAX && submit(opcode, {5100}) && submit(opcode, {5000}) &&
                    submit(opcode, {5300}) && record == 5000,
                "standalone fastest time");
    };
    low(COMMAND_REGISTER_SHRANGE_TIME, activities.shootingRange);
    low(COMMAND_REGISTER_FASTEST_TIME_ON_MASHING_UP_THE_MALL, activities.mall);
    low(COMMAND_REGISTER_FASTEST_TIME_ON_HARBOR_HOVER_RACE, activities.harborHover);
    low(COMMAND_REGISTER_FASTEST_TIME_ON_HAITI_HOVER_RACE, activities.haitiHover);
    low(COMMAND_REGISTER_CRIMS_ON_WINGS_TIME, activities.crimsOnWings);
    low(COMMAND_REGISTER_PCJPLAY_TOWN_TIME, activities.pcjTown);
    low(COMMAND_REGISTER_PCJPLAY_POINT_TIME, activities.pcjPoint);
    low(COMMAND_REGISTER_DOCK_PCJPLAY_TIME, activities.pcjDock);
    low(COMMAND_REGISTER_PARK_PCJPLAY_TIME, activities.pcjPark);
    low(COMMAND_REGISTER_MVRACE_TIME, activities.mvRace);
    low(COMMAND_REGISTER_MVRACE2_TIME, activities.mvRace2);
    low(COMMAND_REGISTER_SKYWOLF_TIME, activities.skywolf);
    low(COMMAND_REGISTER_AIRRACE2_TIME, activities.airRace2);
    auto trial = [&](vcs::eScriptCommands time, vcs::eScriptCommands lap, const auto& courses)
    {
        const int last = int(courses.size()) - 1;
        Require(submit(time, {last, 8400}) && submit(lap, {last, 3000}) && submit(lap, {last, 2800}) &&
                    submit(time, {last, 9000}) && submit(time, {0, 12000}) && !submit(time, {last + 1, 10}) &&
                    !submit(lap, {-1, 10}) && courses.front() == tCourseTimes{12000, 0} &&
                    courses.back() == tCourseTimes{8400, 2800},
                "per-course time and lap boundaries");
    };
    trial(COMMAND_REGISTER_TURISMO_TIME, COMMAND_REGISTER_TURISMO_BEST_LAP, activities.turismo);
    trial(COMMAND_REGISTER_WATERSPORTS_TIME, COMMAND_REGISTER_WATERSPORTS_BEST_LAP, activities.watersports);
    trial(COMMAND_REGISTER_DTRIAL_TIME, COMMAND_REGISTER_DTRIAL_BEST_LAP, activities.dTrial);
    trial(COMMAND_REGISTER_BTRIAL_TIME, COMMAND_REGISTER_BTRIAL_BEST_LAP, activities.bTrial);
    trial(COMMAND_REGISTER_QTTRIAL_TIME, COMMAND_REGISTER_QTTRIAL_BEST_LAP, activities.qtTrial);
    Require(submit(COMMAND_REGISTER_GTRIAL_TIME, {4000}) && submit(COMMAND_REGISTER_GTRIAL_BEST_LAP, {1200}) &&
                submit(COMMAND_REGISTER_GTRIAL_TIME, {0}) && submit(COMMAND_REGISTER_GTRIAL_TIME, {4500}) &&
                activities.gTrial == tCourseTimes{4500, 1200},
            "zero GTRIAL time is unset");
    Require(submit(COMMAND_REGISTER_TURISMO_BEST_POSITION, {8, 3}) &&
                submit(COMMAND_REGISTER_TURISMO_BEST_POSITION, {8, 4}) &&
                !submit(COMMAND_REGISTER_TURISMO_BEST_POSITION, {9, 1}) && activities.positions.back() == 3 &&
                activities.positions.front() == INT32_MAX,
            "independent finishing positions");
    const auto distance = SCRIPT_VAR::FromFloat(12.39f);
    const auto invalid = SCRIPT_VAR::FromFloat(std::numeric_limits<float>::infinity());
    Require(submit(COMMAND_REGISTER_LONGEST_FACE_PLANT_DISTANCE, {distance}) &&
                submit(COMMAND_REGISTER_DRIVING_RANGE_STAT, {5, 0}) &&
                submit(COMMAND_REGISTER_DRIVING_RANGE_STAT, {0, distance}) &&
                !submit(COMMAND_REGISTER_DRIVING_RANGE_STAT, {55, invalid}) && activities.facePlant == 12.39f &&
                activities.drivingRangeScore == 5 && activities.drivingRangeDistance == 12.39f,
            "distance and score");
    for (auto opcode : {COMMAND_REGISTER_DTRIAL_FURTHEST_HOOP, COMMAND_REGISTER_BTRIAL_FURTHEST_HOOP,
                        COMMAND_REGISTER_QTTRIAL_FURTHEST_HOOP, COMMAND_REGISTER_GTRIAL_FURTHEST_HOOP})
        Require(submit(opcode, {distance}) && !submit(opcode, {invalid}), "finite hoop record");
    for (auto record : {activities.dHoop, activities.bHoop, activities.qtHoop, activities.gHoop})
        Require(std::abs(record - 12.3f) < .0001f, "hoop distance truncation");
    auto packed = save::Pack(player, source);
    const auto restored = save::Unpack(packed, &target);
    Require(restored.activities == activities && restored.lastMission == player.lastMission &&
                restored.maxHealth == 150 && restored.maxArmour == 125 &&
                restored.pendingKills == 3 && restored.legitimateKills == 42 &&
                target.m_aScriptSpace[166].AsInt() == source.m_aScriptSpace[166].AsInt(),
            "VCS activity and SCM round trip");
    player.maxArmour = 0;
    reject([&] { save::Pack(player, source); });
    player.maxArmour = 125;
    activities.facePlant = -1.f;
    reject([&] { save::Pack(player, source); });
    std::cout << "Verified 47 VCS activity records and odd job command mapping\n";
}

int main()
try
{
    Require(CElementStore::DecodeChassis(eStory::VCS, 2) == eChassis::JetSki &&
                CElementStore::DecodeChassis(eStory::LCS, 2) == eChassis::Train, "chassis namespaces");
    tBoatProfile water{};
    const std::array<float, 3> centre{0.f, 0.f, .03f};
    water.centre = centre;
    water.lean = std::array{.01f, .02f, .49f};
    water.buoyancy = 46.f;
    water.dynamics[0] = 1.f;
    CBoat ski(eChassis::JetSki, water), idle(eChassis::JetSki, water), boat(eChassis::Boat, water);
    Require(!CBoat::Supports(CElementStore::DecodeChassis(eStory::LCS, 2)) &&
                boat.UpdateCentreOfMass(true, -128, 128, 1.f) == centre,
            "boat subtype and title isolation");
    const auto left = ski.UpdateCentreOfMass(true, -128, 128, 1.f);
    Require(std::abs(left[0] + .098f) < 1.e-6f && std::abs(left[1] + .002f) < 1.e-6f &&
                left[2] == centre[2] && ski.UpdateCentreOfMass(true, 0, 0, 0.f) == left,
            "JetSki steering and pitch filter");
    const auto right = ski.UpdateCentreOfMass(true, 128, -128, 5.f);
    Require(std::abs(right[0] - .49f) < 1.e-6f && std::abs(right[1] - .02f) < 1.e-6f &&
                idle.UpdateCentreOfMass(true, 0, 0, 1.f) == centre &&
                ski.UpdateCentreOfMass(false, 128, 128, 1.f) == centre &&
                ski.UpdateCentreOfMass(true, 0, 0, 1.f) == centre,
            "JetSki instance isolation and dismount reset");
    {
        using namespace sa::addr;
        alignas(4) std::array<u8, BoatHandling + sizeof(void*)> host{};
        auto& table = *reinterpret_cast<void**>(host.data() + BoatHandling);
        auto& buoyancy = *reinterpret_cast<float*>(host.data() + PhysicalBuoyancy);
        auto nativeCentre = reinterpret_cast<float*>(host.data() + PhysicalCentre);
        auto& type = *reinterpret_cast<int*>(host.data() + VehicleType);
        int donorId = 9;
        table = &donorId;
        Require(!CBoat::CanBind(host.data()), "car should reject boat dynamics");
        type = 5;
        host[BoatFlags] = 1;
        buoyancy = 90.f;
        nativeCentre[1] = .5f;
        ski.Bind(host.data());
        Require(table != &donorId && *static_cast<int*>(table) == donorId && buoyancy == 46.f &&
                    nativeCentre[1] == 0.f && CBoat::IsInWater(host.data()),
                "boat binding");
        ski.Restore(host.data());
        Require(table == &donorId && buoyancy == 90.f && nativeCentre[1] == .5f, "boat restore");
        boat.Bind(host.data());
        buoyancy = 10.f;
        nativeCentre[1] = .3f;
        boat.Restore(host.data());
        Require(table == &donorId && buoyancy == 10.f && nativeCentre[1] == .3f, "external boat changes");
    }
    CElementStore libertyElements(eStory::LCS), viceElements(eStory::VCS);
    using enum eElement;
    viceElements.Bind({Projectile, 7}, 18, 19, CElementStore::tLaunch{Ped, 257, 31000});
    viceElements.Bind({Weapon, 257, 7}, 32, 35);
    viceElements.ReleaseInventory(257);
    const auto* rocket = viceElements.Find({Projectile, 7});
    Require(rocket && rocket->launch && rocket->launch->handle == 257 && rocket->launch->expires == 31000 &&
                rocket->id.game == eStory::VCS && !libertyElements.Find({Projectile, 7}),
            "projectile ownership outlives the selected weapon");
    viceElements.Release({Projectile, 7});
    libertyElements.Bind({Vehicle, 257}, 170, 498);
    libertyElements.Bind({Vehicle, 513}, 171, 498);
    viceElements.Bind({Weapon, 257, 5}, 28, 31);
    viceElements.Bind({Weapon, 513, 5}, 34, 31);
    viceElements.Bind({Object, 257}, -203, 5578);
    Require(libertyElements.Source({Vehicle, 257}, 498) == 170 &&
                libertyElements.Source({Vehicle, 513}, 498) == 171 &&
                !libertyElements.Source({Vehicle, 258}, 498) &&
                !viceElements.Source({Vehicle, 257}, 498) &&
                viceElements.Source({Weapon, 257, 5}, 31) == 28 &&
                viceElements.Source({Weapon, 513, 5}, 31) == 34 &&
                !viceElements.Source({Weapon, 257, 5}, 30), "independent source identity");
    viceElements.ReleaseInventory(257);
    Require(!viceElements.Source({Weapon, 257, 5}, 31) &&
                viceElements.Source({Object, 257}, 5578) == -203, "inventory isolation");
    viceElements.Sweep([](auto key, const auto&) { return key.handle != 513; });
    Require(!viceElements.Source({Weapon, 513, 5}, 31), "stale actor");
    using Input = host::setup::CSavePageInput;
    for (int current = 0; current < Input::Count; ++current)
    {
        Require(Input::Next(Input::Next(current, 1), -1) == current, "save page wrap");
        for (int i = 0; i < Input::Count; ++i)
            Require(Input::TitleHit((i - 2.f) * 9.f, 121.f, 26.f, current) == i, "save page dot");
    }
    Require(Input::TitleHit(-26, 108, 26, 0) == 4 && Input::TitleHit(26, 108, 26, 4) == 0,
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
    std::cout << "Verified five save pages, arrows, slot hover, drag cancel, autosave and confirmation\n";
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
    const auto legacy = save::Unpack(buf);
    Require(legacy.days == 0 && legacy.activities == tActivityStats{} &&
                legacy.maxHealth == 100 && legacy.maxArmour == 100,
            "default day counter and pre-activity saves");
    TestActivities(*a, *b, p);
    auto stats = p;
    stats.days = 12;
    stats.largestEmpireEarning = 410;
    stats.empireEarnings = 700;
    auto restored = save::Unpack(save::Pack(stats, *a), b.get());
    Require(restored.days == 12 && restored.largestEmpireEarning == 410 && restored.empireEarnings == 700,
            "VCS economy stats round trip");
    Require(restored.driving == tDrivingStats{}, "new saves start without stunt records");
    stats.driving = {115.25f, 9.5f, 2, 720, 6, 3, 16, 3400};
    const auto stunt = save::Unpack(save::Pack(stats, *a), b.get());
    Require(stunt.driving == stats.driving && stunt.days == stats.days, "VCS driving stats round trip");
    Require(stunt.empire == tEmpireStats{}, "new save has no empire battles");
    stats.empire = {2, 3, 5, 7};
    const auto battle = save::Unpack(save::Pack(stats, *a), b.get());
    Require(battle.empire == stats.empire && battle.driving == stats.driving, "VCS empire stats round trip");
    stats.driving.height = -1.f;
    reject([&] { save::Pack(stats, *a); });
    scm::CScriptImage liberty, full;
    liberty.Load("build/sandbox/update/gtalcs/data", false, eStory::LCS);
    full.Load("build/sandbox/update/gtavcs/data", false);
    auto lcs = std::make_unique<scm::CScriptVM>(liberty);
    auto fullVm = std::make_unique<scm::CScriptVM>(full);
    for (int source : {28, 34, 37})
    {
        auto equipped = p;
        equipped.weapons[2] = {source, 240, 12};
        equipped.selected = source;
        auto exact = save::Unpack(save::Pack(equipped, *a), fullVm.get());
        Require(exact.weapons[2].clip == 12 && exact.selected == source, "source weapon identity");
    }
    const auto libertyTable = liberty.m_nModelTable;
    const auto libertyCount = liberty.Read<u32>(libertyTable + 8);
    std::set<u32> libertyIndices;
    for (u32 i = 0; i < libertyCount; ++i)
        libertyIndices.insert(liberty.Read<uint16_t>(libertyTable + 12 + 2 * i) / 4);
    Require(libertyCount == 541 && libertyIndices.size() == libertyCount && libertyIndices.contains(6) &&
                !libertyIndices.contains(536), "unexpected LCS persistent variable table");
    for (u32 i = 0; i < lcs->m_aScriptSpace.size(); ++i)
        lcs->m_aScriptSpace[i] = scm::SCRIPT_VAR(90000 + i);
    auto libertyPlayer = p;
    libertyPlayer.station = 11;
    reject([&] { save::Pack(libertyPlayer, *lcs); });
    libertyPlayer.station = 10;
    reject([&] { save::Pack(libertyPlayer, *b); });
    auto libertySlot = save::Pack(libertyPlayer, *lcs);
    libertyPlayer.maxHealth = 150;
    ++libertyPlayer.activities.livesSaved;
    Require(save::Pack(libertyPlayer, *lcs) == libertySlot, "no VCS activity block in LCS");
    lcs = std::make_unique<scm::CScriptVM>(liberty);
    reject([&] { save::Unpack(libertySlot, b.get()); });
    reject([&] { save::Unpack(buf, lcs.get()); });
    reject([&] { save::Commit(root, 1, libertySlot, false); });
    save::Commit(root, 1, libertySlot, false, eStory::LCS);
    const auto restoredLcs = save::Unpack(save::Read(save::Path(root, 1, eStory::LCS)), lcs.get());
    Require(restoredLcs.cash == p.cash && restoredLcs.station == libertyPlayer.station,
            "LCS save round trip including radio off");
    for (u32 i = 0; i < lcs->m_aScriptSpace.size(); ++i)
        Require(lcs->m_aScriptSpace[i].AsInt() == (libertyIndices.contains(i) ? int(90000 + i) : 0),
                "LCS save lost a persistent variable or restored a transient handle");
    Require(!restoredLcs.ferryEnabled, "Unexpected ferry on pre-service LCS save");
    libertyPlayer.ferryEnabled = true;
    libertyPlayer.ferryClock = 0x3ffff;
    const auto ferry = save::Unpack(save::Pack(libertyPlayer, *lcs), lcs.get());
    Require(ferry.ferryEnabled && ferry.ferryClock == libertyPlayer.ferryClock &&
                lcs->m_aScriptSpace[6].AsInt() == 90006, "Ferry state or LCS scripts lost on reload");
    save::Erase(root, 1, eStory::LCS);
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

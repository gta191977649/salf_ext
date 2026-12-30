#include "Audio/VehicleAudioEntity.h"
#include "Installer/PackageLocator.h"
#include "Installer/Overrides.h"
#include "Scripts/ScriptImage.h"
#include "Cutscenes/CutsceneAssets.h"
#include "Cutscenes/CutsceneData.h"
// Exercise the same installer as the ASI in a disposable test tree.
#include "Installer/Installer.h"
#include "Installer/LcsInstaller.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/MissionPack.h"
#include "Installer/SpeechBank.h"
#include "Installer/SoundBank.h"
#include "Installer/TextureConverter.h"
#include "Installer/TrafficConverter.h"
#include "Installer/VehicleConverter.h"
#include "World/TrafficData.h"
#include "Streaming/HandlingDataMgr.h"
using namespace stories;
static void CheckDrive(bool lcs, const tVehicleAudioTuning& tuning, const tVehicleAudio& v,
                       const install::tSoundBank& bank)
{
    using Phase = eEnginePhase;
    using Kind = eEngineKind;
    const auto ms = [&](unsigned i)
    { return (bank.entries[i + 1].offset - bank.entries[i].offset) * 500.f / bank.entries[i].rate; };
    tVehicleAudioParams p{};
    p.driver = p.running = true;
    p.liberty = lcs;
    p.gear = 1;
    p.gears = 5;
    p.gearHigh = .4f;
    p.maxSpeed = 1;
    p.pullMs = ms(v.first);
    p.releaseMs = ms(v.first + 2);
    p.cruiseLoop = bank.entries[v.first + 1].loop >= 0;
    Require(p.pullMs > 1000 && p.releaseMs > 40 && p.cruiseLoop, "Unexpected road engine layout");
    std::vector<float> reference;
    for (int fps : {30, 60, 120})
    {
        auto input = p;
        CVehicleAudioEntity engine;
        std::vector<float> trace;
        unsigned first{}, second{}, release{};
        for (int frame = 0; frame <= 5 * fps; ++frame)
        {
            const auto time = unsigned(frame * 1000 / fps);
            if (frame == fps)
            {
                input.throttle = 1;
                input.speed = .12f;
            }
            if (frame == 2 * fps)
            {
                input.gear = 2;
                input.speed = .35f;
            }
            if (frame == 3 * fps)
                input.throttle = 0;
            auto mix = engine.Process(input, v, tuning, time);
            if (frame == fps / 2)
                Require(engine.Phase() == Phase::Idle && mix[0].sample == v.idle, "Missing idle");
            if (frame == fps)
                first = mix[1].trigger;
            if (frame == 2 * fps)
                Require(engine.Phase() == Phase::Shift && engine.Gear() == 2, "Missing upshift");
            if (frame == 5 * fps / 2)
                second = mix[1].trigger;
            if (frame == 3 * fps)
                release = mix[2].trigger;
            if (frame > 3 * fps && mix[2].trigger)
                Require(mix[2].trigger == release, "Retriggered throttle release");
            if (frame % (fps / 30) == 0)
            {
                trace.insert(trace.end(), {float(engine.Phase()), engine.Load(), mix[1].gain, mix[1].speed});
                const auto hold = engine.Load();
                engine.Process(input, v, tuning, time);
                Require(engine.Load() == hold, "Advanced on a paused clock");
            }
        }
        Require(first && second > first && release && engine.Phase() == Phase::Coast,
                "Invalid gear or lift envelope");
        if (reference.empty())
            reference = trace;
        Require(reference == trace, "Engine response depends on rendering rate");
    }
    CVehicleAudioEntity engine;
    p.throttle = 1;
    p.speed = .3f;
    auto nearMix = engine.Process(p, v, tuning, 0);
    p.distance = 25;
    auto mid = engine.Process(p, v, tuning, 0);
    p.distance = 60;
    auto farMix = engine.Process(p, v, tuning, 0);
    Require(nearMix[1].sample == v.first && nearMix[3].sample < 0 && mid[1].gain > 0 && mid[3].gain > 0 &&
                farMix[1].sample < 0 && farMix[3].sample == v.rev,
            "Missing near/far crossfade");
    p.distance = 1;
    p.slipping = true;
    auto rebound = engine.Process(p, v, tuning, 33);
    Require(rebound[1].trigger == nearMix[1].trigger, "Rebound interrupted acceleration");
    engine.Process(p, v, tuning, 100);
    Require(engine.Phase() == Phase::FreeRev, "Missing wheel spin");
    p.gear = 2;
    engine.Process(p, v, tuning, 134);
    Require(engine.Phase() == Phase::Shift, "Wheel spin masked physical gear change");
    p.speed = -.2f;
    engine.Process(p, v, tuning, 200);
    Require(engine.Phase() == Phase::Reverse, "Missing reverse");
    p.driver = false;
    auto traffic = engine.Process(p, v, tuning, 300);
    Require(traffic[1].sample < 0 && traffic[3].sample == v.rev, "NPC playing the driver bank");
    p.running = false;
    for (const auto& layer : engine.Process(p, v, tuning, 400))
        Require(layer.sample < 0, "Engine remained audible");
    p.running = p.driver = p.water = true;
    p.speed = .4f;
    p.rotor = 1;
    for (auto kind : {Kind::Boat, Kind::JetSki, Kind::Helicopter, Kind::Plane, Kind::Ferry, Kind::Train})
    {
        if (!lcs && (kind == Kind::Train || kind == Kind::Ferry))
            continue;
        p.kind = kind;
        CVehicleAudioEntity special;
        p.water = true;
        special.Process(p, v, tuning, 0);
        auto mix = special.Process(p, v, tuning, 1000);
        Require(mix[0].sample >= 0, "Missing special vehicle engine");
        if (kind == Kind::Boat || kind == Kind::JetSki)
        {
            Require(special.Phase() == Phase::Planing && mix[3].sample >= 0, "Missing wake");
            p.water = false;
            auto airborne = special.Process(p, v, tuning, 1100);
            Require(special.Phase() == Phase::Airborne && airborne[3].sample < 0, "Airborne wake");
        }
        if (kind == Kind::Helicopter)
            Require(special.Phase() == Phase::PoweredFlight, "Rotor failed to spool up");
        for (const auto& layer : mix)
            if (layer.sample >= 0)
                Require(unsigned(layer.sample) < bank.count && bank.entries[layer.sample].loop >= 0,
                        "Non-looping sustained engine layer");
    }
}

static void CheckVehicleProfiles(eStory game)
{
    const bool lcs = game == eStory::LCS;
    const auto root = install::CPackageLocator::Find(fs::absolute("build/sandbox"), game);
    install::CISOReader disc(install::CPackageLocator::Disc(root, game), game);
    if (lcs)
    {
        const auto masks = install::ConvertLibertyDrivers(disc);
        Require(Hash256(masks) == "095bd334162b68850ed5e493fcc8a67c3f3c1b00467cf1f94d01bc8bea87f7b6" &&
                    install::SmallFile(root / install::LibertyDrivers) == masks,
                "LCS driver masks differ from SLUS-21423");
    }
    Require(install::SmallFile(root / install::VehiclePhysics) == install::ConvertVehiclePhysics(disc, lcs),
            "Installed dynamics differ from the disc");
    Require(install::SmallFile(root / install::DoorProfiles) == install::ConvertDoorProfiles(disc, lcs),
            "Door audio profiles differ from the disc");
    const auto profiles = CHandlingDataMgr::Load(root / ".install/handling.cfg", game, root);
    Require(profiles.size() == (lcs ? 81u : 111u), "Unexpected handling count");
    unsigned bikes = 0, flight = 0, boats = 0;
    for (unsigned i = 0; i < profiles.size(); ++i)
    {
        const auto& h = profiles.at((lcs ? 0 : 170) + i);
        Require(h.hasDynamics && h.useCompiledGears, "Missing stock dynamics or transmission");
        bikes += h.bike.has_value();
        flight += h.flight.has_value();
        boats += h.boat.has_value();
    }
    Require(bikes == (lcs ? 7u : 12u) && flight == (lcs ? 6u : 13u) && boats == (lcs ? 3u : 15u),
            "Special handling count mismatch");
    if (lcs)
        Require(profiles.at(67).centre[2] == -.09f && profiles.at(67).suspension[0] == .85f &&
                    profiles.at(73).boat.value().dynamics[0] == .65f,
                "LCS bike or boat record mismatch");
    else
        Require(profiles.at(233).boat.value().lean.has_value() && !profiles.at(170).boat,
                "VCS water handling classification mismatch");
    const auto data = install::ConvertVehicleAudioTuning(disc, lcs);
    if (fs::exists(root / install::VehicleAudioTuning))
        Require(data == install::SmallFile(root / install::VehicleAudioTuning),
                "Installed engine tuning differs from disc");
    tVehicleAudioTuning tuning;
    std::istringstream input(std::string(data.begin(), data.end())), other(input.str());
    Require(!tuning.Read(other, !lcs) && tuning.Read(input, lcs) &&
                tuning.gears == std::array<int, 6>{6000, 6000, 3400, 1200, 0, -1000} &&
                tuning.acceleration == 22050 && tuning.release == 19000 && tuning.idle == 22050 &&
                tuning.freeRev == 14000,
            "Invalid Stories engine tuning");
    const auto [bank, settings] = lcs ? install::ConvertLibertyEngines(disc) : install::ConvertSoundBank(disc);
    Require(bank == install::SmallFile(root / (lcs ? install::LibertyEngines : install::EffectsBank)) &&
                settings == install::SmallFile(root / install::VehicleAudio),
            "Installed vehicle sounds differ from the disc");
    install::tSoundBank header{};
    Require(bank.size() > sizeof(header), "Missing sound bank payload");
    memcpy(&header, bank.data(), sizeof(header));
    Require(header.count == (lcs ? 370u : 369u), "Unexpected sample count");
    std::istringstream rows(std::string(settings.begin(), settings.end()));
    for (unsigned expected = lcs ? 130 : 170; expected <= (lcs ? 216u : 280u); ++expected)
    {
        unsigned id, rev, idle, set, first, count, horn, hz, siren, pitch;
        Require((rows >> id >> rev >> idle >> set >> first >> count >> horn >> hz >> siren >> pitch) &&
                    id == expected && rev < header.count && idle < header.count && horn < header.count &&
                    siren < header.count && first <= header.count && count <= header.count - first,
                "Invalid vehicle sample mapping");
        const tVehicleAudio vehicle{int(rev), int(idle), int(set), int(first), int(count)};
        if (expected == (lcs ? 130u : 170u))
            CheckDrive(lcs, tuning, vehicle, header);
        if (!count)
            continue;
        using Kind = eEngineKind;
        tVehicleAudioParams p{};
        p.liberty = lcs;
        p.running = p.driver = true;
        p.throttle = p.rotor = p.maxSpeed = 1.f;
        p.gears = 5;
        p.speed = .45f;
        p.gear = 1;
        p.kind = set == 30                ? Kind::Helicopter
                 : set == 35              ? Kind::Plane
                 : set == 17 || set == 18 ? Kind::RC
                 : set == 24              ? Kind::Hovercraft
                 : count == 4             ? Kind::Bike
                                          : Kind::Road;
        if (count >= 3)
        {
            p.pullMs = (header.entries[first + 1].offset - header.entries[first].offset) * 500.f /
                       header.entries[first].rate;
            p.cruiseLoop = header.entries[first + 1].loop >= 0;
            p.pullRate = header.entries[first].rate;
            p.cruiseRate = header.entries[first + 1].rate;
        }
        CVehicleAudioEntity engine;
        for (unsigned now : {0u, 1000u, 2000u})
        {
            const auto mix = engine.Process(p, vehicle, tuning, now);
            bool audible = false;
            for (const auto& layer : mix)
            {
                if (layer.sample < 0)
                    continue;
                audible = true;
                Require(unsigned(layer.sample) < header.count && layer.speed > 0 && layer.gain > 0 &&
                        (layer.trigger || header.entries[layer.sample].loop >= 0), "Invalid engine voice");
            }
            Require(audible, "Silent powered vehicle");
        }
    }
    Require((rows >> std::ws).eof(), "Unexpected vehicle audio row");
    std::cout << (lcs ? "LCS" : "VCS") << " handling=" << profiles.size() << " bike=" << bikes
              << " flight=" << flight << " boat=" << boats << " samples=" << header.count << '\n';
}

int main(int argc, char** argv)
try
{
    if (argc == 2 && std::string_view(argv[1]) == "--check-vehicle-profiles")
    {
        CheckVehicleProfiles(eStory::LCS);
        CheckVehicleProfiles(eStory::VCS);
        return 0;
    }
    if (argc >= 3 && std::string_view(argv[1]) == "--check-package")
    {
        const auto host = fs::absolute(argc == 4 ? argv[3] : "build/sandbox");
        const auto game = std::string_view(argv[2]) == "VCS" ? eStory::VCS : eStory::LCS;
        const auto root = install::CPackageLocator::Find(host, game);
        CGameResources resources(root, game);
        auto& manifest = resources.m_Manifest;
        scm::CScriptImage image;
        image.LoadFiles(manifest.Get("MAIN_SCM").absolute, manifest.Get("MISSION_INDEX").absolute, true, game);
        std::cout << manifest.Get("WORLD").engine << " IMG=" << manifest.m_Archives.size()
                  << " IDE=" << manifest.m_Definitions.size() << " IPL=" << manifest.m_nPlacements
                  << " aliases=" << resources.m_Bindings.Member(game == eStory::VCS ? "vcw1818.dff" : "lcp448.dff")
                  << "\n";
        for (const auto& img : manifest.m_Archives)
            if (img.owned)
                install::CheckArchive(img.path.absolute, false);
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "--stage-package")
    {
        const auto game = std::string_view(argv[2]) == "VCS" ? eStory::VCS : eStory::LCS;
        const auto root = install::CPackageLocator::Find(fs::absolute("build/sandbox"), game);
        const auto work = fs::canonical(argv[3]);
        Require(work.parent_path() == fs::canonical(root / ".install") &&
                    work.filename().string().starts_with("publish-") && fs::is_empty(work),
                "Expected empty package staging directory");
        install::CPackageLocator::Stage(root, work, game, [] {});
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--publish-package")
    {
        const auto game = std::string_view(argv[2]) == "VCS" ? eStory::VCS : eStory::LCS;
        auto root = install::CPackageLocator::Find(fs::absolute("build/sandbox"), game);
        install::CGameInstaller task(root);
        if (game == eStory::LCS)
            install::InstallLcs(task);
        else
        {
            task.m_Host = root.parent_path().parent_path();
            task.Install();
        }
        install::CPackageLocator::Publish(root, game, [] {});
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "--check-mods")
    {
        const auto host = fs::absolute(argv[3]);
        Require(host.parent_path() == fs::absolute("build") &&
                    host.filename().string().starts_with("stories-test-"),
                "Expected private test directory");
        const bool vcs = std::string_view(argv[2]) == "VCS";
        const auto game = vcs ? eStory::VCS : eStory::LCS;
        const auto root = install::CPackageLocator::Find(host, game);
        CGameResources resources(root, game);
        install::CPackageLocator::Publish(root, game, [] {});
        install::Folders folders;
        for (auto [folder, priority] : std::map<std::string, unsigned>{{"Low", 1}, {"High", 80}, {"Disabled", 0}})
            for (auto name : {"gtavcs", "gtalcs"})
                folders.emplace((fs::path("modloader") / folder / name).string(), priority);
        auto choices = install::Resolve(host, folders, resources);
        const auto member = vcs ? "dr_trailerpark.dff" : "hangardoor1.dff";
        Require(choices.size() == 3 && choices.at(member).find("High") != std::string::npos,
                "Alias priority or game isolation failed");
        const auto used =
            install::MountOverrides(resources, choices, [](auto message) { std::cout << message << "\n"; });
        Require(used.size() == 3 && resources.m_Handling.at(vcs ? 170 : 0).mass == 2345.f &&
                    resources.m_Manifest.Get("MODELS").engine.find(".mods") != std::string::npos,
                "Mod binding failed");
        std::cout << resources.m_Manifest.Get("WORLD").absolute << "\n";
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--check-startup")
    {
        const auto root = fs::absolute("build/sandbox/update");
        for (auto title : {eStory::VCS, eStory::LCS})
        {
            const auto start = GetTickCount64();
            const bool lcs = title == eStory::LCS;
            const bool ready = lcs ? install::VerifiedLcsInstallUnchanged(root / "gtalcs")
                                   : install::VerifiedInstallUnchanged(root / "gtavcs");
            std::cout << (lcs ? "LCS" : "VCS") << " reusable=" << ready << " ms=" << GetTickCount64() - start
                      << '\n';
            Require(ready, "Expected a published installation");
        }
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--audit-lcs-sfx")
    {
        const auto root = fs::absolute("build/sandbox/update/gtalcs");
        install::CISOReader disc(root / install::LcsDiscName, eStory::LCS);
        const auto audio = install::ConvertLcsSoundBanks(disc, nullptr);
        std::cout << "LCS audio " << Hash256(audio) << '\n';
        auto files = install::SmallFile(root / ".install" / install::LcsRevision / "decoder/files.lst");
        files.insert(files.end(), audio.begin(), audio.end());
        std::cout << "Combined LCS inventory " << Hash256(files) << '\n';
        return 0;
    }
    const bool repairLcs =
        argc == 3 && std::string_view(argv[1]) == "--install-lcs" && std::string_view(argv[2]) == "--repair";
    if (repairLcs || (argc == 2 && (std::string_view(argv[1]) == "--install-lcs" ||
                                    std::string_view(argv[1]) == "--verify-lcs")))
    {
        install::CGameInstaller task(fs::absolute("build/sandbox/update/gtalcs"));
        task.m_bConsent = repairLcs;
        install::InstallLcs(task, std::string_view(argv[1]) == "--verify-lcs");
        if (std::string_view(argv[1]) == "--install-lcs")
            install::CPackageLocator::Publish(task.m_Root, eStory::LCS, [] {}, repairLcs);
        std::cout << "Verified LCS assets: " << task.m_nVerifiedMembers << " IMG entries, " << task.m_nWritten
                  << " written, " << task.m_nReused << " reused, 118 original script segments\n";
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--traffic")
    {
        const auto path = fs::path(argv[2]) / tTrafficData::FileName;
        auto source = tTrafficData::Read(path);
        Require(source->Encode() == install::SmallFile(path), "traffic round trip changed");
        std::cout << "Verified standalone traffic.dat without a disc\n";
        return 0;
    }
    auto verifyPager = [](install::View wav)
    {
        Require(wav.size() == 44 + 7112 * 2 && install::Word(wav, 24) == 11025 &&
                    Hash256(Bytes(wav.begin() + 44, wav.end())) ==
                        "66d02c113002cc405d76d4b0cebc0ed75253673c7cd3a7647ef823e6801fa7f5",
                "incorrect pagermono PCM");
    };
    if (argc == 3 && std::string(argv[1]) == "--check-audio")
    {
        install::CISOReader disc(argv[2]);
        const auto sounds = install::FrontendSounds(disc);
        verifyPager(sounds.at("pager"));
        const auto [bank, settings] = install::ConvertSoundBank(disc);
        std::cout << "PC SFX samples=" << install::Word(bank, 0) << " bytes=" << bank.size()
                  << " sha256=" << Hash256(bank) << " settings=" << Hash256(settings) << "\n";
        auto index = disc.Read(disc.Find("MODULES/CDSTREAM.IRX"));
        for (auto& stream : install::scriptStreams)
        {
            auto path = install::NameAt(index, 0x64b0 + 40 * stream.id, 40);
            std::replace(path.begin(), path.end(), '\\', '/');
            auto member = disc.Find(path.substr(1, path.size() - 3));
            Require(member.size == stream.size && Hash256(disc.Read(member)) == stream.hash,
                    "script audio stream mismatch");
        }
        std::cout << "Verified " << sounds.size() << " frontend/positional cues, pager PCM and "
                  << std::size(install::scriptStreams) << " script streams from the US ISO\n";
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--runtime")
    {
        const auto count = install::ValidateRuntimeFiles(argv[2]);
        std::cout << "Verified " << count << " IMG members and DLC load lists\n";
        return 0;
    }
    const bool coreOnly = argc == 2 && std::string_view(argv[1]) == "--check-core";
    if (coreOnly || (argc == 2 && std::string_view(argv[1]) == "--check"))
    {
        const fs::path pack = "build/sandbox/update/gtavcs";
        if (!coreOnly)
            install::ValidateRuntimeFiles(pack);
        Require(install::Ready(pack), "invalid core receipt");
        tTrafficData::Read(pack / tTrafficData::FileName);
        if (fs::exists(pack / "txd/loadsc0.txd"))
            for (unsigned i = 0; i < install::SplashCount; ++i)
            {
                auto name = "loadsc" + std::to_string(i);
                auto txd = install::SmallFile(pack / "txd" / (name + ".txd"));
                Require(install::Word(txd, 0) == 22 && install::Word(txd, 4) + 12 == txd.size() &&
                            install::NameAt(txd, 60, 32) == name && install::Word(txd, 132) == 0x02000200 &&
                            install::Word(txd, 140) == 512 * 512 * 4,
                        "invalid loading dictionary");
            }
        scm::CScriptImage image;
        image.Load(pack / "data", true);
        for (u32 i = 0; i < image.m_Segments.size(); ++i)
            image.LoadMission(i);
        const auto data = pack / "data";
        const auto anim = pack / "anim";
        const auto gxt = install::SmallFile(pack / "text/american.gxt");
        install::Text keys;
        for (unsigned i = 8; i < 8 + install::Word(gxt, 4); i += 12)
        {
            auto table = install::GxtTable(gxt, install::NameAt(gxt, i, 8));
            keys.insert(table.begin(), table.end());
        }
        for (auto [path, count] : {std::pair{"vcsicons.txd", 49u},
                                   {"hud.txd", 68u},
                                   {"emphud.txd", 12u},
                                   {"vcparticle.txd", 131u},
                                   {"fonts.txd", 4u}})
        {
            auto txd = install::SmallFile(pack / "models" / path);
            Require(install::Word(txd, 0) == 22 && install::Word(txd, 4) + 12 == txd.size() &&
                        (install::Word(txd, 24) & 65535) == count,
                    "invalid HUD dictionary");
            size_t p = 28;
            std::set<std::string> names;
            while (p + 12 <= txd.size() && install::Word(txd, p) == 21)
            {
                Require(names.insert(install::NameAt(txd, p + 32, 32)).second, "duplicate HUD name");
                p += 12 + install::Word(txd, p + 4);
            }
            if (std::string_view(path) == "fonts.txd")
                Require(names.contains("pagertext") && names.contains("gametext") &&
                            fs::file_size(pack / "data/fonts.dat") == 195 * 14,
                        "missing VCS fonts or metrics");
            if (std::string_view(path) == "hud.txd")
                Require(names.contains("pager"), "missing VCS pager sprite");
            Require(p + 12 == txd.size() && names.size() == count, "invalid HUD records");
        }
        if (fs::is_regular_file(pack / "audio/sfx/pager.wav"))
        {
            verifyPager(install::SmallFile(pack / "audio/sfx/pager.wav"));
            for (const auto& stream : install::scriptStreams)
                Require(fs::file_size(pack / "audio/streams" / (std::string(stream.name) + ".vb")) == stream.size,
                        "invalid script stream");
        }
        std::map<std::string, int> lengths{{"OLD", 9}};
        const std::string raw = "Run   ~k~~PEDSPRINT~";
        const auto line = install::ScriptText({{"LABEL", "MAIN"}}, {{"LABEL", raw}, {"EMPTY", ""}}, &lengths);
        Require(lengths.size() == 2 && lengths.at("LABEL") == int(raw.size()) && lengths.at("EMPTY") == 0 &&
                    line == "LABEL\tRun SPACE\r\n",
                "040F uses mission GXT lengths before control substitution and whitespace folding");
        std::string subtitle = "~w~Enter the ~t~stairwell.~n~~r~Exit ~t~here~w~ ~1~ ~T~ ~k~~PED_FIREWEAPON~";
        install::TranslateSubtitle(subtitle);
        Require(subtitle == "~w~Enter the ~y~stairwell.~n~~r~Exit ~y~here~w~ ~1~ ~T~ ~k~~PED_FIREWEAPON~",
                "native subtitle token translation");
        auto sound = install::SmallFile(pack / "audio/MISCOM2.wav");
        Require(install::Word(sound, 24) == 32000 && install::Word(sound, 40) == 129024 * 4 &&
                    sound.size() == 129024 * 4 + 44 &&
                    std::any_of(sound.begin() + 44, sound.end(), [](u8 v) { return v != 0; }),
                "missing or silent mission tune");
        auto theme = install::SmallFile(pack / "audio/THEME.wav");
        Require(install::Word(theme, 24) == 32000 && theme.size() == 44 + install::endGame.size / 16 * 56 &&
                    install::Word(theme, 40) == theme.size() - 44 &&
                    std::any_of(theme.begin() + 44, theme.end(), [](u8 v) { return v != 0; }),
                "missing or silent ending theme");
        std::set<std::string> cinematics;
        unsigned captions = 0;
        for (auto& stream : install::sceneStreams)
        {
            const std::string key = stream.scene;
            CCutsceneData scene(anim, key);
            Require(cinematics.insert(key).second && !scene.m_Frames.empty() && !scene.m_Clips.empty(),
                    "bad scene");
            Require(fs::file_size(pack / "audio" / (key + ".wav")) == 44 + stream.size / 16 * 56, "bad scene PCM");
            for (auto& c : scene.m_Captions)
            {
                Require(keys.contains(c.key), "missing GXT caption " + c.key);
                ++captions;
            }
        }
        CCutsceneData intro(anim, "INTRO");
        Require(intro.m_Clips.contains("intro_point") && cinematics.size() == 48, "scene inventory");
        if (coreOnly)
        {
            std::cout << "Verified core receipt, " << image.m_Segments.size() << " script segments, "
                      << cinematics.size() << " scene streams and " << captions << " GXT captions\n";
            return 0;
        }
        auto scenes = ReadCutsceneIndex(data);
        for (auto& s : scenes)
        {
            auto file = pack / ".install/retarget" / s.folder / "actors.bin";
            std::ifstream in(file, std::ios::binary);
            u32 header[3];
            Require(in.read((char*)header, sizeof(header)) && !memcmp(header, "ACT2", 4) &&
                        header[1] == s.frames && header[2] == s.count &&
                        fs::file_size(file) == 12 + s.count * (24 + s.frames * 24) && cinematics.contains(s.key),
                    "invalid actor binding " + s.key);
        }
        Require(!fs::exists(data / "story.dat") || scenes.size() == 48, "partial cast archive");
        std::cout << "Verified 49 archives, " << captions << " GXT captions, " << scenes.size()
                  << " actor sets, 5 HUD dictionaries, 131 particle textures and the completion cue\n";
        std::cout << "Verified installed core and " << image.m_Segments.size() << " segments\n";
        return 0;
    }
    if ((argc == 3 || (argc == 4 && std::string(argv[3]) == "--repair")) &&
        std::string(argv[1]) == "--upgrade-lab")
    {
        const fs::path root = "build/sandbox/update/gtavcs";
        install::CGameInstaller task(root);
        task.m_Host = fs::absolute("build/sandbox");
        task.m_SourcePath = fs::absolute(argv[2]);
        task.m_bConsent = argc == 4;
        task.Install();
        Require(install::Ready(root), "sandbox installation failed");
        install::CPackageLocator::Publish(fs::absolute(root), eStory::VCS, [] {}, task.m_bConsent);
        if (!task.m_nWritten && !task.m_nReused)
            std::cout << "Verified existing core. No conversion needed.\n";
        else
            std::cout << "Installed " << task.m_nWritten << " new files. Reused " << task.m_nReused << "\n";
        return 0;
    }
    Require(argc >= 2, "missing test directory");
    fs::path root = fs::absolute(argv[1]).lexically_normal();
    Require(root.parent_path() == fs::absolute("build").lexically_normal() &&
                root.filename().string().starts_with("iso-test-"),
            "not a test path");
    if (argc == 3 && std::string_view(argv[2]) == "--prepare-host")
    {
        install::PrepareMissionPack(root);
        return 0;
    }
    std::string last;
    bool cancel = false;
    auto update = [&](const std::string& file, uint64_t n, uint64_t total)
    {
        if (file != last)
        {
            std::cout << n << "/" << total << " " << file << std::endl;
            last = file;
        }
        if ((argc >= 3 && file == argv[2]) || (argc == 4 && file == argv[3]))
            cancel = true;
    };
    install::CGameInstaller task(root, update, [&]() { return cancel; });
    if (argc >= 3 && std::string_view(argv[2]) == "--legacy-vehicles")
    {
        task.m_bConsent = argc == 4 && std::string_view(argv[3]) == "--repair";
        install::Directories(root, task.m_Work.lexically_relative(root));
        install::StageLegacyVehicles(task);
        std::cout << "Staged " << task.m_nWritten << " files" << std::endl;
        return 0;
    }
    if ((argc >= 3 && std::string_view(argv[2]) == "--full") || fs::exists(root / ".install/runtime.lst"))
        task.m_Host = fs::absolute("build/sandbox");
    task.m_bConsent = argc >= 3 && std::string(argv[2]) == "--repair";
    task.Install();
    Require(install::Ready(root), "missing core");
    scm::CScriptImage im;
    im.Load(root / "data", true);
    for (u32 i = 0; i < im.m_Segments.size(); i++)
        im.LoadMission(i);
    std::cout << "Loaded " << im.m_Segments.size() << " segments. Written " << task.m_nWritten << ", reused "
              << task.m_nReused << std::endl;
}
catch (const install::Cancelled&)
{
    return 2;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << std::endl;
    return 1;
}

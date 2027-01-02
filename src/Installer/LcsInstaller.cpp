#include "Installer/LcsInstaller.h"
#include "Installer/LcsModelArchive.h"
#include "Installer/LcsWorldBank.h"
#include "Installer/LcsHudConverter.h"
#include "Installer/HostConverter.h"
#include "Installer/LcsPlayerArchive.h"
#include "Installer/LcsAnimationConverter.h"
#include "Installer/LcsMediaConverter.h"
#include "Installer/LcsAudioConverter.h"
#include "Installer/LcsTableConverter.h"
#include "Installer/LibertyWorld.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/VehicleConverter.h"
#include "Installer/SoundBank.h"
#include "Scripts/ScriptImage.h"

namespace stories::install
{
    namespace
    {
        constexpr char Receipt[] = ".install/lcs.lst";

        struct tOutput
        {
            std::string group, hash;
            u32 size;
            std::string name;
        };

        std::vector<tOutput> ReadInventory(const Bytes& bytes, bool allowPrevious = false)
        {
            const auto digest = Hash256(bytes);
            const bool runtime11 = digest == "be294b3cd0149b86ae25d8db17d393c823c2fcaa91520a14e358b07c29f94ab3";
            const bool runtime12 = digest == "76e029af5988aa4c003fe3f1b6e7717bd4d6e4da7ae50875b79663f04487dfb4";
            const bool runtime13 = digest == "d07666a5236861e24f64a8def5672e05df392fe8db14e3f2c5557a91858e0c5b";
            const bool runtime14 = digest == "85c8e3f62a9fa5abc6f3aceab5b75d25c8e93f7be105539b7cfe345765399551";
            const bool runtime15 = digest == "2629f579408f0b4bff9a832bc101c314920255eeee0035b6ae3dca73e50bf656";
            const bool runtime16 = digest == "0438d606fd5b935f415502f37ffc23a5f8d41d148025fa48f54d60d7232c2cec";
            const bool previous = digest == "a4e9363a20f6022c2af13bea749f39f3cc49439845a4c5d0209dbf58a663ddb4";
            const bool current = digest == "9772201c903a597c4e53a0126360ca09a7c525cc39d088df9924a51b6b03e7bb";
            Require(current || (allowPrevious && (runtime11 || runtime12 || runtime13 || runtime14 || runtime15 ||
                                                  runtime16 || previous)),
                    "LCS inventory does not match this converter: " + digest);
            std::istringstream input(std::string(bytes.begin(), bytes.end()));
            std::string line;
            Require(std::getline(input, line) && line == LcsRevision, "Outdated LCS installation");
            std::vector<tOutput> files;
            std::set<std::string> found;
            const std::set<std::string> groups{"tables",
                                               "models2",
                                               "world",
                                               "animation",
                                               "textures",
                                               "audio",
                                               runtime11   ? "runtime11"
                                               : runtime12 ? "runtime12"
                                               : runtime13 ? "runtime13"
                                               : runtime14 ? "runtime14"
                                               : runtime15 ? "runtime15"
                                               : runtime16 ? "runtime16"
                                                           : "runtime17",
                                               (current || previous) ? "host11"
                                               : runtime16           ? "host10"
                                               : runtime15           ? "host9"
                                                                     : "host8",
                                               "pcm",
                                               "particles",
                                               "radar"};
            while (std::getline(input, line))
            {
                std::istringstream row(line);
                tOutput entry;
                std::string extra;
                auto& name = entry.name;
                Require(row >> entry.group >> entry.hash >> entry.size >> name && !(row >> extra) &&
                            groups.contains(entry.group) && entry.size && entry.hash.size() == 64 &&
                            entry.hash.find_first_not_of("0123456789abcdef") == std::string::npos,
                        "Invalid LCS file record");
                Require(
                    name.size() < 120 &&
                        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./-") == std::string::npos &&
                        name.find("..") == std::string::npos && fs::path(name).generic_string() == name &&
                        (name.starts_with("data/") || name.starts_with("anim/") || name.starts_with("models/") ||
                         name.starts_with("text/") || name.starts_with("txd/") || name.starts_with("audio/") ||
                         name == ".install/streams.tsv" || name == ".install/roster.tsv" ||
                         name == ".install/timecyc.bin" || name.starts_with(".install/host/")) &&
                        found.insert(name).second,
                    "Invalid LCS output path");
                // Keep the signed-off decoder inventory intact. Only the installed destination differs.
                if (name == "data/handling.tsv")
                    name = HandlingConfig;
                files.push_back(std::move(entry));
            }
            for (auto file : {"data/main.scm",         "data/script/missions.sha256",
                              "data/object.dat",       "data/city.dat",
                              "models/gta3.img",       "models/gta3.dir",
                              "data/maps/city.col",    "anim/blocks.tsv",
                              "anim/cuts.img",         "audio/streams.tsv",
                              "text/english.gxt",      "txd/fonts.txd",
                              "data/timecyc.dat",      "data/water.dat",
                              "data/paths/roads.dat",  "data/paths/ped.dat",
                              "data/paths/pedgrp.dat", "audio/sfx/pcm.tsv",
                              "audio/sfx/speech.tsv",  "data/map.zon",
                              "data/info.zon",         "data/radar.tsv",
                              "models/radar.img",      "data/lcsicons.tsv",
                              "models/lcsicons.txd",   "data/lcworld.dat",
                              "data/maps/lcworld.ide", "models/lcworld.img",
                              "models/lcparticle.txd", "txd/loadsc0.txd",
                              "txd/loadsc1.txd",       "txd/loadsc2.txd",
                              "txd/loadsc3.txd"})
                Require(found.contains(file), std::string("Missing LCS asset ") + file);
            return files;
        }

        void ShowSplash(CGameInstaller& task, const fs::path& base)
        {
            if (!task.m_Background)
                return;
            auto path = base / "txd/loadsc1.txd";
            Safe(base);
            Safe(path.parent_path());
            Safe(path);
            if (!fs::is_regular_file(path) || fs::file_size(path) != 1048744)
                return;
            const auto txd = SmallFile(path);
            if (Hash256(txd) == "55b702c28a37781e1b2ba4d018cd1ccc740c7f796e1bd515834eca4d2f664f7f")
            {
                task.m_Background(Bytes(txd.begin() + 144, txd.begin() + 144 + 1048576));
                task.m_Background = {};
            }
        }

        unsigned ValidateAssets(const fs::path& root)
        {
            scm::CScriptImage image;
            image.Load(root / "data", true, eStory::LCS);
            for (u32 i = 0; i < image.Profile().count; ++i)
                image.LoadMission(i);
            unsigned members = CheckArchive(root / "models/gta3.img", true);
            const auto tiles = CheckArchive(root / "models/radar.img", false);
            Require(tiles == 144, "Incomplete LCS radar grid");
            members += tiles;
            members += CheckArchive(root / "models/lcworld.img", false);
            members += CheckArchive(root / "models/lcplayer.img", false);
            std::ifstream lists(root / "data/city.dat");
            std::string type, path;
            std::set<std::string> archives;
            while (lists >> type >> path)
            {
                Require(path.starts_with("UPDATE\\GTALCS\\") && path.find("..") == std::string::npos &&
                            path.find(':') == std::string::npos,
                        "Invalid LCS load list");
                const auto local = root / path.substr(sizeof("UPDATE\\GTALCS\\") - 1);
                Require(fs::is_regular_file(local), "Missing LCS reference " + path);
                if (type == "IMG")
                {
                    Require(archives.insert(path).second, "Duplicate LCS archive");
                    members += CheckArchive(local, false);
                }
                else
                    Require(type == "IDE" || type == "IPL", "Invalid LCS directive");
            }
            Require(archives.size() == 4, "Incomplete Liberty City archive list");
            return members;
        }

        bool Installed(CGameInstaller& task)
        {
            const auto receipt = task.m_Root / Receipt;
            Safe(receipt);
            if (!fs::is_regular_file(receipt))
                return false;
            try
            {
                auto files = ReadInventory(SmallFile(receipt), !task.m_bConsent);
                task.m_Total = 0;
                task.m_Done = 0;
                for (const auto& file : files)
                    task.m_Total += file.size;
                for (const auto& file : files)
                {
                    auto path = task.m_Root;
                    for (const auto& part : fs::path(file.name))
                    {
                        path /= part;
                        Safe(path);
                    }
                    task.Report("Checking installed LCS files");
                    if (!task.IsValid(path, file.size, file.hash))
                        return false;
                    task.m_Done += file.size;
                }
                task.m_nVerifiedMembers = ValidateAssets(task.m_Root);
                task.m_nReused = unsigned(files.size());
                return true;
            }
            catch (const Cancelled&)
            {
                throw;
            }
            catch (const std::runtime_error&)
            {
                return false;
            }
        }
    } // namespace

    bool VerifiedLcsInstallUnchanged(const fs::path& root)
    {
        try
        {
            Safe(root.parent_path().parent_path());
            Safe(root.parent_path());
            Safe(root);
            Safe(root / ".install");
            const auto receipt = root / Receipt;
            tInstallStamp stamp;
            if (!stamp.Read(receipt))
                return false;
            // The small signed-off inventory pins the converter and the exact file set.
            // Check parent directories once. FileStamp rejects reparse points on the files.
            std::set<fs::path> checked;
            for (const auto& entry : ReadInventory(SmallFile(receipt), true))
            {
                const auto path = root / entry.name;
                for (auto dir = path.parent_path(); dir != root && !dir.empty() && checked.insert(dir).second;
                     dir = dir.parent_path())
                    Safe(dir);
                if (!stamp.Matches(path, entry.size))
                    return false;
            }
            return true;
        }
        catch (const std::runtime_error&)
        {
            return false;
        }
    }

    // A repaired file may be newer than an unchanged receipt. Only advance
    // the receipt after a successful full check or a committed transaction.
    static void RefreshReceipt(const fs::path& root)
    {
        if (VerifiedLcsInstallUnchanged(root))
            return;
        std::error_code error;
        fs::last_write_time(root / Receipt, fs::file_time_type::clock::now(), error);
    }

    bool LcsReady(CGameInstaller& installer)
    {
        return Installed(installer);
    }

    void InstallLcs(CGameInstaller& task, bool verifyOnly)
    {
        const auto root = fs::absolute(task.m_Root);
        const auto host = root.parent_path().parent_path();
        Require(root.parent_path().filename() == "update", "Bad LCS install root");
        Safe(host);
        Safe(root.parent_path());
        Safe(root);
        Safe(root / ".install");
        if (!verifyOnly)
            MigrateVehicleTables(task, true);
        ShowSplash(task, root);
        if (Installed(task))
        {
            if (!verifyOnly)
                RefreshReceipt(root);
            return;
        }
        Require(!verifyOnly, "Missing, outdated or damaged LCS installation");
        const auto source = task.m_SourcePath.empty() ? root / LcsDiscName : task.m_SourcePath;
        Safe(source);
        Require(fs::is_regular_file(source), std::string("Place this ISO in update\\gtalcs\n") + LcsDiscName);
        CISOReader disc(source, eStory::LCS);
        disc.VerifyImage(LibertyImageHash, [&] { task.Report("Checking LCS US PS2 ISO"); });
        disc.GameData();
        const auto& profile = GetStoryProfile(eStory::LCS);
        Require(Hash256(disc.Read(disc.Find(profile.script))) == profile.digest, "Unexpected LCS MAIN.SCM");
        task.m_Work = root / ".install" / LcsRevision;
        auto decoder = task.m_Work / "decoder";
        Directories(root.parent_path(), decoder.lexically_relative(root.parent_path()));
        for (const auto& entry : fs::recursive_directory_iterator(decoder))
            Safe(entry.path());
        // Put counts bytes. Keep a byte budget until the region decoder reports percentages.
        constexpr Size MiB = 1ULL << 20;
        task.m_Total = 1024 * MiB;
        task.m_Done = 0;
        task.Report("Reading the Liberty City Stories disc");
        CLcsMediaConverter media(disc, decoder, [&] { task.Report("Converting LCS textures"); });
        media.Textures();
        ShowSplash(task, decoder / "textures");
        Directories(decoder, "models2");
        task.m_Done = 2 * task.m_Total / 100;
        auto pose =
            CLcsModelArchive::Convert(disc, decoder / "models2", [&] { task.Report("Converting LCS models"); });
        task.m_Done = 18 * task.m_Total / 100;
        const auto animation = CLcsAnimationConverter(disc, task, std::move(pose)).Convert();
        CLcsHudConverter hud(disc, [&] { task.Report("Converting LCS radar and effects"); });
        const auto mediaRows = hud.Convert(task);
        task.Report("Converting LCS collision banks and entities");
        CLcsWorldBank(disc, decoder / "physics").Convert();
        task.m_Total = 100;
        task.m_Done = 30;
        ConvertLibertyWorld(disc, decoder, decoder / "models2",
                            [&](unsigned percent, const std::string& label)
                            {
                                task.m_Done = percent;
                                task.Report(label);
                            });
        // Reserve 10% for staging the native audio, PCM and table banks.
        task.m_Total = 12800 * MiB;
        task.m_Done = task.m_Total * 78 / 100;
        // Inventory order follows the original installation receipt, independently
        // of the order in which the converter stages run.
        const auto output = decoder / "host11";
        Directories(decoder, "host11");
        task.Report("Building LCS streaming directories");
        CHostConverter(host, output).Liberty(decoder / "runtime17/data/lcworld.dat");
        CLcsPlayerArchive::Convert(host, decoder / "models2", output,
                                   [&] { task.Report("Binding LCS pedestrians"); });
        auto groups = mediaRows;
        for (const std::string group : {"host11", "models2", "textures", "world", "runtime17"})
        {
            const auto base = decoder / group;
            for (const auto& file : fs::recursive_directory_iterator(base))
            {
                Safe(file.path());
                if (file.is_directory())
                    continue;
                const auto name = file.path().lexically_relative(base).generic_string();
                // Earlier interrupted installs can contain the private PS2 radar bank.
                if (group == "world" && (name == "models/radar.img" || name == "data/radar.tsv"))
                    continue;
                if (group == "models2" && name == "player.dff")
                    continue; // Old staging directories may still have the private bind mesh.
                const auto size = file.file_size();
                Require(size && size <= UINT32_MAX && file.is_regular_file() &&
                            fs::hard_link_count(file.path()) == 1,
                        "Invalid LCS converter output");
                std::ifstream stream(file.path(), std::ios::binary);
                CDigest digest;
                for (Size offset = 0; offset < size;)
                {
                    task.Report("Checking LCS " + group);
                    const u32 count = std::min<Size>(size - offset, task.m_Buffer.size());
                    Require(bool(stream.read(reinterpret_cast<char*>(task.m_Buffer.data()), count)),
                            "Short LCS resource");
                    digest.Add(task.m_Buffer.data(), count);
                    offset += count;
                }
                groups[group].emplace(name, group + " " + digest.Finish() + " " + std::to_string(size) + " " +
                                                name + "\n");
            }
        }
        const auto collect = [&](const std::string& group)
        {
            std::string rows;
            for (const auto& [name, row] : groups.at(group))
                rows += row;
            return rows;
        };
        const auto tables = CLcsTableConverter(disc, task).Convert();
        const auto audio = CLcsAudioConverter(disc, task).Convert();
        const auto pcm = ConvertLcsSoundBanks(disc, &task);
        const auto receipt =
            AsBytes(std::string(LcsRevision) + "\n" + tables + collect("models2") + collect("world") +
                    collect("radar") + animation + collect("textures") + collect("particles") + audio +
                    collect("runtime17") + collect("host11") + std::string(pcm.begin(), pcm.end()));
        const auto audit = decoder / "candidate.lst";
        Safe(audit);
        std::ofstream(audit, std::ios::binary)
            .write(reinterpret_cast<const char*>(receipt.data()), receipt.size());
        const auto files = ReadInventory(receipt);
        task.m_Total = receipt.size();
        for (const auto& file : files)
            if (!task.m_Expected.contains(file.name))
                task.m_Total += file.size;
        task.m_Done = task.m_Total * 88 / 12;
        task.m_Total += task.m_Done;
        for (const auto& file : files)
        {
            if (task.m_Expected.contains(file.name))
                continue;
            const auto path =
                decoder / file.group / (file.name == HandlingConfig ? "data/handling.tsv" : file.name);
            Safe(path);
            std::ifstream input(path, std::ios::binary);
            task.Stage(
                file.name, file.size, file.hash, [&](Size, u8* data, u32 bytes)
                { Require(bool(input.read(reinterpret_cast<char*>(data), bytes)), "Short LCS decoder output"); });
        }
        task.Put(Receipt, receipt);
        task.Publish([&] { task.m_nVerifiedMembers = ValidateAssets(root); });
        RefreshReceipt(root);
        task.Report("Liberty City Stories assets verified");
    }
} // namespace stories::install

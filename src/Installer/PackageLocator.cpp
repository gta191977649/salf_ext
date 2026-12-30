#include "Core/GameResources.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/PackageLocator.h"
#include "Installer/VehicleConverter.h"
#include "Installer/TrafficConverter.h"
#include "Installer/CollisionConverter.h"
#include "Installer/SoundBank.h"
#include "Installer/DiscConversion.h"
#include "Installer/Installer.h"

namespace stories::install
{
    fs::path CPackageLocator::Disc(const fs::path& root, eStory game)
    {
        fs::path disc;
        for (auto& item : fs::directory_iterator(root))
        {
            if (_wcsicmp(item.path().extension().c_str(), L".iso") || !item.is_regular_file())
                continue;
            Safe(item.path());
            try
            {
                CISOReader check(item.path(), game);
            }
            catch (const std::exception&)
            {
                continue;
            }
            Require(disc.empty(), "Multiple matching Stories discs in " + root.string());
            disc = item.path();
        }
        return disc;
    }

    fs::path CPackageLocator::Find(const fs::path& host, eStory game, bool installedOnly)
    {
        auto update = host / "update";
        Safe(update);
        const bool lcs = game == eStory::LCS;
        const std::string tag = lcs ? "LCS" : "VCS";
        std::vector<fs::path> candidates, unknown;
        for (auto& item : fs::directory_iterator(update))
        {
            auto root = item.path();
            if (!item.is_directory() || (GetFileAttributesW(root.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            const auto dat = root / "data/gta.dat";
            const bool vcsReceipt = fs::is_regular_file(root / ".install/core.sha256");
            const bool lcsReceipt = fs::is_regular_file(root / ".install/lcs.lst");
            if (!fs::exists(dat))
            {
                if (lcs ? lcsReceipt : vcsReceipt)
                    candidates.push_back(root);
                else if (!vcsReceipt && !lcsReceipt)
                    unknown.push_back(root);
                continue;
            }
            Safe(root / "data");
            Safe(dat);
            std::ifstream file(dat);
            std::string title;
            for (std::string line; std::getline(file, line);)
            {
                std::istringstream row(line);
                std::string key, role, extra;
                if (!(row >> key >> role) || key != "#STORIES" || role != "GAME")
                    continue;
                Require(title.empty() && (row >> title) && (title == "VCS" || title == "LCS") && !(row >> extra),
                        "Invalid game marker " + dat.string());
            }
            Require((!vcsReceipt || title == "VCS") && (!lcsReceipt || title == "LCS"),
                    "Game marker conflicts with receipt " + dat.string());
            if (title == tag)
                candidates.push_back(root);
        }
        if (candidates.empty() && !installedOnly)
            for (auto& root : unknown)
                if (!Disc(root, game).empty())
                    candidates.push_back(root);
        Require(candidates.size() == 1, candidates.empty() ? "No " + tag + " package or verified ISO under update"
                                                           : "Multiple " + tag + " packages under update");
        return candidates.front();
    }

    namespace
    {
        constexpr auto Receipt = ".install/package.sha256";
        struct tOutput
        {
            std::string hash;
            u32 length;
            std::string file;
        };
        std::vector<tOutput> Inventory(const fs::path& folder, eStory game, bool legacy = false)
        {
            std::ifstream in(folder / Receipt);
            std::string header;
            Require(std::getline(in, header) &&
                        (header == (game == eStory::VCS ? "STORIES 1 VCS" : "STORIES 8 LCS") ||
                         (legacy && game == eStory::LCS &&
                          (header == "STORIES 4 LCS" || header == "STORIES 5 LCS" || header == "STORIES 6 LCS" ||
                           header == "STORIES 7 LCS"))),
                    "Invalid Stories package revision");
            std::vector<tOutput> outputs;
            std::set<std::string> names;
            for (std::string line; std::getline(in, line);)
            {
                std::istringstream row(line);
                auto& item = outputs.emplace_back();
                std::string extra;
                auto& name = item.file;
                Require(
                    row >> item.hash >> item.length >> name && !(row >> extra) && item.length &&
                        item.hash.size() == 64 &&
                        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./") == std::string::npos &&
                        name.find("..") == std::string::npos && names.insert(name).second &&
                        (name == ".install/handling.cfg" || name == ".install/stock.dat" ||
                         name == "audio/config/radio.dat" || name == "data/slots/default.dat" ||
                         name == "data/slots/models.tsv" || name == "data/slots/peds.ide" ||
                         name == "data/slots/outfits.tsv" || name == "data/slots/doors.ide" ||
                         name == "data/slots/object.dat" || name == "data/slots/pedmodels.tsv" ||
                         name == "data/slots/vehicles.ide" || name == "data/slots/host.dir" ||
                         name == "models/slots/gta3.img" || name == "models/slots/baxter.img" ||
                         name == "data/full/default.dat" || name == "data/full/weap.ide" ||
                         name == "data/full/peds.ide" || name == "data/full/legacy.tsv" ||
                         name == "data/full/models.tsv" || name == "data/full/bindings.tsv" ||
                         name == "data/full/world.ide" || name == "data/full/gta3.dir" ||
                         name == "data/full/gta_int.dir" || name == "models/full/gta3.img" ||
                         name == "models/full/world.img" ||
                         (name.starts_with("data/full/w") && name.ends_with(".ipl") && name.size() == 16 &&
                          name[11] >= '0' && name[11] <= '9') ||
                         name == "data/paths/transit.dat" || name == "data/stock.dat" ||
                         name == "models/world.img" || name == "data/maps/world.ide" ||
                         name == "data/maps/models.tsv" || name == "data/maps/slots/baxter.ide" ||
                         name == "data/maps/slots/objects.tsv" || name == "data/maps/slots/world.ide" ||
                         name == "data/maps/slots/models.tsv" || name == "data/maps/slots/bindings.tsv" ||
                         (name.starts_with("data/maps/slots/w") && name.ends_with(".ipl") && name.size() == 22 &&
                          name[17] >= '0' && name[17] <= '9') ||
                         (name.starts_with("data/maps/w") && name.ends_with(".ipl") && name.size() == 16)),
                    "Invalid Stories package record " + line);
            }
            for (const auto key : {".install/handling.cfg", ".install/stock.dat", "models/world.img",
                                   "data/maps/world.ide", "data/maps/models.tsv", "data/maps/w0.ipl"})
                Require(names.contains(key), "Incomplete Stories package");
            return outputs;
        }

        bool Ready(CGameInstaller& task, eStory game, bool legacy)
        {
            const auto& root = task.m_Root;
            tInstallStamp stamp;
            if (!stamp.Read(root / Receipt))
                return false;
            for (const auto& item : Inventory(root, game, legacy))
            {
                const auto path = root / item.file;
                if (!stamp.Matches(path, item.length) && !task.IsValid(path, item.length, item.hash))
                    return false;
            }
            return true;
        }
    } // namespace

    void CPackageLocator::Stage(const fs::path& root, const fs::path& work, eStory game,
                                const std::function<void()>& poll)
    {
        const auto tool = root.parent_path().parent_path() / "scripts/StoriesInstaller.exe";
        const bool liberty = game == eStory::LCS;
        CISOReader source(Disc(root, game), game);
        ConvertVehicleCollisions(source, liberty, work);
        const auto args = L"\"" + tool.wstring() + L"\" --stories-package \"" + root.wstring() + L"\" " +
                          (liberty ? L"LCS" : L"VCS");
        RunDiscWorker(tool, work, args, poll);
        const auto outputs = Inventory(work, game);
        FinalizeVehiclePackage(work, liberty, poll);

        // The worker hashes its intermediate files. Only the ASI knows the
        // final tire diameters and world surface bytes published to the player.
        std::ofstream receipt(work / Receipt);
        receipt << (liberty ? "STORIES 8 LCS\n" : "STORIES 1 VCS\n");
        Bytes buffer(1024 * 1024);
        for (auto item : outputs)
        {
            if (item.file == "models/full/world.img" || (liberty && item.file == "data/slots/vehicles.ide"))
            {
                const auto path = work / item.file;
                item.length = fs::file_size(path);
                CDigest hash;
                std::ifstream in(path, std::ios::binary);
                for (u32 left = item.length; left;)
                {
                    poll();
                    const auto n = std::min<u32>(left, buffer.size());
                    Require(bool(in.read(reinterpret_cast<char*>(buffer.data()), n)),
                            "Short staged file " + item.file);
                    hash.Add(buffer.data(), n);
                    left -= n;
                }
                item.hash = hash.Finish();
            }
            receipt << item.hash << ' ' << item.length << ' ' << item.file << '\n';
        }
        receipt.close();
        Require(bool(receipt), "Failed to seal Stories package");
    }

    void CPackageLocator::Publish(const fs::path& root, eStory game, const std::function<void()>& poll,
                                  bool consent)
    {
        const auto live = root / "data/gta.dat";
        CGameInstaller task(root, {},
                            [&]
                            {
                                poll();
                                return false;
                            });
        task.m_bConsent = consent;
        Safe(root / ".install");
        Safe(root / Receipt);
        const bool existing = fs::exists(live);
        if (existing && !fs::exists(root / Receipt))
            return; // Independently maintained package.
        std::string revision;
        if (game == eStory::LCS)
            std::getline(std::ifstream(root / Receipt), revision);
        const bool upgrade = revision == "STORIES 1 LCS" || revision == "STORIES 2 LCS";
        // Preserve existing packages for disc-free starts. Rebuild both the
        // sector data and its published SA archive on backup-and-repair.
        const bool previous =
            revision == "STORIES 4 LCS" || revision == "STORIES 5 LCS" || revision == "STORIES 6 LCS" ||
            revision == "STORIES 7 LCS";
        const bool legacy = previous && (!consent || Disc(root, game).empty());
        // An interrupted repair can leave a valid archive from an older
        // sector conversion. Its own manifest alone cannot detect that.
        const auto decoded = root / ".install/lcs.lst";
        const bool changed = consent && game == eStory::LCS && fs::exists(decoded) && fs::exists(root / Receipt) &&
                             fs::last_write_time(decoded) > fs::last_write_time(root / Receipt);
        const bool ready = !changed && !upgrade && revision != "STORIES 3 LCS" &&
                           (!previous || legacy) && Ready(task, game, legacy);
        const bool liberty = game == eStory::LCS;
        const bool physics = !fs::is_regular_file(root / VehiclePhysics);
        const bool engines =
            liberty && (!fs::is_regular_file(root / LibertyEngines) || !fs::is_regular_file(root / VehicleAudio));
        fs::path image;
        const bool doors = !fs::is_regular_file(root / DoorProfiles);
        const bool tuning = !fs::is_regular_file(root / VehicleAudioTuning);
        const bool drivers = liberty && !fs::is_regular_file(root / LibertyDrivers);
        if (physics || engines || doors || tuning || drivers)
            image = Disc(root, game);
        // Installed packages can still run after their original disc is removed.
        if (ready && existing && fs::is_regular_file(root / "data/handling.cfg") && image.empty())
            return;
        auto work = root / ".install" /
                    ("publish-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        Require(fs::create_directory(work), "Cannot create package staging area");
        task.m_Work = work;
        try
        {
            if (!ready)
            {
                Stage(root, work, game, poll);
                for (const auto& output : Inventory(work, game))
                {
                    const auto& name = output.file;
                    Directories(root, fs::path(name).parent_path());
                    Safe(root / name);
                    Require(task.IsValid(work / name, output.length, output.hash), "Bad staged file " + name);
                    if (task.IsValid(root / name, output.length, output.hash))
                        continue;
                    const bool replace = fs::exists(root / name);
                    if (replace && !consent)
                        throw std::runtime_error("Backup required to repair " + name);
                    task.m_Pending.push_back({name, output.hash, replace});
                }
                CheckArchive(work / "models/world.img", false);
                task.m_Pending.push_back({Receipt, {}, fs::exists(root / Receipt)});
            }
            if (!fs::exists(root / "data/handling.cfg"))
            {
                Directories(work, "data");
                fs::copy_file((ready ? root : work) / ".install/handling.cfg", work / "data/handling.cfg");
                task.m_Pending.push_back({"data/handling.cfg", {}, false});
            }
            if (!image.empty())
            {
                CISOReader source(image, game);
                if (drivers)
                    task.Put(LibertyDrivers, ConvertLibertyDrivers(source));
                if (physics)
                    task.Put(VehiclePhysics, ConvertVehiclePhysics(source, liberty));
                if (tuning)
                    task.Put(VehicleAudioTuning, ConvertVehicleAudioTuning(source, liberty));
                if (doors)
                    task.Put(DoorProfiles, ConvertDoorProfiles(source, liberty));
                if (engines)
                {
                    auto [samples, settings] = ConvertLibertyEngines(source);
                    task.Put(LibertyEngines, samples);
                    task.Put(VehicleAudio, settings);
                }
            }
            if (!existing || upgrade)
            {
                // The worker checked the old list against the generated manifest.
                Require(!existing || consent, "Backup required to upgrade the LCS world list");
                Directories(work, "data");
                fs::copy_file((ready ? root : work) / ".install/stock.dat", work / "data/gta.dat");
                task.m_Pending.push_back({"data/gta.dat", {}, existing});
            }
            else if (liberty && !ready && consent)
            {
                // Keep custom directives. A repacked page can move between the
                // base and remapped IPL sets when its first model ID changes.
                std::ifstream source(live, std::ios::binary);
                std::string list{std::istreambuf_iterator<char>(source), {}};
                std::ifstream stock(work / ".install/stock.dat");
                std::map<std::string, std::string> declarations;
                for (std::string row; std::getline(stock, row);)
                {
                    if (row.starts_with("#STORIES TRANSIT "))
                        declarations.emplace("TRANSIT", row);
                    if (row.starts_with("#STORIES LCS_SAMPLERS "))
                        declarations.emplace("LCS_SAMPLERS", row);
                }
                Require(source && stock.eof() && declarations.contains("TRANSIT"), "Missing transit declaration");
                const auto original = list;
                if (previous || changed)
                {
                    std::ifstream prior(root / ".install/stock.dat");
                    std::map<std::string, std::string> pages;
                    stock.clear();
                    stock.seekg(0);
                    for (std::string row; std::getline(stock, row);)
                        if (row.starts_with("IPL UPDATE\\"))
                            pages[fs::path(row).filename().string()] = row;
                    // Only replace complete stock lines. Retire the old tail
                    // page when fewer cells fit into a smaller placement set.
                    for (std::string row; std::getline(prior, row);)
                    {
                        if (!row.starts_with("IPL UPDATE\\"))
                            continue;
                        const auto pos = list.find("\n" + row);
                        if (pos == std::string::npos)
                            continue;
                        const auto end = pos + 1 + row.size();
                        if (end < list.size() && list[end] != '\r' && list[end] != '\n')
                            continue;
                        const auto page = pages.find(fs::path(row).filename().string());
                        if (page != pages.end())
                            list.replace(pos + 1, row.size(), page->second);
                        else
                        {
                            const auto next = list.find('\n', end);
                            list.erase(pos + 1, next == std::string::npos ? next : next - pos);
                        }
                    }
                }
                const auto first = list.find_first_not_of(" \t\r\n");
                std::istringstream lines(list);
                for (std::string line; std::getline(lines, line);)
                {
                    std::istringstream fields(line);
                    std::string directive, role;
                    if (fields >> directive >> role && directive == "#STORIES")
                        declarations.erase(role);
                }
                if (!declarations.empty() && first != std::string::npos)
                {
                    const auto end = list.find('\n', first);
                    Require(end != std::string::npos, "Incomplete LCS world list");
                    for (const auto& [role, row] : declarations)
                        list.insert(end + 1, row + (list[end - 1] == '\r' ? "\r\n" : "\n"));
                }
                if (list != original)
                    task.Put("data/gta.dat", Bytes(list.begin(), list.end()));
            }
            task.Publish(
                [&]
                {
                    CGameResources checked(root, game);
                    if (!ready)
                        fs::last_write_time(root / Receipt, fs::file_time_type::clock::now());
                });
        }
        catch (...)
        {
            std::error_code ec;
            fs::remove_all(work, ec);
            throw;
        }
        std::error_code ec;
        fs::remove_all(work, ec);
    }
} // namespace stories::install

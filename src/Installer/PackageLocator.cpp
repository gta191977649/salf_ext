#include "Core/GameResources.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/PackageLocator.h"
#include "Installer/WorldArchive.h"
#include "Installer/StoryPackage.h"
#include "Installer/PackageTables.h"
#include "Installer/LcsMediaConverter.h"
#include "Installer/VehicleConverter.h"
#include "Installer/TrafficConverter.h"
#include "Installer/TextureConverter.h"
#include "Installer/CollisionConverter.h"
#include "Installer/SoundBank.h"
#include "Installer/DiscConversion.h"
#include "Installer/Installer.h"

namespace stories::install
{
    fs::path CPackageLocator::Disc(const fs::path& root, eStory game, bool* found)
    {
        fs::path disc;
        if (!fs::is_directory(root))
            return {};
        for (auto& item : fs::directory_iterator(root))
        {
            if (_wcsicmp(item.path().extension().c_str(), L".iso") || !item.is_regular_file())
                continue;
            if (found)
                *found = true;
            try
            {
                Safe(item.path());
                CISOReader check(item.path(), game);
            }
            catch (const std::exception&)
            {
                continue;
            }
            if (found && !disc.empty())
                return {};
            Require(disc.empty(), "Multiple matching Stories discs in " + root.string());
            disc = item.path();
        }
        return disc;
    }

    fs::path CPackageLocator::Find(const fs::path& host, eStory game, bool installedOnly, bool allowMissing)
    {
        auto update = host / "update";
        Safe(update);
        if (allowMissing && !fs::exists(update))
            return {};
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
        if (allowMissing && candidates.empty())
            return {};
        Require(candidates.size() == 1, candidates.empty() ? "No " + tag + " package or verified ISO under update"
                                                           : "Multiple " + tag + " packages under update");
        return candidates.front();
    }

    namespace
    {
        constexpr auto Receipt = ".install/package.sha256";
        constexpr auto LibertyObjects = "data/slots/object.dat";

        // SLUS-21423 keeps explosive identities outside GAME.DTZ object
        // physics (IsExplosiveThingModel in reLCS). Resolve the
        // original names through the final object slots, never the map pages.
        Bytes LibertyObjectProfiles(const fs::path& folder)
        {
            std::ifstream bindings(folder / "data/full/bindings.tsv");
            std::set<std::string> explosive;
            for (std::string line; std::getline(bindings, line);)
            {
                std::istringstream row(line);
                std::string kind, source, slot, alias, model, hash, name;
                if (row >> kind >> source >> slot >> alias >> model >> hash >> name && kind == "object" &&
                    (name == "barrel4" || name == "petrolpump" || name == "washgaspump"))
                    explosive.insert(model);
            }
            Require(bindings.eof() && !explosive.empty(), "Missing LCS explosive model bindings");
            std::ifstream profiles(folder / LibertyObjects);
            std::ostringstream output;
            for (std::string line; std::getline(profiles, line);)
            {
                std::istringstream row(line);
                std::string model;
                if (row >> model && explosive.erase(model))
                {
                    std::array<std::string, 23> fields;
                    for (auto& field : fields)
                        Require(bool(row >> field), "Incomplete LCS object profile " + model);
                    fields[7] = "20"; // Upgraded to SA breakable on geometry binding.
                    fields[10] = "1"; // Causes explosion.
                    fields[21] = "1"; // A bullet causes destruction on the first impact.
                    output << model;
                    for (const auto& field : fields)
                        output << ' ' << field;
                    output << '\n';
                }
                else
                    output << line << '\n';
            }
            Require(profiles.eof() && explosive.empty(), "Missing LCS explosive object profile");
            return AsBytes(output.str());
        }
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
                        (header == (game == eStory::VCS ? "STORIES 1 VCS" : "STORIES 10 LCS") ||
                         (legacy && game == eStory::LCS &&
                          (header == "STORIES 4 LCS" || header == "STORIES 5 LCS" || header == "STORIES 6 LCS" ||
                           header == "STORIES 7 LCS" || header == "STORIES 8 LCS" || header == "STORIES 9 LCS"))),
                    "Invalid Stories package revision");
            std::vector<tOutput> outputs;
            std::set<std::string> names;
            for (std::string line; std::getline(in, line);)
            {
                std::istringstream row(line);
                auto& item = outputs.emplace_back();
                std::string extra;
                auto& name = item.file;
                Require(row >> item.hash >> item.length >> name && !(row >> extra) && item.length &&
                            item.hash.size() == 64 &&
                            name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./") ==
                                std::string::npos &&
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
                             (game == eStory::VCS && name == "data/full/object.dat") ||
                             name == "data/full/gta_int.dir" || name == "models/full/gta3.img" ||
                             name == "models/full/world.img" ||
                             (name.starts_with("data/full/w") && name.ends_with(".ipl") && name.size() == 16 &&
                              name[11] >= '0' && name[11] <= '9') ||
                             name == "data/paths/transit.dat" || name == "data/stock.dat" ||
                             name == "models/world.img" || name == "data/maps/world.ide" ||
                             name == "data/maps/models.tsv" || name == "data/maps/slots/baxter.ide" ||
                             name == "data/maps/slots/objects.tsv" || name == "data/maps/slots/world.ide" ||
                             name == "data/maps/slots/models.tsv" || name == "data/maps/slots/bindings.tsv" ||
                             (name.starts_with("data/maps/slots/w") && name.ends_with(".ipl") &&
                              name.size() == 22 && name[17] >= '0' && name[17] <= '9') ||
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

    eDiscStatus CPackageLocator::CheckDisc(const fs::path& host, eStory game, fs::path& root, fs::path& source,
                                           const std::function<bool()>& cancel)
    {
        const bool liberty = game == eStory::LCS;
        const auto standard = host / "update" / (liberty ? "gtalcs" : "gtavcs");
        Safe(host / "update");
        if (root.empty())
        {
            Safe(standard);
            Require(!fs::exists(standard / "data/gta.dat") &&
                        !fs::exists(standard / (liberty ? ".install/core.sha256" : ".install/lcs.lst")),
                    "Stories installation directory occupied");
            root = standard;
            if (source.empty() && !fs::exists(standard))
            {
                const auto alternate = Find(host, game, false, true);
                if (!alternate.empty())
                    root = alternate;
            }
        }
        if (source.empty())
        {
            bool found = false;
            source = Disc(root, game, &found);
            if (source.empty())
                return found ? eDiscStatus::Invalid : eDiscStatus::Missing;
        }
        try
        {
            Safe(source);
            Require(!_wcsicmp(source.extension().c_str(), L".iso"), "Expected .iso");
            CISOReader disc(source, game);
            disc.VerifyImage(liberty ? LibertyImageHash : ViceImageHash,
                             [&]
                             {
                                 if (cancel())
                                     throw Cancelled{};
                             });
            return eDiscStatus::Valid;
        }
        catch (const Cancelled&)
        {
            throw;
        }
        catch (const std::exception&)
        {
            source.clear();
            return eDiscStatus::Invalid;
        }
    }

    bool CPackageLocator::Published(const fs::path& root, eStory game, const std::function<bool()>& cancel)
    {
        if (!fs::is_regular_file(root / "data/gta.dat"))
            return false;
        if (!fs::exists(root / Receipt))
            return true;
        CGameInstaller task(root, {}, cancel);
        try
        {
            return Ready(task, game, game == eStory::LCS);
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

    void CPackageLocator::Stage(const fs::path& root, const fs::path& work, eStory game,
                                const std::function<void()>& poll, const fs::path& sourcePath)
    {
        const bool liberty = game == eStory::LCS;
        const auto imagePath = sourcePath.empty() ? Disc(root, game) : sourcePath;
        {
            CISOReader source(imagePath, game);
            CPackageTables::Convert(root, work, source, liberty);
            ConvertVehicleCollisions(source, liberty, work);
            if (liberty)
                CLcsMediaConverter(source, work, poll).Wheels();
            CStoryPackage::Convert(root, work, source.GameData(), liberty, poll);
        }
        CWorldArchive::Convert(root, work, liberty, poll);
        FinalizeVehiclePackage(work, liberty, poll);
        if (liberty)
        {
            const auto profiles = LibertyObjectProfiles(work);
            std::ofstream file(work / LibertyObjects, std::ios::binary);
            file.write(reinterpret_cast<const char*>(profiles.data()), profiles.size());
            file.close();
            Require(bool(file), "Failed to write LCS object profiles");
        }

        // Hash the final payload once, after wheel dimensions and surface conversion.
        std::set<fs::path> outputs;
        for (const auto* group : {".install", "audio", "data", "models"})
        {
            Safe(work / group);
            for (const auto& entry : fs::recursive_directory_iterator(work / group))
            {
                Safe(entry.path());
                const auto name = entry.path().lexically_relative(work);
                if (entry.is_regular_file() && name != fs::path(Receipt))
                    outputs.insert(name);
            }
        }
        Safe(work / Receipt);
        std::ofstream receipt(work / Receipt);
        receipt << (liberty ? "STORIES 10 LCS\n" : "STORIES 1 VCS\n");
        Bytes buffer(1024 * 1024);
        for (const auto& name : outputs)
        {
            const auto path = work / name;
            const auto length = fs::file_size(path);
            Require(length && length <= UINT32_MAX, "Unexpected package file size");
            CDigest hash;
            std::ifstream in(path, std::ios::binary);
            for (u32 left = static_cast<u32>(length); left;)
            {
                poll();
                const auto n = std::min<u32>(left, buffer.size());
                Require(bool(in.read(reinterpret_cast<char*>(buffer.data()), n)),
                        "Short staged file " + name.string());
                hash.Add(buffer.data(), n);
                left -= n;
            }
            receipt << hash.Finish() << ' ' << length << ' ' << name.generic_string() << '\n';
        }
        receipt.close();
        Require(bool(receipt), "Failed to seal Stories package");
        Inventory(work, game);
    }

    void CPackageLocator::Publish(const fs::path& root, eStory game, const std::function<void()>& poll,
                                  bool consent, bool verifyOnly, const fs::path& sourcePath)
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
        const bool previous = revision == "STORIES 4 LCS" || revision == "STORIES 5 LCS" ||
                              revision == "STORIES 6 LCS" || revision == "STORIES 7 LCS" ||
                              revision == "STORIES 8 LCS" || revision == "STORIES 9 LCS";
        const bool legacy = previous && (!consent || (sourcePath.empty() && Disc(root, game).empty()));
        // An interrupted repair can leave a valid archive from an older
        // sector conversion. Its own manifest alone cannot detect that.
        const auto decoded = root / ".install/lcs.lst";
        const bool changed = consent && game == eStory::LCS && fs::exists(decoded) && fs::exists(root / Receipt) &&
                             fs::last_write_time(decoded) > fs::last_write_time(root / Receipt);
        const bool ready = !changed && !upgrade && revision != "STORIES 3 LCS" && (!previous || legacy) &&
                           Ready(task, game, legacy);
        const bool liberty = game == eStory::LCS;
        Bytes profiles;
        if (liberty && ready && !legacy)
        {
            profiles = LibertyObjectProfiles(root);
            if (task.IsValid(root / LibertyObjects, profiles.size(), Hash256(profiles)))
                profiles.clear();
        }
        const bool physics = !fs::is_regular_file(root / VehiclePhysics);
        const bool tyres = !verifyOnly && !fs::is_regular_file(root / TyreLimits);
        const bool engines =
            liberty && (!fs::is_regular_file(root / LibertyEngines) || !fs::is_regular_file(root / VehicleAudio));
        fs::path image;
        const bool doors = !fs::is_regular_file(root / DoorProfiles);
        const bool tuning = !fs::is_regular_file(root / VehicleAudioTuning);
        const bool drivers = liberty && !fs::is_regular_file(root / LibertyDrivers);
        const bool voices = !verifyOnly && !fs::is_regular_file(root / PlayerVoiceBank);
        const bool surfaces = !verifyOnly && !fs::is_regular_file(root / SurfaceBank);
        const bool flight = !verifyOnly && !fs::is_regular_file(root / FlightPath);
        const bool weaponHud = liberty && !verifyOnly && !fs::is_regular_file(root / LibertyWeaponHud);
        const bool weaponFields = !liberty && !verifyOnly && !fs::is_regular_file(root / ViceWeaponFields);
        // LCS already publishes the entire MUSIC directory. VCS previously
        // installed only tunable stations, news and script zones.
        const bool ambient = !verifyOnly && !liberty &&
                             std::ranges::any_of(ambience, [&](const auto& s)
                                                 { return !fs::is_regular_file(root / AudioName(s)); });
        const bool radio = !verifyOnly && !fs::is_regular_file(root / RadioProfiles);
        if (physics || tyres || engines || doors || tuning || drivers || voices || ambient || radio || surfaces || flight ||
            weaponHud || weaponFields)
            image = sourcePath.empty() ? Disc(root, game) : sourcePath;
        // Installed packages can still run after their original disc is removed.
        if (ready && existing && fs::is_regular_file(root / "data/handling.cfg") && image.empty() &&
            profiles.empty())
            return;
        Require(!verifyOnly, "Repair the Stories package in the main sandbox first");
        auto work = root / ".install" /
                    ("publish-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        Require(fs::create_directory(work), "Cannot create package staging area");
        task.m_Work = work;
        try
        {
            if (!profiles.empty())
            {
                // Upgrade verified packages without decoding the disc again.
                // Back up and publish the profile and receipt together.
                task.Put(LibertyObjects, profiles);
                std::ostringstream receipt;
                receipt << revision << '\n';
                for (auto item : Inventory(root, game))
                {
                    if (item.file == LibertyObjects)
                    {
                        item.length = profiles.size();
                        item.hash = Hash256(profiles);
                    }
                    receipt << item.hash << ' ' << item.length << ' ' << item.file << '\n';
                }
                task.Put(Receipt, AsBytes(receipt.str()));
            }
            if (!ready)
            {
                Stage(root, work, game, poll, sourcePath);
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
                task.m_Disc = std::make_unique<CISOReader>(image, game);
                auto& source = *task.m_Disc;
                if (ambient)
                    for (const auto& s : ambience)
                        if (!fs::is_regular_file(root / AudioName(s)))
                            task.Extract(AudioName(s), std::string("AUDIO/MUSIC/") + s.name + ".VB", s.size,
                                         s.hash);
                if (radio)
                    task.Put(RadioProfiles, ConvertRadioProfiles(source, liberty));
                if (voices)
                    task.Put(PlayerVoiceBank, BuildPlayerVoiceBank(source, liberty));
                if (surfaces)
                    task.Put(SurfaceBank, ConvertSurfaceBank(source, liberty));
                if (flight)
                    task.Put(FlightPath, ConvertFlight(source, liberty));
                if (weaponHud)
                    task.Put(LibertyWeaponHud, ConvertLibertyWeaponHud(source));
                if (weaponFields)
                    task.Put(ViceWeaponFields, ConvertViceWeaponFields(source));
                if (drivers)
                    task.Put(LibertyDrivers, ConvertLibertyDrivers(source));
                if (physics)
                    task.Put(VehiclePhysics, ConvertVehiclePhysics(source, liberty));
                if (tyres)
                    task.Put(TyreLimits, ConvertTyreLimits(source, liberty));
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
                    if (row.starts_with("#STORIES LCS_SECTORS "))
                        declarations.emplace("LCS_SECTORS", row);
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
                    // Replace only complete stock lines. Insert additional
                    // pages after the last generated IPL, preserving mods.
                    size_t tail = std::string::npos;
                    for (std::string row; std::getline(prior, row);)
                    {
                        if (!row.starts_with("IPL UPDATE\\"))
                            continue;
                        const auto page = pages.extract(fs::path(row).filename().string());
                        const auto pos = list.find("\n" + row);
                        if (pos == std::string::npos)
                            continue;
                        const auto end = pos + 1 + row.size();
                        if (end < list.size() && list[end] != '\r' && list[end] != '\n')
                            continue;
                        if (page)
                        {
                            list.replace(pos + 1, row.size(), page.mapped());
                            tail = pos + 1 + page.mapped().size();
                        }
                        else
                        {
                            const auto next = list.find('\n', end);
                            list.erase(pos + 1, next == std::string::npos ? next : next - pos);
                        }
                    }
                    if (tail != std::string::npos)
                    {
                        const char* ending = list[tail] == '\r' ? "\r\n" : "\n";
                        for (const auto& [name, row] : pages)
                        {
                            const auto line = ending + row;
                            list.insert(tail, line);
                            tail += line.size();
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

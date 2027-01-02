#include "SaveGame/PcSave.h"
#include <windows.h>
namespace stories::save
{
    void C_PcSave::Serialise(void* dst, size_t size)
    {
        Require(size <= maxFile - pos, "oversize Stories save");
        if (reading)
        {
            Require(pos + size <= bytes.size(), "truncated Stories save");
            if (size)
                memcpy(dst, bytes.data() + pos, size);
        }
        else
        {
            bytes.resize(pos + size);
            if (size)
                memcpy(bytes.data() + pos, dst, size);
        }
        pos += size;
    }

    void C_PcSave::SerialiseItem(bool& x)
    {
        u8 b = x;
        Serialise(&b, 1);
        Require(b <= 1, "bad flag");
        x = b != 0;
    }

    void C_PcSave::SerialiseItem(std::string& s)
    {
        u32 n = s.size();
        Serialise(&n, 4);
        Require(n <= 2048, "oversize string");
        if (reading)
            s.resize(n);
        Serialise(s.data(), n);
    }

    void C_PcSave::SerialiseItem(scm::SCRIPT_VAR& v)
    {
        Serialise(&v.bits, 4);
        SerialiseItem(v.str);
    }

    u32 C_PcSave::GetLength(size_t n, u32 limit)
    {
        u32 v = n;
        SerialiseFields(v);
        Require(v <= limit, "invalid save count");
        return v;
    }

    void C_PcSave::SerialiseScripts(scm::CScriptVM& vm)
    {
        // Validate every cell before publishing any of the saved variables.
        const auto& profile = vm.m_Image.Profile();
        Require(vm.m_Image.m_Checksum == profile.digest || vm.m_Image.m_Checksum == profile.residentDigest,
                "Unverified script image");
        std::vector<std::pair<u32, scm::SCRIPT_VAR>> pending;
        const auto table = vm.m_Image.m_nModelTable;
        const auto n = vm.m_Image.Read<u32>(table + 8);
        Require(n && n < vm.m_aScriptSpace.size() && GetLength(n, vm.m_aScriptSpace.size()) == n,
                "bad variable table");
        for (u32 i = 0; i < n; i++)
        {
            auto offset = vm.m_Image.Read<uint16_t>(table + 12 + 2 * i);
            Require(!(offset % 4) && offset < table, "invalid saved variable");
            auto& v = vm.m_aScriptSpace.at(offset / 4);
            if (reading)
            {
                pending.emplace_back(offset / 4, scm::SCRIPT_VAR{});
                SerialiseFields(pending.back().second);
            }
            else
                SerialiseFields(v);
        }
        if (reading)
        {
            Require(pos == bytes.size(), "trailing save data");
            for (auto& [index, value] : pending)
                vm.m_aScriptSpace[index] = std::move(value);
        }
    }

    void CPedSaveStructure::Synchronise(C_PcSave& s)
    {
        s.SerialiseFields(area, x, y, z, heading, hp, armour, cash, hour, minute, wanted, selected, passed,
                          progress, total, entrance, lastMission);
        Require(area >= 0 && area < 256 && std::abs(x) < 8192 && std::abs(y) < 8192 && std::abs(z) < 2048 &&
                    std::abs(heading) < 720 && hp > 0 && hp <= 10000 && armour >= 0 && armour <= 10000 &&
                    cash >= -999999999 && cash <= 999999999 && hour >= 0 && hour < 24 && minute >= 0 &&
                    minute < 60 && wanted >= 0 && wanted <= 6 && lastMission.size() <= 7 &&
                    entrance.size() <= 32 && passed >= 0 && passed <= 10000 && progress >= 0 &&
                    progress <= 1000000 && total >= 0 && total <= 1000000,
                "bad Stories player data");
        bool found = selected == 0;
        for (auto& g : weapons)
        {
            s.SerialiseFields(g.id, g.ammo, g.clip);
            Require(g.id >= 0 && g.id <= 39 && g.ammo >= 0 && g.ammo <= 1000000 &&
                        g.clip >= 0 && g.clip <= 65535 && (g.id || (!g.clip && !g.ammo)),
                    "invalid Stories weapon");
            if (selected == g.id)
                found = true;
        }
        Require(found, "invalid equipped weapon");
        auto count = s.GetLength(rooms.size(), 4096);
        if (s.reading)
        {
            rooms.clear();
            for (u32 i = 0; i < count; i++)
            {
                u32 key;
                int state;
                s.SerialiseFields(key, state);
                Require(rooms.emplace(key, state).second, "duplicate room");
            }
        }
        else
            for (auto [key, v] : rooms)
            {
                u32 k = key;
                s.SerialiseFields(k, v);
            }
        for (auto p : {&weather, &stored})
        {
            s.SerialiseFields(p->old, p->next, p->forced, p->index, p->hour);
            Require(CTimeCycle::IsValid(p->old) && CTimeCycle::IsValid(p->next) && p->forced >= -1 &&
                        p->forced <= 7 && p->index >= 0 && p->index < 256 && p->hour >= -1 && p->hour <= 23,
                    "bad weather state");
        }
        s.SerialiseFields(hasStored, extraOn, freeze, palette, station, blend);
        Require(palette >= -1 && palette < 24 && blend >= 0 && blend <= 1 && station >= 0 && station <= 10,
                "bad climate or radio setting");

        s.SerialiseFields(days, largestEmpireEarning, empireEarnings);
        Require(days >= 0, "invalid day count");
        s.SerialiseFields(driving.distance, driving.height, driving.flips, driving.rotation,
                          driving.jumpType, driving.uniqueJumps, driving.taxiPassengers, driving.taxiEarnings);
        Require(driving.distance >= 0.f && driving.height >= 0.f && driving.flips >= 0 &&
                    driving.rotation >= 0 && driving.jumpType >= 0, "invalid jump record");
        s.SerialiseFields(empire.attacksWon, empire.attacksLost, empire.defencesWon, empire.defencesLost);
    }

    fs::path Path(const fs::path& dir, int slot, eStory game)
    {
        Require(slot >= 1 && slot <= 8, "invalid Stories save slot");
        return dir / ((game == eStory::VCS ? "GTAVCSsf" : "GTALCSsf") + std::to_string(slot) + ".b");
    }

    fs::path LoadPath(const fs::path& local, const fs::path& lab, int slot, eStory game)
    {
        auto own = Path(local, slot, game);
        Safe(own);
        if (fs::exists(own))
            return own;
        // Additional Play windows can read their title's primary progress.
        // Neither the save nor delete transaction ever calls this resolver.
        const auto primary = lab / (game == eStory::VCS ? "vcs-play" : "lcs-play");
        for (const auto& root : {primary, lab})
        {
            const auto dir = root / "userfiles";
            if (local == dir)
                continue;
            auto regular = [](const fs::path& path)
            {
                const auto attr = GetFileAttributesW(path.c_str());
                return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) &&
                       !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
            };
            if (!regular(root) || !regular(dir))
                continue;
            auto candidate = Path(dir, slot, game);
            Safe(candidate);
            if (fs::exists(candidate))
                return candidate;
        }
        return own;
    }

    void Safe(const fs::path& p)
    {
        auto attr = GetFileAttributesW(p.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
        {
            Require(GetLastError() == ERROR_FILE_NOT_FOUND, "cannot access slot");
            return;
        }
        Require(!(attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) && fs::hard_link_count(p) == 1,
                "unsafe save target");
    }

    static void Header(C_PcSave& file, const tStoryProfile& profile)
    {
        char signature[sizeof tag];
        memcpy(signature, tag, sizeof tag);
        file.Serialise(signature, sizeof signature);
        Require(!memcmp(signature, tag, sizeof tag), "unsupported Stories save format");
        std::string release = profile.release, digest = profile.digest;
        u8 game = static_cast<u8>(profile.story);
        file.SerialiseFields(game, release, digest);
        Require(game == static_cast<u8>(profile.story) && release == profile.release && digest == profile.digest,
                "wrong Stories game or script version");
    }

    // Optional title-specific blocks precede the SCM variable count. Each versioned
    // tag exceeds every valid count, so existing saves remain unambiguous.
    static constexpr u32 FerryBlock = 0x31595246;
    static constexpr u32 ImportBlock = 0x31504D49; // IMP1
    static constexpr u32 LibertyActivityBlock = 0x3141434C; // LCA1
    static constexpr u32 ActivityBlock = 0x31544341; // ACT1

    static constexpr u32 MapBlipBlock = 0x31504C42; // BLP1
    static constexpr u32 EmpireBlock = 0x31504D45; // EMP1

    static void SerialiseBlips(C_PcSave& file, CScriptMarkers::tMapBlips& blips)
    {
        for (auto& group : blips.groups)
        {
            const auto count = file.GetLength(group.size(), CScriptMarkers::tMapBlips::Capacity);
            if (file.reading)
                group.resize(count);
            for (auto& point : group)
                file.SerialiseFields(point[0], point[1]);
        }
    }

    static void SerialiseLibertyActivities(C_PcSave& file, CPedSaveStructure& p)
    {
        auto& a = p.activities;
        auto& l = a.liberty;
        file.SerialiseFields(p.maxHealth, p.maxArmour, a.livesSaved, a.criminalsCaught, a.firesExtinguished,
                             a.ambulance, a.vigilante, a.fire, a.facePlant);
        Require(p.maxHealth && p.maxArmour, "Invalid LCS player limits");
        file.SerialiseFields(l.cars, l.bikes, l.carMoney, l.bikeMoney, l.trashMoney, l.guardianPasses, l.justice,
                             l.slashMoney, l.slashKills, l.pizzas, l.noodles, l.tourists, l.tourMoney, l.scrapyard,
                             l.mayhem, l.scooter, l.wichita, l.trainLeft, l.faggio, l.triad, l.slashLevel, l.air);
        for (size_t i = 0; i < l.guardian.size(); ++i)
            file.SerialiseFields(l.guardian[i], l.banditLaps[i], l.banditPositions[i]);
        for (size_t i = 0; i < l.street.size(); ++i)
            file.SerialiseFields(l.street[i].time, l.street[i].lap, l.streetPositions[i]);
        for (auto& course : l.dirt)
            file.SerialiseFields(course.time, course.lap);
    }

    static void SerialiseActivities(C_PcSave& file, CPedSaveStructure& player)
    {
        file.SerialiseFields(player.maxHealth, player.maxArmour, player.pendingKills, player.legitimateKills);
        Require(player.maxHealth && player.maxArmour, "invalid VCS player limits");
        Require(player.pendingKills >= 0 && player.legitimateKills >= 0, "invalid VCS kill counters");
        auto& stats = player.activities;
        file.SerialiseFields(stats.livesSaved, stats.criminalsCaught, stats.firesExtinguished);
        for (auto& jobs : stats.empireJobs)
            file.SerialiseFields(jobs);
        auto highest = [&](auto&... records)
        {
            file.SerialiseFields(records...);
            Require(((records >= 0) && ...), "invalid VCS activity record");
        };
        highest(stats.ambulance, stats.vigilante, stats.fire, stats.airAmbulance, stats.viceSights,
                stats.fireCopter, stats.beachPatrol, stats.drivingRangeScore, stats.crashDamage,
                stats.rushDamage, stats.rangeScore, stats.rangeAccuracy);
        highest(stats.facePlant, stats.drivingRangeDistance, stats.dHoop, stats.bHoop, stats.qtHoop, stats.gHoop);
        file.SerialiseFields(stats.mall, stats.harborHover, stats.haitiHover, stats.crimsOnWings, stats.pcjTown,
                             stats.pcjPoint, stats.pcjDock, stats.pcjPark, stats.mvRace, stats.mvRace2,
                             stats.skywolf, stats.airRace2, stats.shootingRange);
        auto times = [&](auto& courses)
        {
            for (auto& course : courses)
                file.SerialiseFields(course.time, course.lap);
        };
        times(stats.watersports);
        times(stats.bTrial);
        times(stats.dTrial);
        times(stats.qtTrial);
        times(stats.turismo);
        file.SerialiseFields(stats.gTrial.time, stats.gTrial.lap);
        for (auto& position : stats.positions)
            file.SerialiseFields(position);
    }

    Bytes Pack(CPedSaveStructure& player, scm::CScriptVM& vm)
    {
        C_PcSave out;
        Header(out, vm.m_Image.Profile());
        const auto sizeOffset = out.pos;
        u32 length = 0;
        out.SerialiseFields(length);
        Require(vm.m_Image.Profile().story == eStory::LCS || player.station <= 9, "invalid VCS station");
        player.Synchronise(out);
        if (vm.m_Image.Profile().story == eStory::VCS &&
            (player.maxHealth != 100 || player.maxArmour != 100 || player.pendingKills || player.legitimateKills ||
             player.activities != tActivityStats{}))
        {
            u32 marker = ActivityBlock;
            out.SerialiseFields(marker);
            SerialiseActivities(out, player);
        }
        if (vm.m_Image.Profile().story == eStory::VCS && player.mapBlips != CScriptMarkers::tMapBlips{})
        {
            u32 marker = MapBlipBlock;
            out.SerialiseFields(marker);
            SerialiseBlips(out, player.mapBlips);
        }
        if (vm.m_Image.Profile().story == eStory::VCS && (player.empire.development || player.empire.repair))
        {
            u32 marker = EmpireBlock;
            out.SerialiseFields(marker, player.empire.development, player.empire.repair);
        }
        if (vm.m_Image.Profile().story == eStory::LCS && player.ferryEnabled)
        {
            u32 marker = FerryBlock;
            out.SerialiseFields(marker, player.ferryClock);
        }
        if (vm.m_Image.Profile().story == eStory::LCS && player.collectedImports)
        {
            Require(player.collectedImports <= 0xffff, "Invalid LCS import slots");
            u32 marker = ImportBlock;
            out.SerialiseFields(marker, player.collectedImports);
        }
        if (vm.m_Image.Profile().story == eStory::LCS &&
            (player.maxHealth != 100 || player.maxArmour != 100 || player.activities != tActivityStats{}))
        {
            u32 marker = LibertyActivityBlock;
            out.SerialiseFields(marker);
            SerialiseLibertyActivities(out, player);
        }
        out.SerialiseScripts(vm);
        length = u32(out.pos - sizeOffset - sizeof length);
        memcpy(out.bytes.data() + sizeOffset, &length, sizeof length);
        auto hash = Hash256(out.bytes);
        out.Serialise(hash.data(), 64);
        return std::move(out.bytes);
    }

    CPedSaveStructure Unpack(Bytes bytes, scm::CScriptVM* vm, eStory expected)
    {
        Require(bytes.size() > 64 && bytes.size() <= maxFile, "invalid Stories save size");
        std::string hash(reinterpret_cast<char*>(bytes.data() + bytes.size() - 64), 64);
        bytes.resize(bytes.size() - 64);
        Require(Hash256(bytes) == hash, "Stories save checksum failed");
        C_PcSave s{std::move(bytes), 0, true};
        const auto& profile = vm ? vm->m_Image.Profile() : GetStoryProfile(expected);
        Header(s, profile);
        u32 length = 0;
        s.SerialiseFields(length);
        Require(length == s.bytes.size() - s.pos, "bad Stories payload size");
        CPedSaveStructure p;
        p.Synchronise(s);
        if (s.bytes.size() - s.pos >= sizeof(u32))
        {
            u32 marker;
            std::memcpy(&marker, s.bytes.data() + s.pos, sizeof(marker));
            if (marker == ActivityBlock)
            {
                Require(profile.story == eStory::VCS, "VCS records in another title");
                s.SerialiseFields(marker);
                SerialiseActivities(s, p);
            }
            else if (marker == FerryBlock)
            {
                Require(profile.story == eStory::LCS, "LCS ferry in another title");
                s.SerialiseFields(marker, p.ferryClock);
                Require(p.ferryClock < 0x40000, "Invalid ferry clock");
                p.ferryEnabled = true;
            }
        }
        if (s.bytes.size() - s.pos >= sizeof(u32))
        {
            u32 marker;
            std::memcpy(&marker, s.bytes.data() + s.pos, sizeof(marker));
            if (marker == ImportBlock)
            {
                Require(profile.story == eStory::LCS, "LCS imports in another title");
                s.SerialiseFields(marker, p.collectedImports);
                Require(p.collectedImports <= 0xffff, "Invalid LCS import slots");
            }
            else if (marker == MapBlipBlock)
            {
                Require(profile.story == eStory::VCS, "VCS map blips in another title");
                s.SerialiseFields(marker);
                SerialiseBlips(s, p.mapBlips);
            }
        }
        if (s.bytes.size() - s.pos >= sizeof(u32))
        {
            u32 marker;
            std::memcpy(&marker, s.bytes.data() + s.pos, sizeof(marker));
            if (marker == EmpireBlock)
            {
                Require(profile.story == eStory::VCS, "VCS empire spending in another title");
                s.SerialiseFields(marker, p.empire.development, p.empire.repair);
            }
            else if (profile.story == eStory::LCS && marker == LibertyActivityBlock)
            {
                s.SerialiseFields(marker);
                SerialiseLibertyActivities(s, p);
            }
        }
        Require(profile.story == eStory::LCS || p.station <= 9, "invalid VCS station");
        if (profile.story == eStory::LCS)
            for (const auto& gun : p.weapons)
                Require(gun.id <= 36, "invalid LCS weapon");
        if (vm)
            s.SerialiseScripts(*vm);
        return p;
    }

    Bytes Read(const fs::path& file)
    {
        Safe(file);
        auto n = fs::file_size(file);
        Require(n && n <= maxFile, "invalid save length");
        Bytes bytes(n);
        std::ifstream f(file, std::ios::binary);
        Require(f.read((char*)bytes.data(), n) && f.peek() == EOF, "cannot read Stories save");
        return bytes;
    }

    void Commit(const fs::path& dir, int slot, const Bytes& bytes, bool replace, eStory game)
    {
        auto dst = Path(dir, slot, game);
        Safe(dst);
        if (replace)
            Unpack(Read(dst), nullptr, game);
        else
            Require(!fs::exists(dst), "slot occupied");
        auto tmp = dst;
        tmp += L".new." + std::to_wstring(GetCurrentProcessId());
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(h != INVALID_HANDLE_VALUE, "cannot create temporary save");
        DWORD wrote = 0;
        bool valid = WriteFile(h, bytes.data(), DWORD(bytes.size()), &wrote, nullptr) && wrote == bytes.size() &&
                     FlushFileBuffers(h);
        CloseHandle(h);
        try
        {
            Require(valid && Read(tmp) == bytes, "save verification failed");
            Unpack(bytes, nullptr, game);
            Require(MoveFileExW(tmp.c_str(), dst.c_str(),
                                MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)),
                    "unable to publish save");
        }
        catch (...)
        {
            DeleteFileW(tmp.c_str());
            throw;
        }
    }

    void Erase(const fs::path& dir, int slot, eStory game)
    {
        auto file = Path(dir, slot, game);
        Unpack(Read(file), nullptr, game);
        Require(DeleteFileW(file.c_str()), "cannot delete Stories save");
    }
} // namespace stories::save

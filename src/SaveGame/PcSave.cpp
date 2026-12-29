#include "SaveGame/PcSave.h"
#include <windows.h>
namespace stories::save
{
    void C_PcSave::Serialise(void* dst, size_t size)
    {
        Require(size <= maxFile - pos, "oversize VCS save");
        if (reading)
        {
            Require(pos + size <= bytes.size(), "truncated VCS save");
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
        std::string hash = vm.m_Image.m_Checksum;
        SerialiseFields(hash);
        Require(hash == vm.m_Image.m_Checksum, "different VCS script");
        // VCS restarts MAIN with only the persistent cells listed in the
        // second SCM header. It reconstructs threads and engine handles.
        const auto table = vm.m_Image.m_nModelTable;
        const auto n = vm.m_Image.Read<u32>(table + 8);
        Require(n && n < vm.m_aScriptSpace.size() && GetLength(n, vm.m_aScriptSpace.size()) == n,
                "bad variable table");
        for (u32 i = 0; i < n; i++)
        {
            auto offset = vm.m_Image.Read<uint16_t>(table + 12 + 2 * i);
            Require(!(offset % 4) && offset < table, "invalid saved variable");
            auto& v = vm.m_aScriptSpace.at(offset / 4);
            SerialiseFields(v);
        }
        if (reading)
            Require(pos == bytes.size(), "trailing save data");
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
                "bad VCS player data");
        bool found = selected == 0;
        for (auto& g : weapons)
        {
            s.SerialiseFields(g.id, g.ammo);
            Require(g.id >= 0 && g.id <= 46 && g.id != 19 && g.id != 20 && g.id != 21 && g.ammo >= 0 &&
                        g.ammo <= 1000000,
                    "invalid weapon");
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
        Require(palette >= -1 && palette < 24 && blend >= 0 && blend <= 1 && station >= 0 && station <= 9,
                "bad climate or radio setting");

        // Optional player stats precede the untouched SCM checksum and cells.
        // In older saves this next word is the checksum string length.
        constexpr u32 statsTag = 0x31544153; // SAT1
        constexpr u32 drivingTag = 0x32544153; // SAT2 adds jump records and taxi totals.
        constexpr u32 empireTag = 0x33544153; // SAT3 appends attack and defence counters.
        u32 marker = empire != tEmpireStats{} ? empireTag : driving != tDrivingStats{} ? drivingTag : statsTag;
        if (s.reading)
        {
            s.SerialiseFields(marker);
            if (marker != statsTag && marker != drivingTag && marker != empireTag)
            {
                Require(marker == 64, "invalid VCS stats block");
                s.pos -= sizeof(marker);
                return;
            }
        }
        else if (days || largestEmpireEarning || empireEarnings || marker != statsTag)
            s.SerialiseFields(marker);
        else
            return;
        s.SerialiseFields(days, largestEmpireEarning, empireEarnings);
        Require(days >= 0, "invalid VCS day count");
        if (marker == drivingTag || marker == empireTag)
        {
            s.SerialiseFields(driving.distance, driving.height, driving.flips, driving.rotation,
                              driving.jumpType, driving.uniqueJumps, driving.taxiPassengers, driving.taxiEarnings);
            Require(driving.distance >= 0.f && driving.height >= 0.f && driving.flips >= 0 &&
                    driving.rotation >= 0 && driving.jumpType >= 0, "invalid VCS jump record");
        }
        if (marker == empireTag)
            s.SerialiseFields(empire.attacksWon, empire.attacksLost, empire.defencesWon, empire.defencesLost);
    }

    fs::path Path(const fs::path& dir, int slot)
    {
        Require(slot >= 1 && slot <= 8, "invalid VCS save slot");
        return dir / ("GTAVCSsf" + std::to_string(slot) + ".b");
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

    Bytes Pack(CPedSaveStructure& player, scm::CScriptVM& vm)
    {
        C_PcSave out;
        player.Synchronise(out);
        out.SerialiseScripts(vm);
        auto hash = Hash256(out.bytes);
        out.Serialise(hash.data(), 64);
        out.Serialise((void*)tag, sizeof tag);
        return std::move(out.bytes);
    }

    CPedSaveStructure Unpack(Bytes bytes, scm::CScriptVM* vm)
    {
        Require(bytes.size() > 64 + sizeof tag && bytes.size() <= maxFile &&
                    !memcmp(bytes.data() + bytes.size() - sizeof tag, tag, sizeof tag),
                "unsupported VCS save");
        size_t n = bytes.size() - 64 - sizeof tag;
        std::string hash((char*)bytes.data() + n, 64);
        bytes.resize(n);
        Require(Hash256(bytes) == hash, "VCS save checksum failed");
        C_PcSave s{std::move(bytes), 0, true};
        CPedSaveStructure p;
        p.Synchronise(s);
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
        Require(f.read((char*)bytes.data(), n) && f.peek() == EOF, "cannot read VCS save");
        return bytes;
    }

    void Commit(const fs::path& dir, int slot, const Bytes& bytes, bool replace)
    {
        auto dst = Path(dir, slot);
        Safe(dst);
        if (replace)
            Unpack(Read(dst));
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
            Unpack(bytes);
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

    void Erase(const fs::path& dir, int slot)
    {
        auto file = Path(dir, slot);
        Unpack(Read(file));
        Require(DeleteFileW(file.c_str()), "cannot delete VCS save");
    }
} // namespace stories::save

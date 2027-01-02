#include "Installer/Installer.h"
#include "Installer/SoundBank.h"
#include "Installer/TrafficConverter.h"
#include "World/TrafficData.h"
#include "Installer/DiscConversion.h"
#include "Installer/RuntimeFiles.h"
#include "Installer/BuildingConverter.h"
#include "Installer/WaterConverter.h"
#include "Installer/ModelArchive.h"
#include "Installer/AnimationConverter.h"
#include "Installer/OpcodeCatalog.h"
#include <bit>
#include <cmath>
#include "Installer/TextureConverter.h"
#include "Installer/SpeechBank.h"
#include "Installer/CutsceneConverter.h"
#include "Installer/TimeCycleConverter.h"
#include "Installer/VehicleConverter.h"
#include "Installer/VehicleColours.h"
namespace stories::install
{
    Cancelled::Cancelled() : runtime_error("Installation cancelled") {}

    CDigest::CDigest()
    {
        Require(!BCryptOpenAlgorithmProvider(&m_Provider, BCRYPT_SHA256_ALGORITHM, nullptr, 0), "hash provider");
        if (BCryptCreateHash(m_Provider, &m_Handle, nullptr, 0, nullptr, 0, 0))
        {
            BCryptCloseAlgorithmProvider(m_Provider, 0);
            throw std::runtime_error("hash context");
        }
    }

    CDigest::~CDigest()
    {
        BCryptDestroyHash(m_Handle);
        BCryptCloseAlgorithmProvider(m_Provider, 0);
    }

    void CDigest::Add(const u8* p, u32 n)
    {
        Require(!BCryptHashData(m_Handle, const_cast<u8*>(p), n, 0), "hash update");
    }

    std::string CDigest::Finish()
    {
        u8 b[32];
        Require(!BCryptFinishHash(m_Handle, b, 32, 0), "hash finish");
        std::string s;
        for (auto v : b)
        {
            s += "0123456789abcdef"[v >> 4];
            s += "0123456789abcdef"[v & 15];
        }
        return s;
    }

    void Safe(const fs::path& path)
    {
        auto attr = GetFileAttributesW(path.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES)
        {
            Require(!(attr & FILE_ATTRIBUTE_REPARSE_POINT), "unsupported link: " + path.filename().string());
            if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
                Require(fs::hard_link_count(path) == 1, "linked output file");
        }
    }

    void Directories(const fs::path& base, const fs::path& relative)
    {
        auto p = base;
        Safe(p);
        for (const auto& part : relative)
        {
            Require(part != ".." && !part.has_root_path(), "invalid package path");
            p /= part;
            Safe(p);
            fs::create_directory(p);
        }
    }

    Bytes SmallFile(const fs::path& p)
    {
        Require(fs::file_size(p) <= 16 * 1024 * 1024, "metadata too large");
        Bytes data(fs::file_size(p));
        std::ifstream f(p, std::ios::binary);
        Require(bool(f.read((char*)data.data(), data.size())), "cannot read " + p.filename().string());
        return data;
    }

    std::string TableText()
    {
        std::string text;
        int n = 0;
        for (auto& st : stations)
            text += std::to_string(n++) + " " + st.name + " " + std::to_string(st.size) + "\r\n";
        return text;
    }

    std::string AudioName(const tStreamInfo& s)
    {
        return std::string("audio/streams/") + s.name + ".vb";
    }

    static std::string ScriptStreamMember(const tScriptStream& s)
    {
        return std::string(s.id >= 33 ? "AUDIO/NEWS/" : "AUDIO/MUSIC/") + s.name + ".VB";
    }

    static std::string ScriptStreamName(const tScriptStream& s)
    {
        return std::string("audio/streams/") + s.name + ".vb";
    }

    static std::string FrontendSoundName(const std::string& name)
    {
        return "audio/sfx/" + name + ".wav";
    }

    std::vector<std::string> Required()
    {
        std::vector<std::string> list = {"data/main.scm",       "data/script/missions.sha256",
                                         "text/american.gxt",   "text/radio-names.txt",
                                         "text/soldier.tsv",    "audio/radio.tsv",
                                         "models/radar.img",    "audio/JERA1.wav",
                                         ".install/voices.txt", "anim/cuts.dir",
                                         "anim/cuts.img"};
        list.insert(list.end(), {"data/timecyc.dat", "data/weather.dat", ".install/source/timecyc.bin"});
        list.insert(list.end(), {"models/fonts.txd", "data/fonts.dat", SpeechLookup, "models/hud.txd",
                                 "models/emphud.txd", "models/vcparticle.txd", "data/modelkeys.tsv",
                                 "data/info.zon", "data/empire.dat", "data/scriptcol.dat"});
        list.insert(list.end(), {"models/vcsicons.txd", "data/radar.tsv", ".install/speech.txt",
                                 "audio/MISCOM2.wav", "audio/THEME.wav"});
        list.insert(list.end(), {VehicleSource,
                                 VehicleConfig,
                                 HandlingConfig,
                                 WeaponConfig,
                                 ".install/streams.tsv",
                                 "models/gta3.img",
                                 "models/gta3.dir",
                                 ".install/roster.tsv",
                                 "data/vcposes.tsv",
                                 "data/water.dat",
                                 "data/opcodes.txt",
                                 "data/opcode_aliases.txt",
                                 ".install/resident-speech.txt",
                                 "data/carcols.dat",
                                 "data/map.zon",
                                 "data/maps/empire.dat",
                                 "data/maps/buildings.dat",
                                 "data/paths/roads.dat",
                                 "data/paths/ped.dat",
                                 tTrafficData::FileName,
                                 EffectsBank,
                                 VehicleAudio});
        for (unsigned i = 0; i < SplashCount; ++i)
            list.push_back("txd/loadsc" + std::to_string(i) + ".txd");
        for (const auto& sample : frontendSamples)
            list.push_back(FrontendSoundName(sample.name));
        for (const auto& stream : scriptStreams)
            list.push_back(ScriptStreamName(stream));
        for (const auto& stream : sceneStreams)
            if (std::string_view(stream.scene) != "JERA1")
                list.push_back(SpeechName(stream.scene));
        for (auto& st : stations)
            list.push_back(AudioName(st));
        return list;
    }

    static std::vector<std::string> InstalledFiles(const fs::path& root)
    {
        auto files = Required();
        if (fs::exists(root / RuntimeIndex) && !AddRuntimeFiles(root, files))
            return {};
        auto index = root / ".install/speech.txt";
        if (!fs::is_regular_file(index) || fs::file_size(index) > 32768)
            return {};
        std::ifstream in(index);
        std::set<std::string> names;
        for (std::string name; in >> name;)
        {
            if (!SpeechKey(name) || !names.insert(name).second)
                return {};
            files.push_back(SpeechName(name));
        }
        if (names.size() != 1352)
            return {};
        auto resident = root / ".install/resident-speech.txt";
        if (!fs::is_regular_file(resident) || fs::file_size(resident) > 4096)
            return {};
        std::ifstream extra(resident);
        for (std::string name; extra >> name;)
        {
            if (!SpeechKey(name) || !names.insert(name).second)
                return {};
            files.push_back(SpeechName(name));
        }
        if (names.size() != 1380)
            return {};
        return files;
    }

    // A receipt is published only after the complete digest and IMG checks.
    // On subsequent launches use metadata, including NTFS ChangeTime, so
    // restoring the old modification time cannot hide a same-length edit.
    static bool FileStamp(const fs::path& path, Size& size, LONGLONG& change)
    {
        const auto handle =
            CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return false;
        FILE_BASIC_INFO info{};
        LARGE_INTEGER length{};
        const bool ok = GetFileInformationByHandleEx(handle, FileBasicInfo, &info, sizeof(info)) &&
                        GetFileSizeEx(handle, &length);
        CloseHandle(handle);
        if (!ok || (info.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            !info.ChangeTime.QuadPart || length.QuadPart <= 0)
            return false;
        size = Size(length.QuadPart);
        change = info.ChangeTime.QuadPart;
        return true;
    }

    bool tInstallStamp::Read(const fs::path& receipt)
    {
        Size bytes{};
        return FileStamp(receipt, bytes, published) && bytes <= 256 * 1024;
    }

    bool tInstallStamp::Matches(const fs::path& file, Size expected) const
    {
        Size bytes{};
        LONGLONG changed{};
        return FileStamp(file, bytes, changed) && expected == bytes && changed <= published;
    }

    bool VerifiedInstallUnchanged(const fs::path& root)
    {
        tInstallStamp stamp;
        const auto path = root / ReceiptPath;
        if (!stamp.Read(path) || !fs::is_regular_file(root / RuntimeIndex))
            return false;
        std::ifstream receipt(path);
        std::string version;
        if (!std::getline(receipt, version) || version != revision)
            return false;
        const auto files = InstalledFiles(root);
        if (files.empty())
            return false;
        std::string name, digest;
        for (const auto& file : files)
        {
            Size expected{};
            if (!(receipt >> name >> expected >> digest) || name != file || digest.size() != 64 ||
                digest.find_first_not_of("0123456789abcdef") != std::string::npos ||
                !stamp.Matches(root / file, expected))
                return false;
        }
        return (receipt >> std::ws).eof();
    }

    static std::string Receipt(const fs::path& root, const std::function<bool()>& cancel = {},
                               const std::map<std::string, std::string>* expected = nullptr,
                               bool beforeTraffic = false, bool beforeEffects = false, bool beforeFonts = false,
                               bool beforeLookup = false, bool beforeTheme = false)
    {
        const auto files = InstalledFiles(root);
        if (files.empty())
            return {};
        std::ostringstream out;
        out << revision << '\n';
        Bytes buffer(512 * 1024);
        for (const auto& name : files)
        {
            if ((beforeTheme && name == "audio/THEME.wav") || (beforeLookup && name == SpeechLookup) ||
                (beforeFonts && name == "data/fonts.dat") || (beforeTraffic && name == tTrafficData::FileName) ||
                (beforeEffects && (name == EffectsBank || name == VehicleAudio)))
                continue;
            const auto path = root / name;
            if (!fs::is_regular_file(path) || !fs::file_size(path))
                return {};
            CDigest digest;
            const auto size = fs::file_size(path);
            std::ifstream file(path, std::ios::binary);
            for (Size left = size; left;)
            {
                if (cancel && cancel())
                    throw Cancelled();
                auto n = u32(std::min<Size>(left, buffer.size()));
                if (!file.read(reinterpret_cast<char*>(buffer.data()), n))
                    return {};
                digest.Add(buffer.data(), n);
                left -= n;
            }
            const auto hash = digest.Finish();
            if (expected && expected->contains(name))
                Require(expected->at(name) == hash, "published file changed: " + name);
            out << name << ' ' << size << ' ' << hash << '\n';
        }
        return out.str();
    }

    bool Ready(const fs::path& root, const std::function<bool()>& cancel)
    {
        auto path = root / ReceiptPath;
        if (!fs::is_regular_file(path) || fs::file_size(path) > 256 * 1024)
            return false;
        auto stamp = Receipt(root, cancel);
        return !stamp.empty() && SmallFile(path) == AsBytes(stamp);
    }

    CGameInstaller::CGameInstaller(fs::path base, Progress callback, std::function<bool()> cancel)
        : m_Root(std::move(base)), m_Work(m_Root / ".install" / revision), m_Progress(std::move(callback)),
          m_Cancelled(std::move(cancel))
    {
    }

    void CGameInstaller::Report(const std::string& name, Size extra)
    {
        if (m_Cancelled && m_Cancelled())
            throw Cancelled();
        if (m_Progress)
            m_Progress(name, std::min(m_Total, m_Done + extra), m_Total + (m_Host.empty() ? 0 : m_Reserve));
    }

    CISOReader& CGameInstaller::Source()
    {
        if (!m_Disc)
        {
            Report("Checking US disc");
            const auto path = m_SourcePath.empty() ? m_Root / DiscFileName : m_SourcePath;
            if (m_SourcePath.empty() && !fs::is_regular_file(path))
                throw std::runtime_error(std::string("Place this ISO in update\\gtavcs\n") + DiscFileName);
            m_Disc = std::make_unique<CISOReader>(path);
            if (m_Background)
            {
                try
                {
                    m_Background(Splash(*m_Disc));
                }
                catch (const std::exception&)
                {
                    Report("Loading without splash");
                }
            }
            auto index = m_Disc->Read(m_Disc->Find("MODULES/CDSTREAM.IRX"));
            unsigned i = 0;
            for (auto& item : stations)
            {
                auto entry = NameAt(index, 0x64b0 + 40 * i++, 40);
                std::replace(entry.begin(), entry.end(), '\\', '/');
                Require(entry == std::string("/AUDIO/MUSIC/") + item.name + ".VB;1", "station table mismatch");
            }
            for (const auto& s : scriptStreams)
            {
                auto entry = NameAt(index, 0x64b0 + 40 * s.id, 40);
                std::replace(entry.begin(), entry.end(), '\\', '/');
                Require(entry == "/" + ScriptStreamMember(s) + ";1", "script stream table mismatch");
            }
        }
        return *m_Disc;
    }

    bool CGameInstaller::IsValid(const fs::path& p, Size size, const std::string& expected)
    {
        if (!fs::is_regular_file(p) || fs::file_size(p) != size)
            return false;
        CDigest hash;
        std::ifstream in(p, std::ios::binary);
        Size left = size;
        while (left)
        {
            if (m_Cancelled && m_Cancelled())
                throw Cancelled();
            auto n = u32(std::min<Size>(left, m_Buffer.size()));
            if (!in.read((char*)m_Buffer.data(), n))
                return false;
            hash.Add(m_Buffer.data(), n);
            left -= n;
        }
        return hash.Finish() == expected;
    }

    fs::path CGameInstaller::Stage(const std::string& name, u32 size, const std::string& expected,
                                   const std::function<void(Size, u8*, u32)>& fill)
    {
        Require(m_Expected.emplace(name, expected).second, "duplicate output " + name);
        const fs::path relative(name);
        Directories(m_Root, relative.parent_path());
        Directories(m_Work, relative.parent_path());
        auto dst = m_Root / name, tmp = m_Work / name;
        Safe(dst);
        Safe(tmp);
        Report("Checking " + name);
        if (!m_bRebuild && IsValid(dst, size, expected))
        {
            m_Done += size;
            m_nReused++;
            return dst;
        }
        bool replace = fs::exists(dst);
        if (replace && !m_bConsent)
            throw std::runtime_error("Backup required to repair " + name);
        if (!IsValid(tmp, size, expected))
        {
            Require(fs::space(m_Work).available >= size, "insufficient space for " + name);
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            Require(bool(f), "cannot create " + name);
            for (Size offset = 0; offset < size;)
            {
                Report(name, offset);
                auto n = u32(std::min<Size>(size - offset, m_Buffer.size()));
                fill(offset, m_Buffer.data(), n);
                Require(bool(f.write((char*)m_Buffer.data(), n)), "write failed: " + name);
                offset += n;
            }
            f.close();
            Require(bool(f) && IsValid(tmp, size, expected), "verification failed: " + name);
            m_nWritten++;
        }
        else
            m_nReused++;
        m_Pending.push_back({name, expected, replace});
        m_Done += size;
        return tmp;
    }

    fs::path CGameInstaller::Put(const std::string& file, const Bytes& data)
    {
        return Stage(file, data.size(), Hash256(data),
                     [&](Size pos, u8* dst, u32 n) { memcpy(dst, data.data() + pos, n); });
    }

    fs::path CGameInstaller::Extract(const std::string& file, const std::string& member, u32 size,
                                     const char* hash)
    {
        tDiscExtent ext{};
        return Stage(file, size, hash,
                     [&](Size pos, u8* dst, u32 n)
                     {
                         if (pos == 0)
                         {
                             ext = Source().Find(member);
                             Require(ext.size == size, "incorrect length: " + member);
                         }
                         Source().Fetch(ext.at + pos, dst, n);
                     });
    }

    void CGameInstaller::Publish(const std::function<void()>& verifyPackage)
    {
        Report("Committing verified files");
        auto backup =
            m_Root / ".backups" / std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
        Size required = 256 * 1024;
        for (const auto& item : m_Pending)
            if (item.replace)
                required += fs::file_size(m_Root / item.name);
        Require(fs::space(m_Work).available >= required, "insufficient space for installation backup");
        for (auto& item : m_Pending)
            if (item.replace)
            {
                Directories(m_Root, backup.lexically_relative(m_Root) / fs::path(item.name).parent_path());
                fs::copy_file(m_Root / item.name, backup / item.name);
            }
        // Commit only completed files. On failure the previous contents are restored.
        size_t applied = 0;
        try
        {
            Report("Publishing converted files");
            for (auto& item : m_Pending)
            {
                if (m_Cancelled && m_Cancelled())
                    throw Cancelled();
                auto dst = m_Root / item.name, temp = m_Work / item.name;
                Require(MoveFileExW(temp.c_str(), dst.c_str(),
                                    MOVEFILE_WRITE_THROUGH | (item.replace ? MOVEFILE_REPLACE_EXISTING : 0)) != 0,
                        "could not publish " + item.name);
                applied++;
            }
            Report("Verifying published files");
            if (verifyPackage)
            {
                verifyPackage();
                return;
            }
            if (!m_Host.empty())
                m_nVerifiedMembers = ValidateRuntimeFiles(m_Root);
            auto stamp = Receipt(m_Root, m_Cancelled, &m_Expected);
            Require(!stamp.empty(), "incomplete installation");
            auto tmp = m_Work / "stamp.tmp", dst = m_Root / ReceiptPath;
            Safe(tmp);
            Safe(dst);
            std::ofstream f(tmp, std::ios::binary);
            f << stamp;
            f.close();
            Require(f && MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING),
                    "failed to save installation record");
        }
        catch (...)
        {
            bool restored = true;
            while (applied)
            {
                const auto& item = m_Pending[--applied];
                auto dst = m_Root / item.name;
                restored &= MoveFileExW(dst.c_str(), (m_Work / item.name).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
                if (item.replace)
                    restored &= CopyFileW((backup / item.name).c_str(), dst.c_str(), TRUE) != 0;
            }
            Require(restored, "Rollback incomplete. Previous files are under " + backup.string());
            throw;
        }
    }

    static Bytes ModelKeys(CISOReader& source)
    {
        const auto bytes = source.GameData();
        const auto count = Word(bytes, 56), table = Word(bytes, 60);
        Require(count == 7941 && table <= bytes.size() - count * 4, "bad VCS model directory");
        std::ostringstream out;
        std::set<u32> keys;
        for (u32 i = 0; i < count; ++i)
        {
            auto entry = Word(bytes, table + i * 4);
            if (!entry)
                continue;
            Require(entry <= bytes.size() - 17, "bad model info");
            auto kind = bytes[entry + 16];
            if (kind != 4 && kind != 6 && kind != 7)
                continue;
            auto key = Word(bytes, entry + 8);
            Require(keys.insert(key).second, "duplicate VCS model key");
            out << key << '\t' << i << '\n';
        }
        Require(keys.size() == 312, "incomplete VCS model index");
        return AsBytes(out.str());
    }

    static Bytes ScriptColours(CISOReader& disc)
    {
        const auto game = disc.GameData();
        const auto palette = Word(game, 0x90), table = Word(game, 60);
        std::ostringstream out;
        for (unsigned id = 0; id < Word(game, 56); ++id)
        {
            unsigned at = Word(game, table + id * 4);
            if (!at || (game[at + 16] != 6 && game[at + 16] != 7))
                continue;
            const bool car = game[at + 16] == 6;
            // Script colours occupy a separate table from normal vehicle variations.
            unsigned count = game[at + (car ? 0x162 : 0x47)];
            unsigned stride = car ? 2 : 4;
            for (unsigned set = 0; set < std::max(1u, count); ++set)
            {
                out << id << ' ' << set;
                for (unsigned k = 0; k < stride; ++k)
                {
                    // Slot colours come from the shared palette or local RGB triples.
                    const auto index = game[at + (car ? 0x173 : 0x49) + set * stride + k];
                    unsigned rgb = index < 240 ? palette + 3 * (index + (car ? 128 : 0))
                                               : at + (car ? 0x177 : 0x99) + 3 * (index - 240);
                    Require(rgb + 3 <= game.size(), "invalid model colour");
                    out << ' ' << (count ? (Word(game, rgb) & 0xffffff) : 0xffffff);
                }
                out << '\n';
            }
        }
        return AsBytes(out.str());
    }

    static Bytes ExtractZones(CISOReader& disc, bool levels = false)
    {
        const auto game = disc.GameData();
        const auto table = Word(game, 0x48);
        std::ostringstream out;
        out.precision(9);
        // The level map is a third array, separate from navigation and population zones.
        for (int kind = 0; kind != (levels ? 1 : 2); ++kind)
        {
            const auto counts = Word(game, table + (levels ? 0x6c : 24));
            const auto count = (counts >> (16 * kind)) & 0xffff;
            Require(count && count <= 4096, "invalid VCS zone count");
            auto at = Word(game, table + (levels ? 0x20 : 12 + 4 * kind));
            for (unsigned i = 0; i < count; ++i, at += 56)
            {
                Require(at + 56ULL <= game.size(), "invalid VCS zone offset");
                out << NameAt(game, at, 8) << ' ' << Word(game, at + 32);
                for (int k = 0; k != 6; ++k)
                    out << ' ' << std::bit_cast<float>(Word(game, at + 8 + k * 4));
                out << ' ' << Word(game, at + 36) << '\n';
            }
        }
        return AsBytes(out.str());
    }

    static Bytes ExtractEmpire(CISOReader& disc)
    {
        // SLUS-21590 constructs the site list from float constants in the ELF.
        // Collect data writes only. Never execute imported instructions.
        const auto elf = disc.Read(disc.Find("SLUS_215.90"));
        std::array<float, 32> reg{};
        std::array<float, 3> pos{};
        unsigned loaded = 0, constant = 0, call = 0, count = 0;
        std::ostringstream out;
        out.precision(9);
        for (unsigned pc = 0x2e37bc; pc <= 0x2e41cc; pc += 4)
        {
            const unsigned ins = Word(elf, pc - 0xff000);
            const unsigned rt = (ins >> 16) & 31, fs = (ins >> 11) & 31;
            if ((ins >> 16) == 0x3c01)
                constant = ins << 16;
            else if ((ins >> 16) == 0x3421)
                constant |= ins & 0xffff;
            else if ((ins >> 16) == 0x4481)
                reg[fs] = std::bit_cast<float>(constant);
            else if ((ins & 0xffff003f) == 0x46000006)
                reg[(ins >> 6) & 31] = reg[fs];
            else if (const auto store = ins & 0xffe0ffff;
                     store == 0xe7a00010 || store == 0xe6600004 || store == 0xe6600008)
            {
                const auto axis = (ins & 15) >> 2;
                pos[axis] = reg[rt];
                loaded |= 1u << axis;
            }
            if (call)
            {
                Require(loaded == 7 && (call == 0x2e4a60 || call == 0x2e45a8), "invalid VCS site record");
                const auto angle = call == 0x2e4a60 ? 2.f * std::acos(std::clamp(reg[15], -1.f, 1.f)) : reg[12];
                Require(std::isfinite(angle), "invalid site heading");
                out << pos[0] << ' ' << pos[1] << ' ' << pos[2] << ' ' << angle << '\n';
                ++count;
                loaded = call = 0;
            }
            else if ((ins >> 26) == 3)
                call = (ins & 0x03ffffff) << 2; // The delay slot still contributes coordinates.
        }
        Require(count == 30, "incomplete VCS empire table");
        return AsBytes(out.str());
    }

    // Remove only known, empty staging directories. Interrupted files stay available for resume.
    static void FinishInstall(const fs::path& root, const fs::path& work, bool consent)
    {
        auto legacy = root / "data/install.core";
        if (consent && fs::is_regular_file(legacy))
        {
            Safe(legacy);
            std::ifstream input(legacy);
            std::string header;
            std::getline(input, header);
            input.close();
            if (header.starts_with("VCS-SLUS21590-core-"))
            {
                auto dir = fs::path(".backups") /
                           std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) / "data";
                Directories(root, dir);
                Require(MoveFileExW(legacy.c_str(), (root / dir / "install.core").c_str(),
                                    MOVEFILE_WRITE_THROUGH) != 0,
                        "Cannot archive the legacy receipt");
            }
        }
        std::error_code ec;
        auto removeEmpty = [&](const fs::path& path)
        {
            if (fs::is_directory(fs::symlink_status(path, ec)) && fs::is_empty(path, ec))
                fs::remove(path, ec);
        };
        std::set<fs::path> folders;
        auto files = Required();
        if (fs::exists(root / RuntimeIndex))
            AddRuntimeFiles(root, files);
        for (const auto& file : files)
        {
            auto dir = (work / file).parent_path();
            while (dir != work && dir.has_relative_path())
            {
                folders.insert(dir);
                dir = dir.parent_path();
            }
        }
        for (auto it = folders.rbegin(); it != folders.rend(); ++it)
            removeEmpty(*it);
        removeEmpty(work);
    }

    void CGameInstaller::Install()
    {
        Directories(m_Root, fs::path(".install") / revision);
        MigrateVehicleTables(*this, false);
        Report("Verifying installed files");
        const bool full = !m_Host.empty();
        const bool installed = fs::is_regular_file(m_Root / RuntimeIndex);
        const bool upgradeFaces = full && installed && !m_SourcePath.empty() && NeedsFaceUpgrade(m_Root);
        if (upgradeFaces && !m_bConsent)
            throw std::runtime_error("Backup required to upgrade VCS cutscene faces");
        if (!upgradeFaces && (!full || installed) && Ready(m_Root, m_Cancelled))
        {
            if (full)
                m_nVerifiedMembers = ValidateRuntimeFiles(m_Root);
            FinishInstall(m_Root, m_Work, m_bConsent);
            return;
        }
        // A previous format cannot prove the origin of its outputs. Only resume
        // verified staging files from this revision, never the old installation.
        std::ifstream old(m_Root / ReceiptPath);
        std::string version;
        std::getline(old, version);
        old.close();
        m_bRebuild = version != revision || (full && !installed);
        Require(full || !installed, "Use the full installer to repair runtime assets");
        Source();
        // Add the new tables only if the entire earlier Core 15 package
        // still matches its original receipt. Never trust a partial pair.
        const bool needTraffic = !fs::exists(m_Root / tTrafficData::FileName);
        const bool needEffects = !fs::exists(m_Root / EffectsBank) && !fs::exists(m_Root / VehicleAudio);
        const bool needFonts = !fs::exists(m_Root / "data/fonts.dat");
        const bool needLookup = !fs::exists(m_Root / SpeechLookup);
        const bool needTheme = !fs::exists(m_Root / "audio/THEME.wav");
        if (!m_bRebuild && (needTraffic || needEffects || needFonts || needLookup || needTheme))
        {
            const auto previous =
                Receipt(m_Root, m_Cancelled, nullptr, needTraffic, needEffects, needFonts, needLookup, needTheme);
            if (!previous.empty() && SmallFile(m_Root / ReceiptPath) == AsBytes(previous))
            {
                if (needTheme)
                    Put(SpeechName(endGame.scene),
                        CutDialogue(Source(), endGame, [&] { Report("Decoding ending theme"); }));
                if (needLookup)
                    Put(SpeechLookup, CSpeechBank(Source()).MissionLookup());
                if (needFonts)
                    Put("data/fonts.dat", GameTextMetrics(Source().GameData()));
                if (needTraffic)
                    Put(tTrafficData::FileName, ConvertTraffic(Source()).traffic);
                if (needEffects)
                    InstallSoundBank(*this);
                Publish();
                FinishInstall(m_Root, m_Work, m_bConsent);
                return;
            }
        }
        if (m_bRebuild && !m_bConsent &&
            (fs::exists(m_Root / "data/install.core") || fs::exists(m_Root / ReceiptPath)))
            throw std::runtime_error("Backup required to rebuild the previous installation");

        m_Total =
            SplashCount * 1024 * 1024 + 156 * 1024 * 1024 + (missionPassed.size + endGame.size) / 16 * 56 + 88;
        for (const auto& stream : sceneStreams)
            m_Total += Size(stream.size) / 16 * 56 + 44;
        for (const auto& st : stations)
            m_Total += st.size;
        for (const auto& stream : scriptStreams)
            m_Total += stream.size;

        InstallVehicles(*this);
        for (unsigned i = 0; i < SplashCount; ++i)
        {
            auto name = "loadsc" + std::to_string(i);
            Put("txd/" + name + ".txd", Dictionary(name, Splash(Source(), i), 512));
        }
        Put("data/maps/empire.dat", ExtractEmpireModels(Source()));
        Put("data/map.zon", ExtractZones(Source(), true));
        Put("data/vcposes.tsv", ConvertAssociations(Source().GameData()));
        Put("data/water.dat", ConvertWater(Source().GameData()));
        Put("data/opcodes.txt", AsBytes(std::string(OpcodeNames)));
        Put("data/opcode_aliases.txt", AsBytes(std::string(OpcodeAliases)));
        Put("data/maps/buildings.dat", ExtractBuildingData(Source()));
        const auto [roads, pedestrians, traffic] = ConvertTraffic(Source());
        Put("data/paths/roads.dat", roads);
        Put("data/paths/ped.dat", pedestrians);
        Put(tTrafficData::FileName, traffic);
        Put("data/carcols.dat", ConvertCarColours(Source().GameData()));
        for (const auto& [name, wave] : FrontendSounds(Source()))
            Put(FrontendSoundName(name), wave);
        for (const auto& s : scriptStreams)
            Extract(ScriptStreamName(s), ScriptStreamMember(s), s.size, s.hash);
        CResourceDirectory directory(Source(), eStory::VCS);
        Put(".install/streams.tsv", directory.Verify([&] { Report("Verifying GTA3PS2.IMG"); }));
        auto runtime = std::make_unique<CDiscConversion>(*this);
        InstallModelArchive(*this, directory, runtime->RawModels());
        InstallSoundBank(*this);
        auto main = Extract("data/main.scm", "MAIN.SCM", 1876562, mainHash);
        {
            CSpeechBank voices(Source());
            Put(SpeechLookup, voices.MissionLookup());
            CDigest digest;
            for (u32 p = 0; p < voices.m_Bank.size;)
            {
                Report("Verifying speech bank");
                u32 n = std::min<u32>(m_Buffer.size(), voices.m_Bank.size - p);
                Source().Fetch(voices.m_Bank.at + p, m_Buffer.data(), n);
                digest.Add(m_Buffer.data(), n);
                p += n;
            }
            Require(digest.Finish() == "83a30d53a8464aaaa6cd87417a614e86f38cb0dfb161691e2b60ba562189f548",
                    "damaged speech bank");
            auto script = SmallFile(main);
            auto code = View(script).subspan(8);
            auto count = Word(code, Word(code, Word(code, 3) + 3) + 16);
            std::set<std::string> keys;
            for (u32 id = 0; id < count; ++id)
            {
                Report("Indexing mission dialogue");
                auto entries = SpeechKeys(script, voices.m_Names, id);
                keys.insert(entries.begin(), entries.end());
            }
            Require(keys.size() == 1352, "incomplete mission speech directory");
            auto resident = SpeechKeys(script, voices.m_Names, -1);
            for (const auto& key : keys)
                resident.erase(key);
            Require(resident.size() == 28, "incomplete resident speech directory");
            std::string index;
            for (const auto& key : resident)
            {
                Put(SpeechName(key), voices.ReadCommand(key));
                index += key + "\n";
            }
            Put(".install/resident-speech.txt", AsBytes(index));
            index.clear();
            for (auto& key : keys)
            {
                Put(SpeechName(key), voices.ReadCommand(key));
                index += key + "\n";
            }
            Put(".install/speech.txt", AsBytes(index));
            // Keep the existing opening regression's reference list available.
            index.clear();
            for (auto& key : SpeechKeys(script, voices.m_Names, 7))
                index += key + "\n";
            Put(".install/voices.txt", AsBytes(index));
        }
        Put("data/script/missions.sha256", MissionDigests(SmallFile(main), eStory::VCS));
        auto gxt = Extract("text/american.gxt", "AMERICAN.GXT", 586214, gxtHash);
        auto bytes = SmallFile(gxt);
        auto text = GxtTable(bytes, "MAIN");
        Put("data/modelkeys.tsv", ModelKeys(Source()));
        Put("data/info.zon", ExtractZones(Source()));
        Put("data/empire.dat", ExtractEmpire(Source()));
        Put("data/scriptcol.dat", ScriptColours(Source()));
        auto icons = RadarIcons(Source(), text);
        Put("models/vcsicons.txd", icons.dictionary);
        Put("models/fonts.txd", icons.fonts);
        Put("data/fonts.dat", GameTextMetrics(Source().GameData()));
        Put("models/hud.txd", icons.hud);
        Put("models/emphud.txd", icons.empire);
        Put("models/vcparticle.txd", icons.particles);
        Put("data/radar.tsv", icons.index);
        Put("text/radio-names.txt", AsBytes(StationNames(text)));
        Put("text/soldier.tsv", AsBytes(ScriptText(std::move(text), GxtTable(bytes, "JER_A1"))));
        Put("audio/radio.tsv", AsBytes(TableText()));
        Report("Converting VCS weather");
        auto climate = ExtractClimate(Source());
        Put(".install/source/timecyc.bin", climate.original);
        Put("data/timecyc.dat", AsBytes(climate.dat));
        Put("data/weather.dat", climate.weather);
        {
            auto bank =
                cuts::Convert(Source(), [&](const auto& scene) { Report("Converting cutscene " + scene); });
            Put("anim/cuts.dir", bank.dir);
            Put("anim/cuts.img", bank.img);
        }
        Bytes tiles;
        Stage("models/radar.img", 4495360, "5b23c89973e6e8436f322b6ace4488851aeaf42cc2922ebd6875855c4abe5260",
              [&](Size offset, u8* dst, u32 n)
              {
                  if (!offset)
                      tiles = Radar(directory, [&] { Report("Converting radar tiles"); });
                  Require(tiles.size() == 4495360, "incorrect radar archive size");
                  memcpy(dst, tiles.data() + offset, n);
              });
        Bytes().swap(tiles);
        Put(SpeechName(endGame.scene), CutDialogue(Source(), endGame, [&] { Report("Decoding ending theme"); }));
        Put(SpeechName(missionPassed.scene),
            CutDialogue(Source(), missionPassed, [&] { Report("Decoding mission completion cue"); }));
        for (const auto& stream : sceneStreams)
        {
            auto message = std::string("Decoding cutscene ") + stream.scene;
            Put(SpeechName(stream.scene), CutDialogue(Source(), stream, [&] { Report(message); }));
        }
        m_Total = m_Done + 1;
        for (auto& st : stations)
            m_Total += st.size;
        for (auto& st : stations)
            Extract(AudioName(st), std::string("AUDIO/MUSIC/") + st.name + ".VB", st.size, st.hash);
        m_Disc.reset();
        runtime->Convert();
        m_Reserve = 0;
        runtime.reset();
        Publish();
        FinishInstall(m_Root, m_Work, m_bConsent);
        if (m_Progress)
            m_Progress(full ? "Installation complete" : "Core complete", m_Total, m_Total);
    }
} // namespace stories::install

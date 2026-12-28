#include "Installer/Installer.h"
#include "Installer/BuildingConverter.h"
#include <bit>
#include <cmath>
#include "Installer/TextureConverter.h"
#include "Installer/SpeechBank.h"
#include "Installer/CutsceneConverter.h"
#include "Installer/TimeCycleConverter.h"
#include "Installer/VehicleConverter.h"
namespace vcs::install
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
        list.insert(list.end(), {"models/fonts.txd", "models/hud.txd", "models/emphud.txd", "models/vcparticle.txd", "data/modelkeys.tsv",
                                 "data/info.zon", "data/empire.dat", "data/scriptcol.dat"});
        list.insert(list.end(), {"models/vcsicons.txd", "data/radar.tsv", ".install/speech.txt", "audio/MISCOM2.wav"});
        for (const auto& stream : sceneStreams)
            if (std::string_view(stream.scene) != "JERA1")
                list.push_back(SpeechName(stream.scene));
        for (auto& st : stations)
            list.push_back(AudioName(st));
        return list;
    }

    std::string Receipt(const fs::path& root)
    {
        std::ostringstream out;
        out << revision << '\n';
        auto files = Required();
        if (fs::exists(root / VehicleSource))
            files.push_back(VehicleSource);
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
        for (auto& name : files)
        {
            auto p = root / name;
            if (!fs::is_regular_file(p))
                return {};
            out << name << ' ' << fs::file_size(p) << ' ' << fs::last_write_time(p).time_since_epoch().count()
                << '\n';
        }
        return out.str();
    }

    bool Ready(const fs::path& root)
    {
        auto path = root / "data/install.core";
        if (!fs::is_regular_file(path) || fs::file_size(path) > 256 * 1024)
            return false;
        auto stamp = Receipt(root);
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
            m_Progress(name, std::min(m_Total, m_Done + extra), m_Total);
    }

    CISOReader& CGameInstaller::Source()
    {
        if (!m_Disc)
        {
            Report("Checking US disc");
            m_Disc = std::make_unique<CISOReader>(m_SourcePath.empty() ? m_Root / "gtavcs.iso" : m_SourcePath);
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
        const fs::path relative(name);
        Directories(m_Root, relative.parent_path());
        Directories(m_Work, relative.parent_path());
        auto dst = m_Root / name, tmp = m_Work / name;
        Safe(dst);
        Safe(tmp);
        Report("Checking " + name);
        if (IsValid(dst, size, expected))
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

    void CGameInstaller::Publish()
    {
        Report("Committing verified files");
        auto backup =
            m_Root / ".backups" / std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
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
            for (auto& item : m_Pending)
            {
                auto dst = m_Root / item.name, temp = m_Work / item.name;
                Require(MoveFileExW(temp.c_str(), dst.c_str(),
                                    MOVEFILE_WRITE_THROUGH | (item.replace ? MOVEFILE_REPLACE_EXISTING : 0)) != 0,
                        "could not publish " + item.name);
                applied++;
            }
            auto stamp = Receipt(m_Root);
            Require(!stamp.empty(), "incomplete installation");
            auto tmp = m_Work / "stamp.tmp", dst = m_Root / "data/install.core";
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
            while (applied)
            {
                const auto& item = m_Pending[--applied];
                auto dst = m_Root / item.name;
                MoveFileExW(dst.c_str(), (m_Work / item.name).c_str(), MOVEFILE_REPLACE_EXISTING);
                if (item.replace)
                    CopyFileW((backup / item.name).c_str(), dst.c_str(), TRUE);
            }
            throw;
        }
    }

    static Bytes ModelKeys(CISOReader& source)
    {
        const auto bytes = ReadGameData(source);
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

    static std::pair<Bytes, Bytes> RoadGraph(CISOReader& disc)
    {
        const auto game = ReadGameData(disc);
        auto half = [&](unsigned pos)
        {
            Require(pos + 2 <= game.size(), "invalid path index");
            return unsigned(game[pos]) | unsigned(game[pos + 1]) << 8;
        };
        // US GAME.DTZ root[0] stores directed adjacency, weights and
        // references to shared lane records. The last nodes are pedestrians.
        const auto graph = Word(game, 0x20);
        const auto nodes = Word(game, graph), roads = Word(game, graph + 4), indices = Word(game, graph + 8);
        const auto links = Word(game, graph + 0x7BA0), weights = Word(game, graph + 0x7BA4);
        const auto count = Word(game, graph + 16);
        Require(count == 3079 && Word(game, graph + 12) == 8387 && Word(game, graph + 32) == 3177,
                "unsupported traffic graph");
        std::ostringstream out;
        unsigned cursor = 0;
        for (unsigned id = 0; id < count; ++id)
        {
            const unsigned at = nodes + id * 10;
            const auto flags = half(at + 8);
            int z = int8_t(game[at + 4]);
            Require(half(at + 6) == cursor, "invalid traffic adjacency");
            out << id << ' ' << int16_t(half(at)) << ' ' << int16_t(half(at + 2)) << ' ' << (z < 0 ? z - 100 : z)
                << ' ' << flags;
            for (unsigned i = 0; i < (flags & 15); ++i, ++cursor)
            {
                const unsigned target = half(links + cursor * 2) & 0x3fff;
                const auto index = half(indices + cursor * 2);
                Require(target < count && index < 3177 && weights + cursor < game.size(), "invalid traffic edge");
                const auto anchor = half(roads + index * 4) & 0x3fff;
                const auto lanes = half(roads + index * 4 + 2);
                Require(anchor == id || anchor == target, "invalid traffic lane anchor");
                out << ' ' << target << ' ' << unsigned(game[weights + cursor]) << ' '
                    << ((lanes >> (anchor == id ? 3 : 0)) & 7);
            }
            out << '\n';
        }
        Require(cursor == 6354, "incomplete traffic graph");
        std::ostringstream pedestrians;
        Require(Word(game, graph + 20) == 5308 && nodes + 8387 * 10ULL <= game.size(), "bad pedestrian graph");
        for (unsigned id = count; id < 8387; ++id)
        {
            const unsigned at = nodes + id * 10;
            const int z = int8_t(game[at + 4]);
            const auto flags = half(at + 8);
            Require(half(at + 6) == cursor && !(flags & 0x100), "invalid pedestrian node");
            pedestrians << id << ' ' << int16_t(half(at)) << ' ' << int16_t(half(at + 2)) << ' '
                        << (z < 0 ? z - 100 : z) << ' ' << flags << '\n';
            cursor += flags & 15;
        }
        Require(cursor == 17652, "incomplete pedestrian graph");
        return {AsBytes(out.str()), AsBytes(pedestrians.str())};
    }

    static Bytes ScriptColours(CISOReader& disc, bool traffic = false)
    {
        const auto game = ReadGameData(disc);
        const auto palette = Word(game, 0x90), table = Word(game, 60);
        std::ostringstream out;
        for (unsigned id = 0; id < Word(game, 56); ++id)
        {
            unsigned at = Word(game, table + id * 4);
            if (!at || (game[at + 16] != 6 && game[at + 16] != 7))
                continue;
            const bool car = game[at + 16] == 6;
            if (traffic && !car)
                continue;
            // SLUS 00395E08/00395ED0 and the script-only table have different offsets.
            unsigned count = game[at + (traffic ? 0x161 : car ? 0x162 : 0x47)];
            if (traffic && !count)
                continue;
            Require(!traffic || 0x163 + 2 * count <= 0x177, "invalid vehicle palette count");
            unsigned stride = car ? 2 : 4;
            for (unsigned set = 0; set < std::max(1u, count); ++set)
            {
                out << id << ' ' << set;
                for (unsigned k = 0; k < stride; ++k)
                {
                    // Slot colours come from the shared palette or local RGB triples.
                    const auto index = game[at + (traffic ? 0x163 : car ? 0x173 : 0x49) + set * stride + k];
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
        const auto game = ReadGameData(disc);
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
            else if (const auto store = ins & 0xffe0ffff; store == 0xe7a00010 || store == 0xe6600004 || store == 0xe6600008)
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

    void CGameInstaller::Install()
    {
        const bool ready = Ready(m_Root);
        // Older installations without a vehicle table remain usable without a disc.
        const bool offline = m_SourcePath.empty() && !fs::is_regular_file(m_Root / "gtavcs.iso");
        if (ready && offline && !fs::is_regular_file(m_Root / VehicleSource))
            return;
        Directories(m_Root, fs::path(".install") / revision);
        InstallVehicles(*this);
        if (ready && offline)
        {
            if (!m_Pending.empty())
                Publish();
            return;
        }
        const bool needSounds = std::any_of(std::begin(frontendSamples), std::end(frontendSamples),
            [&](auto s) { return !fs::is_regular_file(m_Root / FrontendSoundName(s.name)); });
        Size extra = 0;
        for (const auto& s : scriptStreams)
            if (!fs::is_regular_file(m_Root / ScriptStreamName(s)))
                extra += s.size;
        const bool needColours = !fs::exists(m_Root / "data/carcols.dat");
        const bool needRoads = !fs::exists(m_Root / "data/paths/roads.dat");
        const bool needPedestrians = !fs::exists(m_Root / "data/paths/ped.dat");
        const bool needBuildings = !fs::exists(m_Root / "data/maps/buildings.dat");
        const bool needLevels = !fs::exists(m_Root / "data/map.zon");
        const bool needEmpireModels = !fs::exists(m_Root / "data/maps/empire.dat");
        if (ready && !needEmpireModels && !needLevels && !needBuildings && !needPedestrians && !needRoads && !needColours && !needSounds && !extra &&
            fs::is_regular_file(m_Root / "txd/loadsc0.txd"))
        {
            bool complete = true;
            for (unsigned i = 0; i < SplashCount; ++i)
                complete &= fs::is_regular_file(m_Root / ("txd/loadsc" + std::to_string(i) + ".txd"));
            if (complete)
            {
                if (!m_Pending.empty())
                    Publish();
                return;
            }
        }
        m_Total = SplashCount * 1024 * 1024 + extra;
        if (!ready)
        {
            m_Total += 156 * 1024 * 1024 + missionPassed.size / 16 * 56 + 44;
            for (const auto& stream : sceneStreams)
                m_Total += Size(stream.size) / 16 * 56 + 44;
            for (auto& st : stations)
                m_Total += st.size;
        }
        for (unsigned i = 0; i < SplashCount; ++i)
        {
            auto name = "loadsc" + std::to_string(i);
            auto file = "txd/" + name + ".txd";
            if (!fs::exists(m_Root / file))
                Put(file, Dictionary(name, Splash(Source(), i), 512));
        }
        if (needEmpireModels)
            Put("data/maps/empire.dat", ExtractEmpireModels(Source()));
        if (needLevels)
            Put("data/map.zon", ExtractZones(Source(), true));
        if (needBuildings)
            Put("data/maps/buildings.dat", ExtractBuildingData(Source()));
        if (needRoads || needPedestrians)
        {
            const auto [roads, pedestrians] = RoadGraph(Source());
            if (needRoads)
                Put("data/paths/roads.dat", roads);
            if (needPedestrians)
                Put("data/paths/ped.dat", pedestrians);
        }
        if (needColours)
            Put("data/carcols.dat", ScriptColours(Source(), true));
        if (needSounds)
            for (const auto& [name, wave] : FrontendSounds(Source()))
                if (!fs::exists(m_Root / FrontendSoundName(name)))
                    Put(FrontendSoundName(name), wave);
        for (const auto& s : scriptStreams)
            if (!fs::exists(m_Root / ScriptStreamName(s)))
                Extract(ScriptStreamName(s), ScriptStreamMember(s), s.size, s.hash);
        if (ready)
            return Publish();
        auto main = Extract("data/main.scm", "MAIN.SCM", 1876562, mainHash);
        Put("data/script/missions.sha256", MissionDigests(SmallFile(main)));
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
                      tiles = Radar(Source(), [&] { Report("Converting radar tiles"); });
                  Require(tiles.size() == 4495360, "incorrect radar archive size");
                  memcpy(dst, tiles.data() + offset, n);
              });
        Bytes().swap(tiles);
        Put(SpeechName(missionPassed.scene),
            CutDialogue(Source(), missionPassed, [&] { Report("Decoding mission completion cue"); }));
        for (const auto& stream : sceneStreams)
        {
            auto message = std::string("Decoding cutscene ") + stream.scene;
            Put(SpeechName(stream.scene), CutDialogue(Source(), stream, [&] { Report(message); }));
        }
        {
            CSpeechBank voices(Source());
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
            std::string index;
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
        m_Total = m_Done + 1;
        for (auto& st : stations)
            m_Total += st.size;
        for (auto& st : stations)
            Extract(AudioName(st), std::string("AUDIO/MUSIC/") + st.name + ".VB", st.size, st.hash);
        m_Disc.reset();
        Publish();
        if (m_Progress)
            m_Progress("Core complete", m_Total, m_Total);
    }
} // namespace vcs::install

#include "Installer/DiscConversion.h"
#include "Installer/ScriptInventory.h"
#include "Installer/CastConverter.h"
#include "Installer/HostConverter.h"
#include "Installer/ViceActors.h"
#include "Installer/ViceWorld.h"
#include <fstream>
#include <sstream>

namespace stories::install
{
    namespace
    {
        constexpr char PreviousRuntime[] = "VCS-SLUS21590-runtime-4";

        bool RuntimeName(const std::string& name)
        {
            const fs::path path(name);
            if (name.empty() || name.size() > 128 || path.has_root_path() || path.generic_string() != name ||
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./-") != std::string::npos)
                return false;
            for (const auto& part : path)
                if (part.empty() || part == "." || part == "..")
                    return false;
            return name.starts_with("data/") || name.starts_with("models/") ||
                   name.starts_with(".install/retarget/") || name.starts_with(".install/host/") ||
                   name == "anim/ped.ifp" || name == "text/lines.tsv";
        }

    } // namespace

    bool NeedsFaceUpgrade(const fs::path& root)
    {
        std::ifstream input(root / RuntimeIndex);
        char revision[sizeof PreviousRuntime]{};
        return input.getline(revision, sizeof revision) && std::string_view(revision) == PreviousRuntime;
    }

    bool AddRuntimeFiles(const fs::path& root, std::vector<std::string>& files)
    {
        auto path = root / RuntimeIndex;
        if (!fs::is_regular_file(path) || fs::file_size(path) > 65536)
            return false;
        std::ifstream input(path);
        std::string name;
        std::set<std::string> names(files.begin(), files.end());
        if (!std::getline(input, name) || (name != RuntimeRevision && name != PreviousRuntime))
            return false;
        files.push_back(RuntimeIndex);
        while (std::getline(input, name))
        {
            if (!RuntimeName(name) || !names.insert(name).second)
                return false;
            files.push_back(name);
        }
        return input.eof() && names.contains("data/story.dat") && names.contains("models/city.img") &&
               names.contains("models/baxter.img") && names.contains("models/story.img") &&
               names.contains("data/cutscenes.tsv") && names.contains("anim/ped.ifp");
    }

    CDiscConversion::CDiscConversion(CGameInstaller& installer) : m_Installer(installer)
    {
        if (installer.m_Host.empty())
            return;
        Require(fs::space(installer.m_Work).available > 5ULL * 1024 * 1024 * 1024,
                "Insufficient space for VCS conversion");
        m_Work = installer.m_Work /
                 ("disc-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        Require(fs::create_directory(m_Work), "Cannot allocate conversion workspace");
        Directories(m_Work, "input/data/script");
        Directories(m_Work, "out/data/maps");
        Directories(m_Work, "out/models");
    }

    CDiscConversion::~CDiscConversion()
    {
        if (m_Work.empty() || m_Work.parent_path() != m_Installer.m_Work)
            return;
        std::error_code ec;
        fs::remove_all(m_Work, ec);
    }

    fs::path CDiscConversion::RawModels() const
    {
        return m_Work.empty() ? fs::path{} : m_Work / "input/models.img";
    }

    void CDiscConversion::PrepareInputs()
    {
        auto copy = [&](const std::string& name, const char* dest)
        {
            const bool staged = std::any_of(m_Installer.m_Pending.begin(), m_Installer.m_Pending.end(),
                                            [&](const auto& item) { return item.name == name; });
            const auto& root = staged ? m_Installer.m_Work : m_Installer.m_Root;
            Require(m_Installer.m_Expected.contains(name), "Unverified disc input " + name);
            fs::copy_file(root / name, m_Work / "input" / dest);
        };
        copy(".install/roster.tsv", "roster.tsv");
        copy("anim/cuts.img", "cuts.img");
        copy("anim/cuts.dir", "cuts.dir");
        CCastConverter(m_Installer.Source(), m_Work / "input",
                       [this] { m_Installer.Report("Converting VCS cast"); })
            .Convert();
        copy("text/soldier.tsv", "soldier.tsv");
        for (const auto* name :
             {"data/main.scm", "data/script/missions.sha256", "data/opcodes.txt", "data/opcode_aliases.txt"})
            copy(name, name);
        scm::CScriptImage image;
        image.Load(m_Work / "input/data", false, eStory::VCS);
        std::ofstream inventory(m_Work / "input/script.txt");
        CScriptInventory::Write(image, inventory, [this] { m_Installer.Report("Indexing script assets"); });
        inventory.close();
        Require(bool(inventory), "Cannot save VCS script inventory");
    }

    void CDiscConversion::Import(const fs::path& file, const std::string& name)
    {
        const auto size = fs::file_size(file);
        Require(size && size <= UINT32_MAX, "Invalid converted size " + name);
        std::ifstream input(file, std::ios::binary);
        CDigest hash;
        auto& buffer = m_Installer.m_Buffer;
        for (Size pos = 0; pos < size;)
        {
            auto n = u32(std::min<Size>(size - pos, buffer.size()));
            Require(bool(input.read((char*)buffer.data(), n)), "Cannot verify " + name);
            hash.Add(buffer.data(), n);
            pos += n;
        }
        input.seekg(0);
        m_Installer.Stage(name, u32(size), hash.Finish(), [&](Size, u8* dest, u32 n)
                          { Require(bool(input.read((char*)dest, n)), "Cannot import " + name); });
    }

    void CDiscConversion::Convert()
    {
        if (m_Work.empty())
            return;
        PrepareInputs();
        CViceWorld::Convert(m_Installer.Source(), m_Installer.m_Host, m_Work,
                            [this] { m_Installer.Report("Converting VCS world"); });
        CViceActors::Convert(m_Installer.Source(), m_Installer.m_Host, m_Work,
                             [this] { m_Installer.Report("Converting VCS actors and animation"); });
        const auto out = m_Work / "out";
        Safe(out);
        CHostConverter(m_Installer.m_Host, out).Vice(m_Work / "input");
        std::map<std::string, fs::path> outputs;
        for (const auto& entry : fs::recursive_directory_iterator(out))
        {
            Safe(entry.path());
            if (entry.is_directory())
                continue;
            const auto name = entry.path().lexically_relative(out).generic_string();
            Require(entry.is_regular_file() && RuntimeName(name) && outputs.emplace(name, entry.path()).second,
                    "Unexpected converter output " + name);
            m_Installer.m_Total += entry.file_size();
        }
        m_Installer.m_Reserve = 0;
        std::ostringstream list;
        list << RuntimeRevision << '\n';
        for (const auto& [name, file] : outputs)
        {
            Import(file, name);
            if (name != "models/gta3.img" && name != "models/gta3.dir")
                list << name << '\n';
        }
        m_Installer.Put(RuntimeIndex, AsBytes(list.str()));
    }
} // namespace stories::install

#include "Installer/DiscConversion.h"
#include <fstream>
#include <sstream>

namespace stories::install
{
    namespace
    {
        using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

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

        std::string ReadStatus(const fs::path& work)
        {
            std::ifstream input(work / "status");
            std::string line;
            if (std::getline(input, line) && line.size() < 80)
                return line;
            return "Converting VCS resources";
        }

        std::string WorkerError(const fs::path& work)
        {
            std::ifstream input(work / "worker.log");
            std::string line, last;
            while (std::getline(input, line))
                if (!line.empty())
                    last = line;
            return "Disc conversion failed\n" + last.substr(0, 96);
        }
    } // namespace

    bool AddRuntimeFiles(const fs::path& root, std::vector<std::string>& files)
    {
        auto path = root / RuntimeIndex;
        if (!fs::is_regular_file(path) || fs::file_size(path) > 65536)
            return false;
        std::ifstream input(path);
        std::string name;
        std::set<std::string> names(files.begin(), files.end());
        if (!std::getline(input, name) || name != RuntimeRevision)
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
        copy("text/soldier.tsv", "soldier.tsv");
        for (const auto* name :
             {"data/main.scm", "data/script/missions.sha256", "data/opcodes.txt", "data/opcode_aliases.txt"})
            copy(name, name);
    }

    void CDiscConversion::RunWorker()
    {
        auto tool = fs::absolute(m_Installer.m_Host / "scripts/StoriesInstaller.exe");
        Safe(tool);
        Require(fs::is_regular_file(tool), "Missing scripts/StoriesInstaller.exe");
        const auto disc =
            m_Installer.m_SourcePath.empty() ? m_Installer.m_Root / DiscFileName : m_Installer.m_SourcePath;
        std::wstring line;
        for (const auto& arg : {tool, m_Installer.m_Host, disc, m_Work})
            line += L"\"" + fs::absolute(arg).wstring() + L"\" ";
        RunDiscWorker(tool, m_Work, line, [this] { m_Installer.Report(ReadStatus(m_Work)); });
    }

    void RunDiscWorker(const fs::path& tool, const fs::path& work, const std::wstring& arguments,
                       const std::function<void()>& poll)
    {
        Safe(tool);
        Require(fs::is_regular_file(tool), "Missing scripts/StoriesInstaller.exe");
        auto line = arguments;
        Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        Require(job &&
                    SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)),
                "Cannot create conversion job");
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION proc{};
        Require(CreateProcessW(tool.c_str(), line.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, work.c_str(), &startup, &proc),
                "Cannot start Stories installer");
        Handle process(proc.hProcess, CloseHandle), thread(proc.hThread, CloseHandle);
        if (!AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(thread.get()) == DWORD(-1))
        {
            TerminateProcess(process.get(), 1);
            throw std::runtime_error("Cannot start isolated converter");
        }
        try
        {
            DWORD state;
            while ((state = WaitForSingleObject(process.get(), 250)) == WAIT_TIMEOUT)
                poll();
            DWORD code = 1;
            if (state != WAIT_OBJECT_0 || !GetExitCodeProcess(process.get(), &code) || code)
                throw std::runtime_error(WorkerError(work));
        }
        catch (...)
        {
            TerminateJobObject(job.get(), 1);
            WaitForSingleObject(process.get(), 5000);
            throw;
        }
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
        RunWorker();
        const auto out = m_Work / "out";
        Safe(out);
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

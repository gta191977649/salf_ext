#include "Installer/MissionPack.h"
#include "Installer/Installer.h"

namespace stories::install
{
    // SA checks the two native bootstrap files in the active profile before loading a level.
    static void PrepareFiles(const fs::path& profile, const char* pack, std::span<const tMissionPackFile> files)
    {
        Directories(profile, pack);
        const auto root = profile / pack;
        for (const auto& file : files)
        {
            const auto path = root / file.name;
            Safe(path);
            if (fs::exists(path))
            {
                const auto bytes = SmallFile(path);
                Require(std::ranges::equal(bytes, file.data), std::string(pack) + " conflict in " + file.name);
            }
        }
        // The selector reads MPACK.DAT. Publish it only after the other two files are available.
        for (const auto& file : files)
        {
            const auto path = root / file.name;
            if (fs::exists(path))
                continue;
            auto temp = path;
            temp += ".vcs-" + std::to_string(GetCurrentProcessId()) + ".tmp";
            HANDLE handle =
                CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            Require(handle != INVALID_HANDLE_VALUE, std::string("Cannot stage ") + pack);
            DWORD written = 0;
            const bool ok = WriteFile(handle, file.data.data(), DWORD(file.data.size()), &written, nullptr) &&
                            written == file.data.size() && FlushFileBuffers(handle);
            CloseHandle(handle);
            if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH))
            {
                DeleteFileW(temp.c_str());
                throw std::runtime_error(std::string("Cannot publish ") + pack + "/" + file.name);
            }
        }
    }

    void PrepareMissionPack(const fs::path& profile)
    {
        PrepareFiles(profile, "MPACK/MPACK4", MissionPackFiles);
    }

    void PrepareLcsBootstrap(const fs::path& profile, const fs::path& root)
    {
        const auto script = SmallFile(root / ".install/host/scr.scm");
        const auto text = SmallFile(root / ".install/host/text.gxt");
        const tMissionPackFile files[] = {{"SCR.SCM", script}, {"TEXT.GXT", text}};
        PrepareFiles(profile, "MPACK/MPACK5", files);
    }
} // namespace stories::install

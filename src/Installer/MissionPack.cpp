#include "Installer/MissionPack.h"
#include "Installer/Installer.h"

namespace stories::install
{
    // Only the SA bootstrap belongs in the profile. VCS MAIN.SCM remains under the DLC root.
    void PrepareMissionPack(const fs::path& profile)
    {
        Directories(profile, "MPACK/MPACK4");
        const auto root = profile / "MPACK/MPACK4";
        for (const auto& file : MissionPackFiles)
        {
            const auto path = root / file.name;
            Safe(path);
            if (fs::exists(path))
            {
                const auto bytes = SmallFile(path);
                Require(std::ranges::equal(bytes, file.data), std::string("MPACK4 conflict in ") + file.name);
            }
        }
        // The selector reads MPACK.DAT. Publish it only after the other two files are available.
        for (const auto& file : MissionPackFiles)
        {
            const auto path = root / file.name;
            if (fs::exists(path))
                continue;
            auto temp = path;
            temp += ".vcs-" + std::to_string(GetCurrentProcessId()) + ".tmp";
            HANDLE handle =
                CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            Require(handle != INVALID_HANDLE_VALUE, "Cannot stage MPACK4");
            DWORD written = 0;
            const bool ok = WriteFile(handle, file.data.data(), DWORD(file.data.size()), &written, nullptr) &&
                            written == file.data.size() && FlushFileBuffers(handle);
            CloseHandle(handle);
            if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH))
            {
                DeleteFileW(temp.c_str());
                throw std::runtime_error(std::string("Cannot publish MPACK4 ") + file.name);
            }
        }
    }
} // namespace stories::install

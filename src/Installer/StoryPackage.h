#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    namespace package
    {
        using Rows = std::vector<std::string>;
        using Aliases = std::map<std::string, std::string>;
        std::string Lower(std::string value);
        std::string Upper(std::string value);
        fs::path Resource(const fs::path& root, const fs::path& work, const std::string& path);
        Rows Read(const fs::path& file);
        void Write(const fs::path& file, const Rows& rows);
        void WriteBinary(const fs::path& file, View bytes);
        Rows Fields(std::string line);
        std::string Join(const Rows& fields, const std::string& sep);
        bool Digits(std::string_view value);
        std::string Rename(std::string row, const Aliases& aliases);
        void Replace(std::string& line, const std::string& key, const std::string& value);
    } // namespace package
    class CStoryPackage
    {
    public:
        static void Convert(const fs::path& root, const fs::path& work, View game, bool liberty,
                            const std::function<void()>& poll);
    };
} // namespace stories::install

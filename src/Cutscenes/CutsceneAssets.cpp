#include "Core/GameResources.h"
#include "Cutscenes/CutsceneAssets.h"
#include "Core/FileMgr.h"
namespace stories
{
    std::vector<tCutsceneAssets> ReadCutsceneIndex(const fs::path& data)
    {
        std::ifstream in((data.has_extension() ? data : data / "cutscenes.tsv"));
        if (!in && !fs::exists((data.has_extension() ? data : data / "cutscenes.tsv")))
            return {{"JERA1", "jera1", "vcoffice", 2, 8413, 7}};
        std::vector<tCutsceneAssets> entries;
        std::set<std::string> unique;
        tCutsceneAssets item;
        while (in >> item.key)
        {
            Require(in >> item.block >> item.area >> item.frames >> item.count && item.area >= 0 &&
                        item.area < 256 && item.count && item.count <= 64 && item.frames && item.frames <= 36001 &&
                        item.block.size() <= 15 && item.key.size() <= 8 && unique.insert(item.key).second &&
                        item.key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos &&
                        item.block.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos,
                    "invalid cutscene index entry");
            item.folder = item.key;
            for (char& c : item.folder)
                c = char(tolower(static_cast<unsigned char>(c)));
            entries.push_back(item);
        }
        Require(in.eof() && !entries.empty(), "invalid cutscene index");
        return entries;
    }

    tCutsceneAssets GetCutsceneAssets(const std::string& key)
    {
        for (auto& entry : ReadCutsceneIndex(ResourcePath("CUTSCENES")))
            if (entry.key == key)
                return entry;
        throw std::runtime_error("Missing VCS cast for " + key);
    }
} // namespace stories

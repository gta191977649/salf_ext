#include "Streaming/ModelInfo.h"
#include "Platform/SA/Addresses.h"
#include "Core/FileMgr.h"
namespace vcs
{
    CModelInfo::~CModelInfo()
    {
        for (auto [slot, colour] : m_CustomColours)
            if (*slot == colour)
                *slot = 0;
    }

    int CModelInfo::CarColour(u32 rgb)
    {
        // The limit adjuster relocates the table. Verify the render and garage references agree.
        auto table = *reinterpret_cast<u32**>(sa::addr::CarColoursOperand);
        if (!table || table != *reinterpret_cast<u32**>(sa::addr::GarageColoursOperand))
            return -1;
        int available = -1;
        const int count = uintptr_t(table) == sa::addr::DefaultCarColours ? 128 : 256;
        const u32 rgba = rgb | 0xff000000;
        for (int i = 0; i < count; ++i)
        {
            if (table[i] == rgba)
                return i;
            if (!table[i] && available < 0)
                available = i;
        }
        if (available >= 0)
        {
            table[available] = rgba;
            m_CustomColours.emplace(&table[available], rgba);
        }
        return available;
    }

    int CModelInfo::FindModel(const std::string& name) const
    {
        // VCS stores the running CRC of the uppercase ASCII model name.
        u32 key = ~0u;
        for (unsigned char c : name)
        {
            key ^= c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
            for (int bit = 0; bit < 8; ++bit)
                key = (key >> 1) ^ ((key & 1) ? 0xedb88320u : 0u);
        }
        auto it = m_Keys.find(key);
        return it == m_Keys.end() ? -1 : it->second;
    }

    void CModelInfo::Initialise(CTheScripts& r)
    {
        std::ifstream f(fs::path(rootDir) / "data/models.tsv");
        int src, dst;
        std::string kind;
        while (f >> src >> dst >> kind)
        {
            Require(src >= 0 && src < 370 && dst > 0 && dst <= 611 && m_Models.emplace(src, dst).second,
                    "bad model binding");
        }
        Require(m_Models.size() >= 306, "incomplete model table");
        std::ifstream names(fs::path(rootDir) / "data/modelkeys.tsv");
        u32 key;
        while (names >> key >> src)
            Require(src >= 0 && src < 370 && m_Keys.emplace(key, src).second, "invalid VCS model key");
        Require(names.eof() && m_Keys.size() == 312, "incomplete VCS model key table");
        std::ifstream colours(fs::path(rootDir) / "data/scriptcol.dat");
        std::string record;
        while (std::getline(colours, record))
        {
            std::istringstream row(record);
            std::array<u32, 4> rgb{};
            int set;
            Require(bool(row >> src >> set >> rgb[0] >> rgb[1]), "bad script colour table");
            row >> rgb[2] >> rgb[3];
            if (m_Models.contains(src))
                m_Colours[{m_Models.at(src), set}] = rgb;
        }
        std::ifstream cars(fs::path(rootDir) / "data/carcols.dat");
        int set;
        u32 primary, secondary;
        while (cars >> src >> set >> primary >> secondary)
            if (m_Models.contains(src))
                m_CarColours[{m_Models.at(src), set}] = {primary, secondary};
        std::ifstream objectsFile(fs::path(rootDir) / "data/objects.tsv");
        std::map<std::string, int> objectsByName;
        std::string line;
        while (std::getline(objectsFile, line))
        {
            std::istringstream row(line);
            if (!(row >> kind >> dst))
                continue;
            objectsByName.emplace(kind, dst);
            if (row >> src && src > 0)
                m_Models.emplace(src, dst);
        }
        // Bind the canonical vcw<ID> entry when a script references an
        // installed map model by positive PS2 ID. Dedicated script assets
        // take precedence over map assets and their split LOD variants.
        std::ifstream city(fs::path(rootDir) / "data/maps/city.ide");
        while (std::getline(city, line))
        {
            std::istringstream row(line);
            char comma, v, c, w;
            if (row >> dst >> comma >> v >> c >> w >> src && comma == ',' && v == 'v' && c == 'c' && w == 'w' &&
                row.peek() == ',' && dst > 0 && dst < 20000 && src >= 370 && src < 7941)
                m_Models.try_emplace(src, dst);
        }
        auto& im = r.m_VM.m_Image;
        u32 p = im.m_nModelTable + 12 + im.Read<u32>(im.m_nModelTable + 8) * 2;
        u32 count = im.Read<u32>(p);
        Require(p + 4 + 24ULL * count == im.Read<u32>(im.m_nModelTable + 3), "invalid script object table");
        for (u32 i = 1; i < count; ++i)
        {
            std::string name;
            for (int j = 0; j < 24; j++)
            {
                char c = im.Read<char>(p + 4 + i * 24 + j);
                if (!c)
                    break;
                name += c;
            }
            // Special pickup models are selected by SA's pickup logic by their native model ID.
            static const std::map<std::string, int> pickups = {
                {"INFO", 1239}, {"HEALTH", 1240}, {"BODYARMOUR", 1242}, {"BRIBE", 1247},
                {"KILLFRENZY", 1254}, {"PICKUPSAVE", 1277}};
            if (pickups.contains(name))
                m_Models.emplace(-int(i), pickups.at(name));
            else if (objectsByName.contains(name))
                m_Models.emplace(-int(i), objectsByName.at(name));
            if (!_stricmp(name.c_str(), "PICKUPSAVE"))
                m_nSaveModel = -int(i);
        }
        r.m_Log << "MODELS bound=" << m_Models.size() << "\n" << std::flush;
    }

    int CModelInfo::GetModelId(int vcs) const
    {
        auto it = m_Models.find(vcs);
        return it == m_Models.end() ? -1 : it->second;
    }
} // namespace vcs

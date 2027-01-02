#include "Installer/ViceActors.h"
#include "Installer/ViceAnimation.h"
#include "Installer/ViceScenes.h"
#include "Installer/ViceSkin.h"
#include "Installer/ImgArchive.h"
#include "Installer/RwSection.h"
#include "Installer/Installer.h"
#include "Installer/TextureConverter.h"
#include "Installer/VehicleRig.h"
#include <charconv>

namespace stories::install
{
    namespace
    {
        // The host slot and optional donor select the SA engine class and handling ID.
        struct tSlot
        {
            u32 id, donor = 0;
        };
        const std::map<u32, tSlot> Vehicles{
            {170, {568}},      {173, {501, 469}}, {178, {481}}, {179, {509, 481}}, {181, {486}},
            {185, {590, 452}}, {186, {560}},      {187, {451}}, {188, {548}},      {189, {563}},
            {190, {581, 523}}, {191, {523}},      {193, {598}}, {198, {539}},      {199, {401}},
            {202, {448, 462}}, {204, {597}},      {207, {596}}, {208, {571}},      {215, {452}},
            {218, {433}},      {221, {578, 433}}, {222, {512}}, {225, {595}},      {231, {586, 463}},
            {233, {606, 473}}, {234, {427}},      {235, {498}}, {244, {423}},      {248, {484}},
            {249, {607, 484}}, {252, {521}},      {254, {533}}, {256, {603}},      {257, {446}},
            {263, {447}},      {264, {608, 446}}, {265, {518}}, {267, {535}},      {268, {490}},
            {269, {505}},      {273, {402}},      {274, {426}}, {276, {421}},      {279, {417}},
            {280, {577}}};
        constexpr u32 Weapons[] = {330, 331, 321, 333, 334, 335, 336, 337, 338, 326, 339, 341, 342,
                                   343, 344, 345, 346, 348, 355, 349, 351, 350, 356, 372, 352, 347,
                                   353, 358, 357, 359, 361, 360, 362, 364, 367, 0,   322, 323, 363};
        const std::map<u32, u32> Peds{{0, 9}, {11, 14}, {135, 15}, {151, 16}, {15, 181}, {143, 182}};

        struct tIde
        {
            using Row = std::vector<std::string>;
            std::vector<std::string> lines;
            std::map<u32, size_t> offsets;
            std::map<std::string, u32> names;
            std::map<u32, Row> rows;
            explicit tIde(const fs::path& path)
            {
                std::ifstream stream(path);
                for (std::string line; std::getline(stream, line);)
                {
                    lines.push_back(line);
                    u32 id = 0;
                    const auto [ptr, ec] = std::from_chars(line.data(), line.data() + line.size(), id);
                    if (ec != std::errc() || ptr == line.data() + line.size() || *ptr != ',')
                        continue;
                    const auto last = line.find_last_not_of(" \t\r");
                    const bool trailing = last != std::string::npos && line[last] == ',';
                    std::replace(line.begin(), line.end(), ',', ' ');
                    std::istringstream fields(line);
                    Row row;
                    for (std::string token; fields >> token;)
                        row.push_back(token);
                    if (trailing)
                        row.emplace_back();
                    Require(row.size() >= 2, "Bad host IDE row");
                    names[CViceActors::Lower(row[1])] = id;
                    rows[id] = std::move(row);
                    offsets[id] = lines.size() - 1;
                }
                Require(stream.eof() && !rows.empty(), "Missing host " + path.filename().string());
            }
            void Save(const fs::path& file)
            {
                std::ofstream output(file);
                for (auto& line : lines)
                    output << line << '\n';
                output.close();
                Require(bool(output), "Failed writing " + file.filename().string());
            }
            void Ped(u32 id, const std::string& name, const std::string& style = "man",
                     const std::string& block = "man")
            {
                lines.at(offsets.at(id)) = std::to_string(id) + ", " + name + ", " + name +
                                           ", CIVMALE, STAT_SENSIBLE_GUY, " + style + ", 0, 0, " + block +
                                           ", 1,4, PED_TYPE_GEN, VOICE_GEN_MALE01, VOICE_GEN_MALE01";
            }
            void Bind(u32 id, const Row& row)
            {
                auto& line = lines.at(offsets.at(id));
                line = row.front();
                for (size_t i = 1; i < row.size(); ++i)
                    line += "," + row[i];
            }
        };

        void Vehicle(tIde::Row& row, View game, u32 p, Bytes& mesh, u32 slot)
        {
            constexpr const char* classes[] = {
                "normal", "poorfamily", "richfamily",  "executive",  "worker",      "big",        "taxi",
                "moped",  "motorbike",  "leisureboat", "workerboat", "leisureboat", "leisureboat"};
            Require(p <= game.size() && game.size() - p >= 0x276 && row.size() >= 9, "Bad vehicle binding");
            row[5] = NameAt(game, p + 344, 8);
            auto group = game[p + 0x275];
            row[7] = group < std::size(classes) ? classes[group] : "ignore";
            row[8] = std::to_string(game[p + 0x272]);
            if (slot == 539)
            {
                Require(row[3] == "plane", "Vortex chassis required");
                mesh = CVehicleRig::Hovercraft(mesh);
            }
            if (row[3] == "plane")
                mesh = CVehicleRig::PlaneWheels(mesh);
            if (Word(game, p + 84) == 9)
            {
                Require(row[3] == "quad", "Quad chassis required");
                mesh = CVehicleRig::Quad(mesh);
            }
            if (row[3] == "car" || row[3] == "quad" || row[3] == "bike")
                for (u32 i = 0; i < 2; ++i)
                {
                    std::ostringstream text;
                    text << std::setprecision(7) << std::bit_cast<float>(Word(game, p + 88 + 4 * i));
                    row.at(12 + i) = text.str();
                }
        }

        void WeaponIcon(Bytes& txd, const std::string& icon)
        {
            auto dict = tRwSection::Find(txd, 22);
            Bytes body;
            Bytes alias;
            for (auto& section : tRwSection::Read(dict))
            {
                if (section.type == 21 && alias.empty())
                {
                    Require(Word(section.raw, 104) == 0x00400040 && icon.size() < 32,
                            "Bad VCS weapon icon " + icon);
                    alias.assign(section.raw.begin(), section.raw.end());
                    std::fill(alias.begin() + 32, alias.begin() + 64, 0);
                    std::copy(icon.begin(), icon.end(), alias.begin() + 32);
                }
                if (section.type == 3)
                    Append(body, alias);
                Append(body, section.raw);
            }
            if (alias.empty())
                return;
            Require(body.size() > 16 && ++body[12], "Too many weapon textures");
            txd = Chunk(22, body);
        }
    } // namespace

    std::string CViceActors::Lower(std::string name)
    {
        for (char& c : name)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        return name;
    }

    void CViceActors::Write(const fs::path& path, View data)
    {
        Safe(path);
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()), data.size());
        file.close();
        Require(bool(file), "Failed writing " + path.filename().string());
    }

    void CViceActors::Convert(CISOReader& disc, const fs::path& host, const fs::path& work,
                              const std::function<void()>& poll)
    {
        auto game = disc.GameData();
        const auto input = work / "input", out = work / "out", data = out / "data";
        Directories(out, "anim");
        const auto palette = Word(game, 0x90), table = Word(game, 60);
        Require(palette <= game.size() && game.size() - palette >= 720, "Missing VCS pedestrian palette");
        CViceAnimation anim(game, host);
        std::set<u32> groups, used;
        Bytes player;
        {
            CImgArchive source(input / "models.img");
            tIde peds(host / "data/peds.ide"), vehicles(host / "data/vehicles.ide"),
                weapons(host / "data/default.ide");
            auto next = peds.rows.lower_bound(20);
            std::ifstream roster(input / "roster.tsv");
            std::ostringstream models;
            std::string line;
            std::getline(roster, line);
            std::vector<Bytes> assets;
            std::vector<std::pair<std::string, View>> index;
            std::set<std::string> names;
            auto add = [&](const std::string& name, Bytes bytes)
            {
                Require(names.insert(Lower(name)).second, "Duplicate VCS stream " + name);
                index.emplace_back(name, assets.emplace_back(std::move(bytes)));
            };
            while (std::getline(roster, line))
            {
                std::istringstream fields(line);
                u32 id, type, key, tx;
                std::string name, status, stream;
                Require(bool(fields >> id >> type >> key >> tx >> name >> status >> stream),
                        "Invalid VCS roster record");
                if (status != "converted")
                    continue;
                poll();
                const auto p = Word(game, table + id * 4);
                Require(p <= game.size() && game.size() - p >= 52 && game[p + 16] == type &&
                            Word(game, p + 8) == key,
                        "Invalid PS2 model " + name);
                auto mesh = source.ReadModel(name + ".dff");
                auto texture = "vcs" + std::to_string(id);
                auto txd = source.ReadMember(texture + ".txd");
                Require(Word(txd, 0) == 22 && Word(txd, 4) <= txd.size() - 12, "Bad VCS TXD");
                txd.resize(Word(txd, 4) + 12);
                u32 slot;
                if (type == 7)
                {
                    const auto group = Word(game, p + 48);
                    groups.insert(group);
                    if (Peds.contains(id))
                        slot = Peds.at(id);
                    else
                    {
                        Require(next != peds.rows.end() && next->first < 260, "Insufficient host ped slots");
                        slot = (next++)->first;
                    }
                    if (slot < 17)
                        peds.Ped(slot, name);
                    else
                    {
                        const auto& [style, block] = anim.m_Styles.at(group);
                        peds.Ped(slot, name, style, block);
                    }
                    const bool special = stream == "special01";
                    Require((!special || (id == 15 && tx == 13)) && game.size() - p >= 252, "Bad VCS ped record");
                    mesh = CViceSkin::Pedestrian(std::move(mesh), special ? View{} : game.subspan(p, 252),
                                                 game.subspan(palette, 720), anim.m_Neutral);
                    if (!id)
                        player = mesh;
                }
                else
                {
                    auto& ide = type == 4 ? weapons : vehicles;
                    tSlot bind;
                    if (type == 4)
                    {
                        Require(id >= 330 && id - 330 < std::size(Weapons) && Weapons[id - 330],
                                "Unknown VCS weapon");
                        bind = {Weapons[id - 330]};
                    }
                    else
                        bind = Vehicles.contains(id) ? Vehicles.at(id) : tSlot{ide.names.at(name)};
                    slot = bind.id;
                    auto row = ide.rows.at(bind.donor ? bind.donor : slot);
                    name = Lower(ide.rows.at(slot).at(1));
                    row.at(0) = std::to_string(slot);
                    row.at(1) = name;
                    row.at(2) = texture;
                    if (type == 6)
                        Vehicle(row, game, p, mesh, slot);
                    else
                        WeaponIcon(txd, name + "icon");
                    ide.Bind(slot, row);
                }
                Require(used.insert(slot).second, "Duplicate SA model slot " + name);
                add(name + ".dff", std::move(mesh));
                add(texture + ".txd", std::move(txd));
                models << id << ' ' << slot << ' '
                       << (type == 7   ? "ped"
                           : type == 6 ? "vehicle"
                                       : "weapon")
                       << "\r\n";
            }
            Require(roster.eof() && assets.size() == 620 && Word(source.Directory(), 4) == assets.size() &&
                        !player.empty(),
                    "Incomplete VCS roster");
            for (u32 id : {17, 18, 19})
                peds.Ped(id, "office" + std::to_string(id));
            peds.Save(data / "peds.ide");
            vehicles.Save(data / "vehicles.ide");
            weapons.Save(data / "default.ide");
            Write(data / "models.tsv", AsBytes(models.str()));
            auto packed = CImgArchive::Pack(index);
            Write(out / "models/gta3.img", packed);
            Write(out / "models/gta3.dir", View(packed).subspan(8, 32 * assets.size()));
        }
        auto poses = anim.Convert(disc, groups, out, poll);
        CViceScenes::Convert(disc, work, player, std::move(poses), poll);
    }
} // namespace stories::install

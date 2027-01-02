#include "Streaming/HandlingDataMgr.h"
#include "Installer/VehicleConverter.h"

namespace stories
{
    namespace
    {
        struct tSourceProfile
        {
            int id, gears;
            float speed, flat, reverse;
            std::array<float, 18> ratios{};
            size_t count = 0;
            std::optional<tBoatProfile> boat;
        };

        tHandlingData ReadCar(std::istringstream& row, const tSourceProfile& source)
        {
            // Preserve all editable SA columns except the host animation group.
            tHandlingData h{};
            float drag, x, y, z, seat;
            std::array<float, 7> suspension{};
            unsigned submerged, abs, value, modelFlags, handlingFlags, front, rear, anim;
            char drive, engine;
            Require(bool(row >> h.mass >> h.turn >> drag >> x >> y >> z >> submerged >> h.traction >> h.loss >>
                         h.bias >> h.gears >> h.maxSpeed >> h.acceleration >> h.inertia >> drive >> engine >>
                         h.brake >> h.brakeBias >> abs >> h.steer),
                    "Invalid handling.cfg vehicle dynamics");
            for (float& value : suspension)
                Require(bool(row >> value) && std::abs(value) < 1000.f, "Invalid handling.cfg suspension");
            Require((row >> seat >> h.collision >> value >> std::hex >> modelFlags >> handlingFlags >> std::dec >>
                     front >> rear >> anim) &&
                        (row >> std::ws).eof(),
                    "Invalid handling.cfg flags");
            h.drag = drag;
            h.centre = {x, y, z};
            h.suspension = suspension;
            h.submerged = submerged;
            h.abs = abs;
            h.value = value;
            h.seat = seat;
            h.modelFlags = modelFlags;
            h.handlingFlags = handlingFlags;
            h.front = front;
            h.rear = rear;
            if (source.boat)
            {
                Require(submerged && submerged <= 255 && std::abs(x) < 100.f && std::abs(y) < 100.f &&
                            std::abs(z) < 100.f,
                        "Invalid boat centre of mass or immersion");
                h.boat = source.boat;
                h.boat->centre = {x, y, z};
                h.boat->suspension = suspension;
                h.boat->submerged = submerged;
                h.boat->buoyancy = h.mass * .8f / float(submerged);
            }
            h.drive = drive;
            h.engine = engine;
            Require(h.mass >= 1 && h.mass <= 100000 && h.turn > 0 && h.acceleration > 0 && h.acceleration < 1000 &&
                        h.maxSpeed > 0 && h.maxSpeed < 1800 && h.brake > 0 && h.brake < 1000 && h.gears >= 1 &&
                        h.gears <= 5 && (drive == 'F' || drive == 'R' || drive == '4') &&
                        (engine == 'P' || engine == 'D' || engine == 'E'),
                    "Out of range handling.cfg profile " + std::to_string(source.id));
            // The source already contains the result of the PS2 drag calculation.
            // Preserve its speed limits and rescale them when a user edits top speed.
            h.maxSpeed /= 180.f;
            // SA checks the limiter before indexing the next gear. A km/h
            // round trip can leave it one float above the last upshift.
            if (std::abs(h.maxSpeed - source.speed) < 1e-6f)
                h.maxSpeed = source.speed;
            h.acceleration *= .4f / (2500.f * (drive == '4' ? 4.f : 2.f));
            h.brake /= 2500.f;
            h.collision *= 2000.f / h.mass;
            h.flatSpeed = source.flat * (h.maxSpeed / source.speed);
            h.reverse = source.reverse * (h.maxSpeed / source.speed);
            h.useCompiledGears = source.count == 18 && source.gears == h.gears && h.maxSpeed == source.speed;
            if (h.useCompiledGears)
                h.ratios = source.ratios;
            return h;
        }

        void ReadDynamics(std::istringstream& row, tHandlingData& h, const tHandlingData& stock, bool lcs)
        {
            // The original generated CFG used SA templates for these columns.
            // An explicit per-field edit in a live CFG or mod wins over the disc.
            auto merge = [&](auto& field, auto prior)
            {
                auto replacement = prior;
                Require(bool(row >> replacement), "Missing vehicle dynamics field");
                if (field == prior)
                    field = replacement;
            };
            merge(h.drag, stock.drag);
            for (size_t i = 0; i < 3; ++i)
                merge(h.centre[i], stock.centre[i]);
            merge(h.submerged, stock.submerged);
            merge(h.abs, stock.abs);
            for (size_t i = 0; i < 7; ++i)
            {
                if (i != 2)
                    merge(h.suspension[i], stock.suspension[i]);
                else if (h.suspension[i] == stock.suspension[i])
                    h.suspension[i] = 0.f;
            }
            merge(h.seat, stock.seat);
            merge(h.value, stock.value);
            unsigned model{}, flags{};
            Require(bool(row >> model >> flags), "Missing Stories handling flags");
            if (lcs)
            {
                // LCS uses VC's single flag word. Translate semantic bits, never
                // reinterpret VC's chassis bits as SA transmission options.
                flags = (model & 3) | ((model >> 9) & 12) | ((model & 0x8000) << 7) |
                        ((model & 0x200000) << 2) | ((model & 0x4000000) >> 6) |
                        ((model & 0x2000000) >> 16) | ((model & 0x1000000) >> 10);
                model = ((model >> 5) & 7) | ((model & 0x4000) >> 11) | ((model & 12) << 2) |
                        ((model & 0x600) >> 3) | ((model & 16) << 4) | ((model & 0x800000) >> 13) |
                        ((model & 0x2000) >> 2) | ((model & 0x100000) >> 8) | ((model & 0x100) << 5) |
                        ((model & 0xf0000) << 8) | ((model & 0x10000000) << 2);
            }
            else
            {
                // SLUS-21590 tests 0x200 for narrow fronts. 0x100 does not narrow them.
                // The rear-first bit is 0x20000000, not SA's 0x800000.
                flags = (flags & ~0x800100u) | ((flags & 0x20000000u) >> 6);
            }
            if (h.modelFlags == stock.modelFlags)
                h.modelFlags = model;
            h.useSourceFlags = h.handlingFlags == stock.handlingFlags;
            if (h.useSourceFlags)
                h.handlingFlags = flags & 0x0fffffffu;
            merge(h.front, stock.front);
            merge(h.rear, stock.rear);
            Require(h.drag >= 0 && h.drag < 1000 && h.abs <= 1 && h.submerged && h.submerged <= 255 &&
                        h.front <= 3 && h.rear <= 3 && std::abs(h.seat) < 100, "Invalid vehicle dynamics");
            for (float v : h.centre)
                Require(std::abs(v) < 100, "Invalid centre of mass");
            for (float v : h.suspension)
                Require(std::abs(v) < 1000, "Invalid suspension");
            auto read = [&](auto& values)
            {
                for (auto& value : values)
                    Require((row >> value) && std::abs(value) < 1000, "Invalid specialised handling");
            };
            if (lcs)
            {
                read(h.ratios);
                h.useCompiledGears = h.gears == stock.gears && h.maxSpeed == stock.maxSpeed;
            }
            bool hull = false, rider = false;
            for (std::string tag; row >> tag;)
            {
                if (tag == "BIKE" && !h.bike)
                    read(h.bike.emplace());
                else if (tag == "FLIGHT" && !h.flight)
                    read(h.flight.emplace());
                else if (tag == "BOAT" && !hull)
                {
                    hull = true;
                    std::array<float, 14> values;
                    read(values);
                    if (!h.boat)
                        h.boat.emplace().dynamics = values;
                }
                else if (tag == "JETSKI" && !lcs && hull && !rider)
                {
                    rider = true;
                    std::array<float, 3> values;
                    read(values);
                    if (!h.boat->lean)
                        h.boat->lean = values;
                }
                else
                    throw std::runtime_error("Unexpected special handling " + tag);
            }
            if (h.boat)
            {
                h.boat->centre = h.centre;
                h.boat->submerged = h.submerged;
                h.boat->buoyancy = h.mass * .8f / float(h.submerged);
                h.boat->suspension = h.suspension;
            }
            h.hasDynamics = true;
        }
    } // namespace

    std::map<int, tHandlingData> CHandlingDataMgr::Load(const fs::path& path, eStory game, const fs::path& root)
    {
        std::ifstream in(path);
        std::map<std::string, tSourceProfile> sources;
        std::map<std::string, std::string> cars;
        tSourceProfile* previous = nullptr;
        for (std::string line; std::getline(in, line);)
        {
            std::istringstream row(line);
            std::string key;
            if (!(row >> key))
                continue;
            if (key == ";STORIES")
            {
                std::string name;
                tSourceProfile source{};
                Require(
                    (row >> source.id >> name >> source.speed >> source.flat >> source.reverse >> source.gears) &&
                        source.speed > 0 && source.speed < 10 && source.flat > 0 && source.flat < 10 &&
                        source.reverse < 0 && source.reverse > -10 && !sources.contains(name),
                    "Invalid Stories handling binding");
                previous = &sources.emplace(name, source).first->second;
            }
            else if (key == ";BOAT")
            {
                Require(previous && !previous->boat && game == eStory::VCS, "Unexpected boat profile");
                auto& boat = previous->boat.emplace();
                for (auto& value : boat.dynamics)
                    Require((row >> value) && std::abs(value) < 100.f, "Invalid boat parameter");
                Require((row >> std::ws).eof(), "Extra boat parameters");
            }
            else if (key == ";JETSKI")
            {
                Require(previous && previous->boat && !previous->boat->lean, "Unexpected JetSki profile");
                for (auto& value : previous->boat->lean.emplace())
                    Require((row >> value) && value >= 0.f && value < 10.f, "Invalid JetSki parameter");
                Require((row >> std::ws).eof(), "Extra JetSki parameters");
            }
            else if (key == ";GEARS")
            {
                Require(previous && previous->count <= 9, "Unexpected gear table");
                for (int i = 0; i < 9; ++i)
                {
                    auto& ratio = previous->ratios[previous->count++];
                    Require((row >> ratio) && std::abs(ratio) < 10, "Invalid gear speed");
                }
            }
            else if (key.find_first_of(";!$%^#") != 0)
            {
                previous = nullptr;
                Require(cars.emplace(key, line).second, "Duplicate handling name " + key);
            }
        }
        const bool vcs = game == eStory::VCS;
        Require(in.eof() && sources.size() == (vcs ? 111 : 81), "Incomplete Stories handling.cfg");
        std::map<int, tHandlingData> result;
        for (auto& [name, source] : sources)
        {
            Require(cars.contains(name) && source.count == (vcs ? 18 : 0) &&
                        (vcs ? source.id >= 170 && source.id <= 280 : source.id >= 0 && source.id < 81),
                    "Missing handling profile " + name);
            std::istringstream row(cars.at(name));
            std::string key;
            row >> key;
            Require(result.emplace(source.id, ReadCar(row, source)).second, "Duplicate handling ID");
        }
        if (!root.empty() && fs::is_regular_file(root / install::VehiclePhysics))
        {
            const auto stock = Load(root / ".install/handling.cfg", game);
            std::ifstream dynamics(root / install::VehiclePhysics);
            std::string line;
            Require(std::getline(dynamics, line) && line == (vcs ? "SLUS-21590 1" : "SLUS-21423 1"),
                    "Vehicle dynamics title mismatch");
            for (auto& [id, item] : result)
            {
                Require(bool(std::getline(dynamics, line)), "Incomplete vehicle dynamics");
                std::istringstream input(line);
                int key;
                Require((input >> key) && key == id, "Vehicle dynamics ID mismatch");
                ReadDynamics(input, item, stock.at(id), !vcs);
            }
            Require(!std::getline(dynamics, line), "Extra vehicle dynamics");
        }
        for (auto& [id, h] : result)
            if (h.useCompiledGears && (h.ratios[3 * h.gears + 1] != h.maxSpeed || h.ratios[0] != h.reverse))
                h.useCompiledGears = false;
        return result;
    }
} // namespace stories

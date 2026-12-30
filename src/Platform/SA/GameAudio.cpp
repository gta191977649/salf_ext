#include "Core/GameResources.h"
#include "Platform/SA/GameAudio.h"
#include "Platform/SA/VehicleAudio.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
#include "Installer/SoundBank.h"
#include "Installer/Installer.h"
#include "Streaming/ModelInfo.h"

namespace stories
{
    namespace
    {
        using namespace sa::addr;
        struct tSample
        {
            int index = -1, rate = 0;
        };
        // CAEStaticChannel retains the PCM address after SetAudioBuffer.
        // Keep the immutable US bank alive across restart and title switches.
        std::array<Bytes, 2> banks;

        // CAEStaticChannel accepts signed 16-bit loop points. Halve both the
        // sample rate and frame count for long loops, preserving onset and period.
        void FitChannelLoops(Bytes& bank, install::tSoundBank& header)
        {
            for (unsigned i = 0; i < header.count; ++i)
            {
                auto& e = header.entries[i];
                if (e.loop <= INT16_MAX || e.loop > 2 * INT16_MAX || e.loop % 2 || e.rate % 2)
                    continue;
                const auto end = i + 1 < header.count ? header.entries[i + 1].offset
                                                      : u32(bank.size() - sizeof(header));
                if ((end - e.offset) % 4)
                    continue;
                const unsigned frames = (end - e.offset) / 4;
                auto* pcm = bank.data() + sizeof(header) + e.offset;
                for (unsigned j = 0; j < frames; ++j)
                {
                    int16_t pair[2];
                    memcpy(pair, pcm + j * 4, 4);
                    const auto value = int16_t((int(pair[0]) + pair[1]) / 2);
                    memcpy(pcm + j * 2, &value, 2);
                }
                bank.erase(bank.begin() + sizeof(header) + e.offset + frames * 2,
                           bank.begin() + sizeof(header) + end);
                for (unsigned j = i + 1; j < header.count; ++j)
                    header.entries[j].offset -= frames * 2;
                e.loop /= 2;
                e.rate /= 2;
            }
            memcpy(bank.data(), &header, sizeof(header));
        }
        const Bytes* pcm = nullptr;
        bool liberty = false;
        install::tSoundBank sounds{};
        std::map<int, tVehicleAudio> vehicles;
        const CModelInfo* active = nullptr;
        // SA 1.0 US copies its 212 audio records before SALF's own vehicle callback.
        // Keep the extended entity ID intact and translate only this array index.
        std::array<uint16_t, CModelBindings::ReservedStart> audioBases{};

        extern "C" __attribute__((used)) int __cdecl StoriesVehicleAudioIndex(unsigned model)
        {
            if (model < audioBases.size() && audioBases[model])
                model = audioBases[model];
            return int(model) - 400;
        }

        __attribute__((naked)) void VehicleAudioLookup()
        {
            __asm__("pushl %edx\n"
                    "pushl %ecx\n"
                    "pushl %eax\n"
                    "call _StoriesVehicleAudioIndex\n"
                    "addl $4, %esp\n"
                    "popl %ecx\n"
                    "popl %edx\n"
                    "ret");
        }
        std::set<int> reported;
        bool trace = false;
        using SetAudioBuffer = bool(__thiscall*)(void*, const u8*, u32, int, int, int, int);
        SetAudioBuffer original = nullptr;

        template <class T> T Read(const u8* p, unsigned offset)
        {
            T value;
            memcpy(&value, p + offset, sizeof(T));
            return value;
        }

        // 0x4F0682 assigns a virtual sound to the physical channel before
        // AEAudioHardware::PlaySound requests its PCM at 0x4D8749.
        const u8* PlayingSound(void* channel, int id, int slot)
        {
            const auto manager = reinterpret_cast<const u8*>(0xB62CB0);
            const auto hardware = reinterpret_cast<const u8*>(0xB5F8B8);
            const auto count = Read<uint16_t>(manager, 0);
            const auto first = Read<uint16_t>(manager, 2);
            // m_PhysicallyPlayingSoundList follows the 300 virtual voices.
            // The priority list is sorted by loudness, independent of channel.
            const auto refs = Read<const int16_t*>(manager, 4 + 300 * 0x74);
            if (!refs || first + count > 65)
                return nullptr;
            for (unsigned i = 0; i < count; ++i)
            {
                if (Read<void*>(hardware, 0xE64 + 4 * (first + i)) != channel || unsigned(refs[i]) >= 300)
                    continue;
                auto sound = manager + 4 + 0x74 * refs[i];
                if (Read<int16_t>(sound, 0) == slot && Read<int16_t>(sound, 2) == id)
                    return sound;
            }
            return nullptr;
        }

        tSample WeaponSample(const u8* audio, int id)
        {
            // Shared SA shot layers are disambiguated by the firing ped's
            // active weapon (CAEPedWeaponAudioEntity::AddAudioEvent).
            const auto ped = Read<const u8*>(audio, 0xA4);
            if (!ped || uintptr_t(ped) + PedWeaponAudio != uintptr_t(audio) || !audio[0xA0] ||
                ped[PedActiveWeaponSlot] >= 13)
                return {};
            const auto type = Read<int>(ped, PedWeapons + ped[PedActiveWeaponSlot] * WeaponSize);
            if (Read<int>(ped, PedWeaponModel) < CModelBindings::ExtendedStart)
                return {}; // An unmodified SA weapon retains its original shot.
            // CPed::AddWeaponModel stores the actual model at 0x5E5F59.
            // VCS weapons 34 and 37 use SA's rifle action but their own
            // model (361) and M60 pair in the SLUS event switch.
            if (type == 31 && (id == 3 || id == 4) && Read<int>(ped, PedWeaponModel) == active->GetModelId(361))
                return {196 + (id == 4)};
            // SLUS-21590 event 0x37. Only substitute the matching main
            // samples. Preserve SA positional, tail and dry-fire layers.
            struct tShot
            {
                int weapon, left, right, sample;
            };
            static constexpr tShot shots[] = {{22, 6, 7, 91},    {24, 6, 7, 233},   {25, 21, 22, 263},
                                              {26, 21, 22, 263}, {27, 21, 22, 263}, {28, 0, 1, 285},
                                              {29, 17, 18, 213}, {30, 3, 4, 249},   {31, 3, 4, 249},
                                              {32, 0, 1, 273},   {33, 26, 27, 261}, {34, 26, 27, 261}};
            for (const auto& shot : shots)
                if (shot.weapon == type && (id == shot.left || id == shot.right))
                    return {shot.sample + (id == shot.right)};
            if (type == 23 && id == 24)
                return {273};
            return {};
        }

        // The weapon slot can change between a fire event and the next
        // audio service. Capture the main layers at RequestNewSound and
        // bind the sample to the virtual voice, including its stereo side.
        struct tShotVoice
        {
            const u8* entity;
            int id;
            float speed;
            tSample sample;
        };
        std::array<tShotVoice, 300> shots{};
        using RequestSound = u8*(__thiscall*)(void*, u8*);
        RequestSound request = nullptr;

        size_t VoiceIndex(const u8* voice)
        {
            const auto offset = uintptr_t(voice) - 0xB62CB4;
            return offset % 0x74 == 0 ? offset / 0x74 : shots.size();
        }

        u8* __fastcall RequestShot(void* manager, void*, u8* sound)
        {
            auto voice = request(manager, sound);
            if (!active || !host::selected || !host::booted || !voice)
                return voice;
            const auto index = VoiceIndex(voice);
            const auto owner = Read<const u8*>(voice, 4);
            const auto id = Read<int16_t>(voice, 2);
            if (index < shots.size() && owner && Read<int16_t>(voice, 0) == 5)
            {
                const auto sample = WeaponSample(owner, id);
                shots[index] = {owner, id, Read<float>(voice, 0x1C), sample};
                if (trace)
                    host::LogLine("SFX queued voice=%u layer=%d sample=%d speed=%g", unsigned(index), id,
                                  sample.index, double(shots[index].speed));
            }
            return voice;
        }

        tSample Replacement(void* channel, int id, int slot)
        {
            auto voice = PlayingSound(channel, id, slot);
            auto audio = voice ? Read<const u8*>(voice, 4) : nullptr;
            if (!audio)
                return {};
            if (const int sample = CVehicleAudio::Sample(voice); sample >= 0)
                return {sample};
            if (slot == 5)
            {
                if (liberty)
                    return {};
                auto i = VoiceIndex(voice);
                if (i < shots.size())
                {
                    const auto& shot = shots[i];
                    if (shot.entity == audio && shot.id == id && shot.speed == Read<float>(voice, 0x1C))
                        return shot.sample;
                }
                return {};
            }
            const auto car = Read<const u8*>(audio, 4);
            if (!car || uintptr_t(car) + 0x138 != uintptr_t(audio))
                return {};
            const auto model = Read<uint16_t>(car, EntityModelOffset);
            auto binding = active->m_VehicleSources.find(model);
            if (binding == active->m_VehicleSources.end())
                return {};
            int source = binding->second;
            if (source < 0)
            {
                // Multiple PS2 vehicles can share a native chassis. Only the
                // live generation can identify the sound profile in this case.
                const auto handle = reinterpret_cast<int(__cdecl*)(const void*)>(GetVehicleRef)(car);
                source = active->VehicleSource(handle, model);
            }
            auto found = vehicles.find(source);
            if (found == vehicles.end())
                return {};
            const auto& v = found->second;
            if (slot == 19)
            {
                // SA VEHICLE_GEN selects a donor door. Use only the event direction.
                const bool opening = id >= 39 && id <= 43;
                if (v.door >= 0 && (opening || (id >= 32 && id <= 36)))
                {
                    // Old, new, truck and pneumatic bus doors. The compact LCS
                    // table omits SDT record 22. Bus doors use air on both edges.
                    constexpr int close[2][4] = {{218, 216, 278, 0}, {229, 226, 297, 0}};
                    const int index = close[liberty][v.door] + int(opening && v.door != 3);
                    host::LogLine("SFX door title=%s source=%d event=%s kind=%d sample=%d",
                                  liberty ? "LCS" : "VCS", source, opening ? "open" : "close", v.door, index);
                    return {index};
                }
                if (id == 0 || id == 1 || id == 24 || id == 25)
                    return {liberty ? 279 : 260};
                if (id >= 6 && id <= 9)
                    return {liberty ? 195 : 175};
                if (Read<int>(car, VehicleSubType) == 4)
                {
                    if (id == 16 || id == 17)
                        return {liberty ? v.rev : 253 + id - 16};
                    if (id == 14 || id == 10 || id == 11 || id == 26)
                        return {liberty ? 207 : 185};
                    if (id == 29)
                        return {liberty ? 211 : 189};
                }
            }
            if (Read<const u8*>(audio, 0x178) == voice)
                return {v.horn, v.hornRate};
            if (Read<const u8*>(audio, 0x17C) == voice)
                return {v.siren, v.sirenRate};
            const auto type = Read<int>(car, VehicleType);
            auto engineVoice = [&](unsigned state) { return Read<const u8*>(audio, 0xE8 + 8 * state) == voice; };
            // LCS bank zero omits headerless SDT entry 22 in the compact PCM bank.
            if (type == 5)
            {
                if (engineVoice(6))
                    return {liberty ? 18 : 20};
                if (engineVoice(1))
                    return {liberty ? 172 : 152};
                if (engineVoice(2) || engineVoice(3))
                    return {liberty ? 17 : 19};
                return {};
            }
            if (type == 6 && liberty && (engineVoice(1) || engineVoice(3)))
                return {296}; // trainloop
            if (v.bank == 17 && v.count >= 2)
            {
                if (engineVoice(2))
                    return {v.first};
                if (engineVoice(1) || engineVoice(3) || engineVoice(4))
                    return {v.first + 1};
            }
            const int subtype = Read<int>(car, VehicleSubType);
            if (subtype == 3)
            {
                if (v.bank == 18 && v.count && (engineVoice(1) || engineVoice(2) || engineVoice(3)))
                    return {v.first};
                if (slot == 19 && id == 3)
                    return {liberty ? 35 : 38};
                // PlayAircraftSound uses front/rear/near states 2/4/3. The
                // player bank issues them as sound IDs 0/1/3 respectively.
                if (v.bank == 30 && v.count == 4 && slot == 40 && unsigned(id) < 4)
                    return {v.first + id};
                if (engineVoice(4) || (slot == 19 && (id == 18 || id == 23)))
                    return {liberty ? 38 : 41};
                if (engineVoice(2) || (slot == 19 && id == 5))
                    return {liberty ? 36 : 39};
                if (engineVoice(3))
                    return {liberty ? 37 : 40};
                if (engineVoice(1))
                    return {liberty ? 35 : 38};
                return {};
            }
            if (subtype == 4)
            {
                if (engineVoice(6))
                    return {liberty ? 18 : 20};
                if (v.bank == 35 && v.count == 5 && slot == 40 && unsigned(id) < 5)
                    return {v.first + id};
                if (engineVoice(1) || engineVoice(7))
                    return {liberty ? 207 : 184};
                if (engineVoice(2) || engineVoice(3) || engineVoice(4) || engineVoice(5))
                    return {liberty ? 207 : 185};
                return {};
            }
            if ((type != 0 && type != 2 && type != 9) || !v.idle)
                return {};
            // CAEVehicleAudioEntity::m_EngineSounds[].Sound. The physical
            // slot alone cannot identify a vehicle sharing a donor bank.
            if (Read<const u8*>(audio, 0xE8 + 8) == voice)
                return {v.rev};
            if (Read<const u8*>(audio, 0xE8 + 16) == voice)
                return {v.idle};
            if (slot == 40 && id >= 0 && id < 3 && id < v.count)
                for (unsigned state : {3, 4, 5})
                    if (Read<const u8*>(audio, 0xE8 + 8 * state) == voice)
                        return {v.first + id};
            return {};
        }

        bool __fastcall SetBuffer(void* channel, void*, const u8* bytes, u32 size, int id, int slot, int loop,
                                  int rate)
        {
            if (!active || !pcm || !(liberty ? host::lcsSelected : host::selected) || !host::booted)
                return original(channel, bytes, size, id, slot, loop, rate);
            auto sample = Replacement(channel, int16_t(id), int16_t(slot));
            if (unsigned(sample.index) >= sounds.count)
            {
                if (trace && int16_t(slot) == 5 && reported.insert(-1 - int16_t(id)).second)
                    host::LogLine("SFX SA weapon layer=%d", int16_t(id));
                return original(channel, bytes, size, id, slot, loop, rate);
            }
            const auto& entry = sounds.entries[sample.index];
            // The bank stores int32 loop points. SA narrows to int16 only at
            // submission. An unused long RC loop must not reject the whole bank.
            if (entry.loop > INT16_MAX)
            {
                if (reported.insert(sample.index).second)
                    host::LogLine("SFX loop exceeds channel range sample=%d loop=%d", sample.index, entry.loop);
                return original(channel, bytes, size, id, slot, loop, rate);
            }
            const auto end = unsigned(sample.index + 1) < sounds.count ? sounds.entries[sample.index + 1].offset
                                                                       : u32(pcm->size() - sizeof(sounds));
            const auto frequency = sample.rate ? sample.rate : entry.rate;
            const bool ok = original(channel, pcm->data() + sizeof(sounds) + entry.offset, end - entry.offset, id,
                                     slot, entry.loop, frequency);
            if (!ok || reported.insert(sample.index).second)
                host::LogLine("SFX PS2 slot=%d sound=%d sample=%d rate=%d bytes=%u loop=%d ok=%d title=%s",
                              int16_t(slot), int16_t(id), sample.index, frequency, end - entry.offset, entry.loop,
                              int(ok), liberty ? "LCS" : "VCS");
            return ok || original(channel, bytes, size, id, slot, loop, rate);
        }
    } // namespace

    void CGameAudio::Install()
    {
        Require(host::Matches(VehicleAudioIndex, "\x2d\x90\x01\x00\x00"), "Unsupported SA vehicle audio index");
        host::Branch(VehicleAudioIndex, uintptr_t(&VehicleAudioLookup), 0xE8);
        // Left/right frontend and positional layers in PlayGunSounds.
        static constexpr uintptr_t sites[] = {0x5040FE, 0x504175, 0x50420D, 0x5042A5};
        for (auto site : sites)
            request = reinterpret_cast<RequestSound>(host::OriginalCall(site, 0x4EFB10));
        for (auto site : sites)
            host::Branch(site, uintptr_t(&RequestShot), 0xE8);
        original = reinterpret_cast<SetAudioBuffer>(host::OriginalCall(0x4D8749, 0x4F0C40));
        host::Branch(0x4D8749, uintptr_t(&SetBuffer), 0xE8);
        CVehicleAudio::Install();
    }
    void CGameAudio::Open(const CModelInfo& models, std::ostream& log)
    {
        CVehicleAudio::Close();
        liberty = models.m_Elements.Game() == eStory::LCS;
        active = nullptr;
        pcm = nullptr;
        audioBases.fill(0);
        vehicles.clear();
        shots.fill({});
        reported.clear();
        const auto& manifest = CGameResources::Active().m_Manifest;
        const auto root = manifest.m_Root;
        if (liberty)
        {
            const auto& vehicles = CGameResources::Active().m_Bindings.m_LibertyVehicles;
            for (const auto& [source, binding] : vehicles)
            {
                const auto [slot, donor] = binding;
                Require(models.GetModelId(source) == slot && size_t(slot) < audioBases.size(),
                        "Invalid LCS vehicle audio slot");
                audioBases[slot] = uint16_t(donor);
            }
            log << "LCS vehicle audio bases=" << vehicles.size() << "\n";
            if (!fs::is_regular_file(root / install::LibertyEngines) ||
                !fs::is_regular_file(root / install::VehicleAudio))
            {
                log << "LCS vehicle bank unavailable, retaining SA audio\n";
                return;
            }
        }
        auto& storage = banks[liberty ? 1 : 0];
        if (storage.empty())
        {
            auto bank = install::SmallFile(liberty ? root / install::LibertyEngines : ResourcePath("EFFECTS"));
            Require(bank.size() > sizeof(sounds), "missing Stories gameplay audio");
            memcpy(&sounds, bank.data(), sizeof(sounds));
            Require(sounds.count >= 292 && sounds.count <= std::size(sounds.entries) && !sounds.entries[0].offset,
                    "invalid SFX count");
            for (unsigned i = 0; i < sounds.count; ++i)
            {
                const auto& e = sounds.entries[i];
                const auto end =
                    i + 1 < sounds.count ? sounds.entries[i + 1].offset : u32(bank.size() - sizeof(sounds));
                Require(e.offset < end && !(end % 2) && end <= bank.size() - sizeof(sounds) && e.rate &&
                            e.loop >= -1 &&
                            (e.loop < 0 || unsigned(e.loop) < (end - e.offset) / 2),
                        "invalid SFX sample");
            }
            FitChannelLoops(bank, sounds);
            storage = std::move(bank);
        }
        pcm = &storage;
        memcpy(&sounds, storage.data(), sizeof(sounds));
        if (const auto bases = manifest.Find("VEHICLE_BASES"); !liberty && bases)
        {
            std::ifstream file(bases->absolute);
            int source, native;
            std::string kind;
            unsigned count = 0;
            while (file >> source >> native >> kind)
            {
                if (kind != "vehicle")
                    continue;
                const auto slot = models.GetModelId(source);
                Require(slot >= CModelBindings::ExtendedStart && size_t(slot) < audioBases.size() &&
                            !audioBases[slot] && native >= 400 && native <= 611, "Invalid vehicle audio base");
                const auto chassis = eChassis(models.m_Vehicles.at(slot).chassis);
                audioBases[slot] = uint16_t(chassis == eChassis::JetSki ? 473 : native);
                ++count;
            }
            Require(file.eof() && count == models.m_Vehicles.size(), "Incomplete SA vehicle audio bases");
        }
        std::ifstream input(liberty ? root / install::VehicleAudio : ResourcePath("VEHICLE_AUDIO"));
        std::ifstream doors(root / install::DoorProfiles);
        const bool hasDoors = doors.is_open();
        unsigned mapped = 0;
        for (int i = liberty ? 130 : 170; i <= (liberty ? 216 : 280); ++i)
        {
            tVehicleAudio v{};
            int id;
            Require((input >> id >> v.rev >> v.idle >> v.bank >> v.first >> v.count >> v.horn >> v.hornRate >>
                     v.siren >> v.sirenRate) &&
                        id == i && unsigned(v.rev) < (liberty ? sounds.count : 292u) &&
                        unsigned(v.idle) < 292 && unsigned(v.horn) < 292 &&
                        unsigned(v.siren) < 292 && v.hornRate > 0 && v.hornRate <= 65535 && v.sirenRate > 0 &&
                        v.sirenRate <= 65535 && ((liberty && v.first == 0 && v.count == 0) ||
                        (v.first >= 292 && v.count > 0 && unsigned(v.first) < sounds.count &&
                         unsigned(v.count) <= sounds.count - unsigned(v.first))),
                    "invalid vehicle audio mapping");
            if (hasDoors)
            {
                int key;
                Require((doors >> key >> v.door) && id == key && unsigned(v.door) < 4,
                        "Invalid Stories vehicle door profile");
            }
            const int slot = models.GetModelId(id);
            Require(vehicles.emplace(id, v).second, "Duplicate vehicle audio source");
            if (slot < 400)
            {
                Require(liberty, "Missing VCS vehicle sound slot");
                continue;
            }
            Require(models.m_VehicleSources.contains(slot), "Unknown vehicle sound slot");
            mapped += v.count > 0;
        }
        Require(!hasDoors || (doors >> std::ws).eof(), "Extra vehicle door profiles");
        std::ifstream tuning(root / install::VehicleAudioTuning);
        CVehicleAudio::Open(models, vehicles, sounds, unsigned(storage.size() - sizeof(sounds)), tuning, log);
        log << "Vehicle door profiles=" << (hasDoors ? vehicles.size() : 0) << "\n";
        if (liberty)
        {
            trace = false;
            active = &models;
            log << "LCS SFX PS2 samples=" << sounds.count << " vehicles=" << vehicles.size()
                << " nearBanks=" << mapped << "\n";
            return;
        }
        // PlayGunSounds returns after requesting a cold bank (0x503D48).
        // Queue SA's shared weapon layers before the first shot.
        auto hardware = reinterpret_cast<u8*>(0xB5F8B8);
        using Loaded = bool(__thiscall*)(void*, int, int);
        using Load = void(__thiscall*)(void*, int, int);
        if (Read<void*>(hardware, 0xD98) && !reinterpret_cast<Loaded>(0x4D88C0)(hardware, 143, 5))
            reinterpret_cast<Load>(0x4D88A0)(hardware, 143, 5);
        trace = CFileMgr::HasArgument(" -stories-smoke");
        active = &models;
        log << "SFX PS2 samples=" << sounds.count << " vehicles=" << vehicles.size() << "\n";
    }
    void CGameAudio::Close(const CModelInfo& models)
    {
        if (active == &models)
        {
            CVehicleAudio::Close();
            audioBases.fill(0);
            active = nullptr;
            pcm = nullptr;
            vehicles.clear();
        }
    }
} // namespace stories

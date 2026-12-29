#include "Platform/SA/GameAudio.h"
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
        struct tVehicleAudio
        {
            int rev, idle, bank, first, count, horn, hornRate, siren, sirenRate;
        };
        struct tSample
        {
            int index = -1, rate = 0;
        };
        // CAEStaticChannel retains the PCM address after SetAudioBuffer.
        // Keep the immutable US bank alive across restart and title switches.
        Bytes pcm;
        install::tSoundBank sounds{};
        std::map<int, tVehicleAudio> vehicles;
        const CModelInfo* active = nullptr;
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
            // CPed::AddWeaponModel stores the actual model at 0x5E5F59.
            // VCS weapons 34 and 37 use SA's rifle action but their own
            // model (361) and M60 pair in the SLUS event switch.
            if (type == 31 && (id == 3 || id == 4) && Read<int>(ped, 0x740) == active->GetModelId(361))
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
            if (slot == 5)
            {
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
            auto found = vehicles.find(Read<uint16_t>(car, EntityModelOffset));
            if (found == vehicles.end())
                return {};
            const auto& v = found->second;
            if (Read<const u8*>(audio, 0x178) == voice)
                return {v.horn, v.hornRate};
            if (Read<const u8*>(audio, 0x17C) == voice)
                return {v.siren, v.sirenRate};
            const auto type = Read<int>(car, VehicleType);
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
            if (!active || !host::selected || !host::booted)
                return original(channel, bytes, size, id, slot, loop, rate);
            auto sample = Replacement(channel, int16_t(id), int16_t(slot));
            if (unsigned(sample.index) >= sounds.count)
            {
                if (trace && int16_t(slot) == 5 && reported.insert(-1 - int16_t(id)).second)
                    host::LogLine("SFX SA weapon layer=%d", int16_t(id));
                return original(channel, bytes, size, id, slot, loop, rate);
            }
            const auto& entry = sounds.entries[sample.index];
            const auto end = unsigned(sample.index + 1) < sounds.count ? sounds.entries[sample.index + 1].offset
                                                                       : u32(pcm.size() - sizeof(sounds));
            const auto frequency = sample.rate ? sample.rate : entry.rate;
            const bool ok = original(channel, pcm.data() + sizeof(sounds) + entry.offset, end - entry.offset, id,
                                     slot, entry.loop, frequency);
            if (!ok || reported.insert(sample.index).second)
                host::LogLine("SFX PS2 slot=%d sound=%d sample=%d rate=%d bytes=%u loop=%d ok=%d", int16_t(slot),
                              int16_t(id), sample.index, frequency, end - entry.offset, entry.loop, int(ok));
            return ok || original(channel, bytes, size, id, slot, loop, rate);
        }
    } // namespace

    void CGameAudio::Install()
    {
        // Left/right frontend and positional layers in PlayGunSounds.
        static constexpr uintptr_t sites[] = {0x5040FE, 0x504175, 0x50420D, 0x5042A5};
        for (auto site : sites)
            request = reinterpret_cast<RequestSound>(host::OriginalCall(site, 0x4EFB10));
        for (auto site : sites)
            host::Branch(site, uintptr_t(&RequestShot), 0xE8);
        original = reinterpret_cast<SetAudioBuffer>(host::OriginalCall(0x4D8749, 0x4F0C40));
        host::Branch(0x4D8749, uintptr_t(&SetBuffer), 0xE8);
    }
    void CGameAudio::Open(const CModelInfo& models, std::ostream& log)
    {
        const auto root = fs::path(rootDir);
        if (pcm.empty())
        {
            auto bank = install::SmallFile(root / install::EffectsBank);
            Require(bank.size() > sizeof(sounds), "missing VCS gameplay audio");
            memcpy(&sounds, bank.data(), sizeof(sounds));
            Require(sounds.count >= 292 && sounds.count <= std::size(sounds.entries) && !sounds.entries[0].offset,
                    "invalid SFX count");
            for (unsigned i = 0; i < sounds.count; ++i)
            {
                const auto& e = sounds.entries[i];
                const auto end =
                    i + 1 < sounds.count ? sounds.entries[i + 1].offset : u32(bank.size() - sizeof(sounds));
                Require(e.offset < end && !(end % 2) && end <= bank.size() - sizeof(sounds) && e.rate &&
                            e.loop >= -1 && e.loop <= 32767 &&
                            (e.loop < 0 || unsigned(e.loop) < (end - e.offset) / 2),
                        "invalid SFX sample");
            }
            pcm = std::move(bank);
        }
        std::ifstream input(root / install::VehicleAudio);
        vehicles.clear();
        for (int i = 170; i <= 280; ++i)
        {
            tVehicleAudio v{};
            int id;
            Require((input >> id >> v.rev >> v.idle >> v.bank >> v.first >> v.count >> v.horn >> v.hornRate >>
                     v.siren >> v.sirenRate) &&
                        id == i && unsigned(v.rev) < 292 && unsigned(v.idle) < 292 && unsigned(v.horn) < 292 &&
                        unsigned(v.siren) < 292 && v.hornRate > 0 && v.hornRate <= 65535 && v.sirenRate > 0 &&
                        v.sirenRate <= 65535 && v.first >= 292 && v.count > 0 &&
                        unsigned(v.first) < sounds.count &&
                        unsigned(v.count) <= sounds.count - unsigned(v.first) && models.GetModelId(id) >= 400 &&
                        vehicles.emplace(models.GetModelId(id), v).second,
                    "invalid vehicle audio mapping");
        }
        // PlayGunSounds returns after requesting a cold bank (0x503D48).
        // Queue SA's shared weapon layers before the first shot.
        auto hardware = reinterpret_cast<u8*>(0xB5F8B8);
        using Loaded = bool(__thiscall*)(void*, int, int);
        using Load = void(__thiscall*)(void*, int, int);
        if (Read<void*>(hardware, 0xD98) && !reinterpret_cast<Loaded>(0x4D88C0)(hardware, 143, 5))
            reinterpret_cast<Load>(0x4D88A0)(hardware, 143, 5);
        trace = CFileMgr::HasArgument(" -stories-smoke");
        shots.fill({});
        reported.clear();
        active = &models;
        log << "SFX PS2 samples=" << sounds.count << " vehicles=" << vehicles.size() << "\n";
    }
    void CGameAudio::Close(const CModelInfo& models)
    {
        if (active == &models)
            active = nullptr;
    }
} // namespace stories

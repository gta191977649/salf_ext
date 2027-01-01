#include "Core/GameResources.h"
#include "Core/Vector.h"
#include "Audio/SoundEffects.h"
#include "Platform/SA/GameAudio.h"
#include "Platform/SA/VehicleAudio.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
#include "Installer/SoundBank.h"
#include "Installer/Installer.h"
#include "Installer/PackageLocator.h"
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
        std::array<Bytes, 2> banks, surfaceBanks;
        install::tSoundBank surfaces{};
        tCollisionSounds collision{};
        install::tWeaponReports reports{};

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
        // Both banks outlive physical channels during a title transition.
        install::tPlayerVoices playerVoices[2];
        const Bytes* pcm = nullptr;
        const CModelInfo* audioOwner = nullptr;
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
        using Service = void(__thiscall*)(void*);
        Service selectAmbience = nullptr, ambientGunfire = nullptr;
        using WeatherCheck = int16_t(__thiscall*)(void*, int16_t, void*);
        WeatherCheck weatherCheck = nullptr;

        int16_t __fastcall CheckWeatherLoop(void* manager, void*, int16_t event, void* entity)
        {
            // CAEWeatherAudioEntity starts a second SA city bed and two
            // wind loops independently of the ambient track manager.
            if (host::selected || host::lcsSelected)
                return 1;
            return weatherCheck(manager, event, entity);
        }

        void __fastcall UpdateAmbience(void* manager, void*)
        {
            if (!host::selected && !host::lcsSelected)
                return selectAmbience(manager);
            // Keep Service running so pending stops drain on a title switch.
            const int status = static_cast<const int*>(manager)[2];
            if (unsigned(status) < 4)
                reinterpret_cast<Service>(0x4D6D60)(manager);
        }

        void __fastcall AmbientGunfire(void* entity, void*)
        {
            if (!host::selected && !host::lcsSelected)
                ambientGunfire(entity);
        }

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

        constexpr int SkipShotLayer = -2;

        tSample WeaponSample(const u8* audio, int id, u8* sound)
        {
            // Shared SA shot layers are disambiguated by the firing ped's
            // active weapon (CAEPedWeaponAudioEntity::AddAudioEvent).
            const auto ped = Read<const u8*>(audio, 0xA4);
            if (!ped || uintptr_t(ped) + PedWeaponAudio != uintptr_t(audio) || !audio[0xA0] ||
                ped[PedActiveWeaponSlot] >= 13)
                return {};
            const auto type = Read<int>(ped, PedWeapons + ped[PedActiveWeaponSlot] * WeaponSize);
            if (type < 22 || type > 34)
                return {};
            const auto actor = reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference)(ped);
            const auto binding = active->m_Elements.Source({eElement::Weapon, actor, ped[PedActiveWeaponSlot]}, type);
            const int model = Read<int>(ped, PedWeaponModel);
            if (!binding && model < CModelBindings::ExtendedStart)
                return {};
            // Prefer the live element, including a holstered drive-by. The
            // model disambiguates M60 and M4 on an unbound pickup.
            int source = binding ? *binding : active->WeaponSource(actor, type, ped[PedActiveWeaponSlot]);
            if (source < 0 && type == 31)
                source = model == active->WeaponVisual(liberty ? 32 : 34) ? (liberty ? 32 : 34) : (liberty ? 26 : 28);
            const unsigned row = unsigned(source - (liberty ? 16 : 18));
            if (row >= reports.size() || !reports[row].rate)
                return {};
            // US SA PlayGunSounds supplies the layer roles. Source IDs and
            // pitches come from the title's PS2 weapon dispatch.
            const auto& report = reports[row];
            switch (id)
            {
            case 2:
                if (row == 6)
                    return {report.left + 2}; // TEC tail
                return row == 7 ? tSample{report.left - 1} : tSample{SkipShotLayer};
            case 5:
                return row == 10 || row == 11 ? tSample{report.left + 2} : tSample{SkipShotLayer};
            case 23:
                return row == 4 || (!liberty && (row == 3 || row == 5)) ? tSample{report.left + 2}
                                                                         : tSample{SkipShotLayer};
            case 8: case 29: case 30: case 33: case 52: case 53:
            case 73: case 74: case 76: case 77:
                // Do not mix SA trigger, bass and unmatched echo over a full
                // PS2 attack. Standalone dry fire has a separate call site.
                return {SkipShotLayer};
            }
            const bool right = id == 1 || id == 4 || id == 7 || id == 18 || id == 22 || id == 25 || id == 27;
            const int index = report.left + int(right);
            if (unsigned(index) >= sounds.count)
                return {};
            // All stereo and positional layers in this dispatch share one
            // offset. Leave the game's random stream untouched.
            const u32 seed = (*reinterpret_cast<const u32*>(TimeInMilliseconds) + u32(actor)) * 2654435761u;
            const int shift = int((seed >> 8) % (2u * report.spread + 1)) - report.spread;
            const float speed = float(report.rate + shift) / sounds.entries[index].rate;
            memcpy(sound + 0x1c, &speed, sizeof(speed));
            return {index};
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
        using PositionSound = void(__thiscall*)(u8*, CVector);
        PositionSound positionSound = nullptr;

        // SA US 0x506EB0 passes damage intensity divided by contact mass
        // and often passes 1 for relative speed. Stories uses the impulse
        // and the larger of squared linear and angular speed differences.
        struct tContact
        {
            float impulse, speedSquared;
            unsigned surface, vehicleSurface;
            int carFamily, carVolume;
        };
        const tContact* contact = nullptr;

        float Squared(CVector v)
        {
            return v.x * v.x + v.y * v.y + v.z * v.z;
        }

        float ContactMass(const u8* body, CVector point, const CVector* normal)
        {
            const float mass = Read<float>(body, PhysicalMass), turn = Read<float>(body, PhysicalTurnMass);
            const auto matrix = Read<const u8*>(body, PlaceableMatrix);
            if (!matrix || !normal || turn <= 0.f || mass <= 0.f)
                return mass;
            const auto centre = Read<CVector>(body, 0xA4);
            const auto arm = point - Read<CVector>(matrix, MatrixPosition) - Read<CVector>(matrix, 0) * centre.x -
                             Read<CVector>(matrix, 16) * centre.y - Read<CVector>(matrix, MatrixUp) * centre.z;
            const auto n = *normal;
            const CVector torque{arm.y * n.z - arm.z * n.y, arm.z * n.x - arm.x * n.z, arm.x * n.y - arm.y * n.x};
            return 1.f / (Squared(torque) / turn + 1.f / mass);
        }

        void __fastcall ReportContact(void* entity, void*, const u8* a, const u8* b, u8 sa, u8 sb,
                                      const CVector& point, const CVector* normal, float force, float velocity,
                                      bool once, bool loop)
        {
            using Report = void(__thiscall*)(void*, const u8*, const u8*, u8, u8, const CVector&, const CVector*,
                                             float, float, bool, bool);
            const auto type = [](const u8* p) { return p ? p[EntityTypeOffset] & 7 : 0; };
            const auto physical = [&](const u8* p) { return type(p) >= 2 && type(p) <= 4; };
            const auto previous = contact;
            contact = nullptr;
            tContact current{};
            if (active && host::booted && (liberty ? host::lcsSelected : host::selected) && surfaces.count &&
                (type(a) == 2 || type(b) == 2))
            {
                const auto difference = [&](unsigned offset)
                {
                    const auto speed = [&](const u8* p) { return physical(p) ? Read<CVector>(p, offset) : CVector{}; };
                    return Squared(speed(a) - speed(b));
                };
                current.speedSquared = std::max(difference(MoveSpeedOffset), difference(TurnSpeedOffset));
                current.surface = type(a) == 2 ? sb : sa;
                current.vehicleSurface = type(a) == 2 ? sa : sb;
                current.impulse = force * ContactMass(physical(a) ? a : b, point, normal);
                current.carFamily = CSoundEffects::VehicleImpact(current.impulse, current.surface == 62, current.carVolume);
                contact = &current;
                // A grazing contact can have no audible impact to put in
                // the host's collision list. Start its loop independently.
                if (!once && !current.carVolume && current.speedSquared > 0.0016f && current.surface != 62)
                    loop = true;
            }
            reinterpret_cast<Report>(0x4DBA10)(entity, a, b, sa, sb, point, normal, force, velocity, once, loop);
            contact = previous;
        }

        float CollisionVolume(int volume)
        {
            // Keep SA's AE_GENERAL_COLLISION mix bus and scale the linear PS2 levels relative to a full impact.
            return (*reinterpret_cast<const int8_t**>(0xBD00F8))[116] + 20.f * std::log10(volume / 40.f);
        }

        bool SetScrape(u8* sound, bool starting)
        {
            const auto scrape = CSoundEffects::Scrape(liberty, contact->surface, contact->speedSquared, starting);
            if (!scrape.volume || (!starting && Read<int16_t>(sound, 2) != scrape.sound))
                return false;
            const int index = CSoundEffects::Resolve(liberty, 2, scrape.sound, collision);
            if (unsigned(index) >= sounds.count)
                return false;
            const float speed = float(scrape.frequency) / sounds.entries[index].rate;
            const float volume = CollisionVolume(scrape.volume);
            const int16_t id = int16_t(scrape.sound);
            memcpy(sound + 2, &id, sizeof(id));
            memcpy(sound + 0x14, &volume, sizeof(volume));
            memcpy(sound + 0x1C, &speed, sizeof(speed));
            if (trace && reported.insert(300000 + 10 * id + starting + 2 * (contact->speedSquared >= .09f)).second)
                host::LogLine("SFX scrape title=%s start=%d surface=%u sample=%d hz=%d volume=%d",
                              liberty ? "LCS" : "VCS", starting, contact->surface, index, scrape.frequency, scrape.volume);
            return true;
        }

        void __fastcall PositionScrape(u8* sound, void*, CVector point)
        {
            positionSound(sound, point);
            // StopSound preserves the completion callback which releases
            // the pair before a new material starts on the next report.
            if (contact && !SetScrape(sound, false))
            {
                if (trace && reported.insert(303000 + Read<int16_t>(sound, 2)).second)
                    host::LogLine("SFX scrape stop title=%s sound=%d speed2=%g", liberty ? "LCS" : "VCS",
                                  Read<int16_t>(sound, 2), contact->speedSquared);
                reinterpret_cast<Service>(0x4EF1C0)(sound);
            }
        }

        u8* __fastcall RequestContact(void* manager, void*, u8* sound)
        {
            if (!contact || Read<int16_t>(sound, 0) != 2)
                return request(manager, sound);
            int16_t id = Read<int16_t>(sound, 2);
            if (id >= 4)
            {
                // SA's percentage start skips the transient in Stories PCM.
                // Choose the car family before the virtual clock is assigned.
                // SA can substitute rubber for the underside of a car on
                // a building. Keep genuine wheelbase and tyre hits distinct.
                const bool underside = id == 60 && contact->vehicleSurface == 63 &&
                                       contact->surface != 60 && contact->surface != 67;
                int volume = -1;
                if ((id >= 20 && id <= 28) || underside)
                {
                    const int family = contact->carFamily;
                    volume = contact->carVolume;
                    id = int16_t(family + (id - 20) % (family == 20 ? 5 : 4));
                    memcpy(sound + 2, &id, sizeof(id));
                }
                else if (id == 34)
                    volume = int(40.f * std::clamp((contact->impulse - 10.f) / 50.f, 0.f, 1.f));
                if (volume)
                {
                    if (volume > 0)
                    {
                        const float level = CollisionVolume(volume);
                        memcpy(sound + 0x14, &level, sizeof(level));
                    }
                    const float variance = 1.f / 16.f;
                    memcpy(sound + 0x20, &variance, sizeof(variance));
                    sound[0x56] &= ~0x20;
                    sound[0x5C] = sound[0x5D] = 0;
                    if (trace && volume > 0 && reported.insert(301000 + id).second)
                        host::LogLine("SFX impact title=%s impulse=%.2f sound=%d volume=%d",
                                      liberty ? "LCS" : "VCS", contact->impulse, id, volume);
                    return request(manager, sound);
                }
            }
            else if (SetScrape(sound, true))
                return request(manager, sound);
            reinterpret_cast<Service>(0x4EF1A0)(sound);
            return nullptr;
        }

        size_t VoiceIndex(const u8* voice)
        {
            const auto offset = uintptr_t(voice) - 0xB62CB4;
            return offset % 0x74 == 0 ? offset / 0x74 : shots.size();
        }

        u8* __fastcall RequestShot(void* manager, void*, u8* sound)
        {
            if (!active || !(liberty ? host::lcsSelected : host::selected) || !host::booted ||
                Read<int16_t>(sound, 0) != 5)
                return request(manager, sound);
            const auto owner = Read<const u8*>(sound, 4);
            const auto id = Read<int16_t>(sound, 2);
            const auto sample = owner ? WeaponSample(owner, id, sound) : tSample{};
            if (sample.index == SkipShotLayer)
            {
                // Match RequestNewSound's cleanup of the stack CAESound.
                reinterpret_cast<void(__thiscall*)(u8*)>(0x4EF1A0)(sound);
                return nullptr;
            }
            auto voice = request(manager, sound);
            const auto index = VoiceIndex(voice);
            if (index < shots.size())
            {
                shots[index] = {owner, id, Read<float>(voice, 0x1C), sample};
                if (trace)
                    host::LogLine("SFX queued voice=%u layer=%d sample=%d speed=%g", unsigned(index), id,
                                  sample.index, double(shots[index].speed));
            }
            return voice;
        }

        int FeetBank()
        {
            // The player bank is streamed into slot 30 on a surface change.
            auto hardware = reinterpret_cast<u8*>(0xB5F8B8);
            using Loaded = bool(__thiscall*)(void*, int, int);
            for (int bank = 1; bank <= 6; ++bank)
                if (reinterpret_cast<Loaded>(0x4D88C0)(hardware, bank, 30))
                    return bank;
            return 0;
        }

        tSample SharedEffect(const u8* voice, int id, int slot)
        {
            if (slot == 5 && voice)
            {
                const auto i = VoiceIndex(voice);
                if (i < shots.size())
                {
                    const auto& shot = shots[i];
                    if (shot.sample.index >= 0 && shot.entity == Read<const u8*>(voice, 4) &&
                        shot.id == id && shot.speed == Read<float>(voice, 0x1C))
                        return shot.sample;
                }
            }
            // The same variant must be used for the virtual clock and physical buffer.
            const auto seed = slot == 2 && voice ? unsigned(VoiceIndex(voice)) : 0u;
            const auto index = CSoundEffects::Resolve(liberty, slot, id, collision, slot == 30 ? FeetBank() : 0, seed);
            if (index >= CSoundEffects::SurfaceBase && !surfaces.count)
            {
                if (slot == 30)
                    return {(liberty ? 177 : 157) + id % 5};
                if (slot == 32)
                    return {liberty ? 286 : 267};
                return {};
            }
            return {index};
        }

        tSample VehicleEffect(const u8* voice, int id, int slot)
        {
            if (!voice || slot < 7 || (slot > 19 && slot != 40))
                return {};
            // Engine carriers use the same ID as one of the bike skid loops.
            if (const int sample = CVehicleAudio::Sample(voice); sample >= 0)
                return {sample};
            const auto audio = Read<const u8*>(voice, 4);
            if (!audio)
                return {};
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

        install::ePlayerVoice PlayerVoice(int context)
        {
            using enum install::ePlayerVoice;
            // US CAEPedSpeechAudioEntity global contexts, before voice-specific remapping.
            if (context == 15)
                return Busted;
            if (context == 38 || context == 44)
                return Chased;
            if (context == 29 || context == 34 || context == 36 || (context >= 66 && context <= 68))
                return Crash;
            if (context == 89)
                return Fight;
            if (context >= 118 && context <= 120)
                return Jacked;
            if (context >= 121 && context <= 124)
                return Jacking;
            if (context == 172)
                return Cash;
            if (context == 176)
                return PullGun;
            if (context >= 182 && context <= 187)
                return Shoot;
            if ((context >= 341 && context <= 343) || context == 357)
                return Death;
            if (context == 346)
                return Fire;
            // Only LCS has separate player ground and low-impact groups.
            // VCS 0x1C2D08 selects the shared male impact pool.
            if (context == 358)
                return liberty ? Ground : Impact;
            if (context == 344 || context == 347 || context == 348)
                return Impact;
            if (context == 345 || context == 349 || context == 350 || context == 354 || context == 355)
                return liberty ? Effort : Impact;
            return Count;
        }

        struct tSpeech
        {
            const install::tVoiceSample* line = nullptr;
            int context = -1;
            bool player = false;
        };

        tSpeech Speech(const u8* voice)
        {
            using enum install::ePlayerVoice;
            const auto entity = voice ? Read<const u8*>(voice, 4) : nullptr;
            const auto ped = entity ? Read<const u8*>(entity, 4) : nullptr;
            // CPed::m_pedSpeech precedes m_weaponAudio by 0x100. Exclude
            // scripted speech entities and non-ped owners sharing slots 20-25.
            if (!ped || uintptr_t(ped) + PedWeaponAudio - 0x100 != uintptr_t(entity))
                return {};
            const bool player = ped == *reinterpret_cast<const u8* const*>(PlayerPed);
            const int context = Read<int16_t>(entity, 0xB0); // US 0x4E6899
            const bool female = Read<int16_t>(entity, 0x96) != 0; // US 0x4E5982
            auto group = player ? PlayerVoice(context) : Count;
            if (!player)
            {
                if (context >= 341 && context <= 343)
                    group = female ? FemaleDeath : Death;
                if (context == 344 || context == 345 || context == 348)
                    group = female ? FemaleImpact : liberty ? MaleImpact : Impact;
                if (context == 346)
                    group = female ? FemaleFire : MaleFire;
                if (context == 347)
                    group = female ? FemalePanic : MalePanic;
            }
            if (group == Count)
                return {nullptr, context, player};
            const auto& lines = playerVoices[liberty][unsigned(group)];
            // SA streams one line per slot. Use the speech entity's selected
            // line and bank, which stay stable through virtualisation.
            const auto variant = Read<uint16_t>(entity, 0xA4) + Read<uint16_t>(entity, 0xA6) + VoiceIndex(voice);
            return {lines.empty() ? nullptr : &lines[variant % lines.size()], context, player};
        }

        bool __fastcall SetBuffer(void* channel, void*, const u8* bytes, u32 size, int id, int slot, int loop,
                                  int rate)
        {
            if (!active || !pcm || !(liberty ? host::lcsSelected : host::selected) || !host::booted)
                return original(channel, bytes, size, id, slot, loop, rate);
            if (int16_t(slot) >= 20 && int16_t(slot) <= 25)
            {
                const auto [line, context, player] = Speech(PlayingSound(channel, int16_t(id), int16_t(slot)));
                if (line)
                {
                    const bool ok = original(channel, reinterpret_cast<const u8*>(line->pcm.data()),
                                             u32(line->pcm.size() * sizeof(short)), id, slot, -1, line->rate);
                    if (reported.insert((player ? 10000 : 30000) + context).second)
                        host::LogLine("SFX speech title=%s context=%d record=%u rate=%d ok=%d player=%d",
                                      liberty ? "LCS" : "VCS", context, line->record, line->rate, ok, player);
                    if (ok)
                        return true;
                }
                if (player)
                {
                    // Finish unmatched CJ-only requests without letting SA play
                    // the donor recording or leaving the speech slot occupied.
                    static constexpr u8 silence[2048]{};
                    if (reported.insert(20000 + context).second)
                        host::LogLine("SFX suppressed player context=%d", context);
                    return original(channel, silence, sizeof(silence), id, slot, -1, rate);
                }
            }
            const auto bankSlot = int16_t(slot), soundId = int16_t(id);
            const auto voice = PlayingSound(channel, soundId, bankSlot);
            auto sample = VehicleEffect(voice, soundId, bankSlot);
            const bool shared = sample.index < 0;
            if (shared)
                sample = SharedEffect(voice, soundId, bankSlot);
            const bool auxiliary = sample.index >= CSoundEffects::SurfaceBase;
            const auto& header = auxiliary ? surfaces : sounds;
            const auto& buffer = auxiliary ? surfaceBanks[liberty] : *pcm;
            const auto index = unsigned(sample.index - (auxiliary ? CSoundEffects::SurfaceBase : 0));
            if (index >= header.count)
            {
                if (trace && reported.insert(-1 - int(u32(uint16_t(bankSlot)) * 65536u + uint16_t(soundId))).second)
                    host::LogLine("SFX unmapped title=%s slot=%d sound=%d event=%d loop=%d",
                                  liberty ? "LCS" : "VCS", bankSlot, soundId, voice ? Read<int>(voice, 12) : -1, loop);
                return original(channel, bytes, size, id, slot, loop, rate);
            }
            const auto& entry = header.entries[index];
            const auto end = index + 1 < header.count ? header.entries[index + 1].offset
                                                       : u32(buffer.size() - sizeof(header));
            const auto frequency = sample.rate ? sample.rate : entry.rate;
            // A VAG can contain a loop marker even for a one-shot event.
            const int start = shared && loop < 0 ? -1 : entry.loop;
            if (start > INT16_MAX)
            {
                host::LogLine("SFX loop exceeds channel range sample=%d loop=%d", sample.index, start);
                return original(channel, bytes, size, id, slot, loop, rate);
            }
            const bool ok = original(channel, buffer.data() + sizeof(header) + entry.offset, end - entry.offset, id,
                                     slot, start, frequency);
            if (trace && bankSlot == 2 && voice && Read<uintptr_t>(voice, 4) == AudioEngine + 0x4BC &&
                reported.insert(302000 + soundId).second)
                host::LogLine("SFX contact channel title=%s sound=%d sample=%d hz=%.0f loop=%d ok=%d",
                              liberty ? "LCS" : "VCS", soundId, sample.index, frequency * Read<float>(voice, 0x1C),
                              start, ok);
            const int key = !trace ? sample.index : !shared ? 200000 + sample.index : 100000 + bankSlot * 1000 + soundId;
            if (!ok || reported.insert(key).second)
                host::LogLine("SFX PS2 slot=%d sound=%d sample=%d rate=%d bytes=%u loop=%d ok=%d title=%s",
                              bankSlot, soundId, sample.index, frequency, end - entry.offset, start,
                              int(ok), liberty ? "LCS" : "VCS");
            return ok || original(channel, bytes, size, id, slot, loop, rate);
        }
    } // namespace

    void CGameAudio::ServiceTimes(int16_t* lengths, int16_t* loops)
    {
        if (!active || !pcm || !(liberty ? host::lcsSelected : host::selected) || !host::booted)
            return;
        // CAESoundManager::Service (SA US 0x4F0117). Its virtual clock
        // advances before a physical channel requests the decoded buffer.
        for (unsigned i = 0; i < shots.size(); ++i)
        {
            const auto voice = reinterpret_cast<const u8*>(0xB62CB4 + 0x74 * i);
            if (!Read<uint16_t>(voice, 0x58) || Read<int16_t>(voice, 0x68))
                continue;
            const auto slot = Read<int16_t>(voice, 0), id = Read<int16_t>(voice, 2);
            if (slot >= 20 && slot <= 25)
            {
                if (const auto* line = Speech(voice).line)
                {
                    lengths[i] = int16_t(std::min<size_t>(32767, line->pcm.size() * 1000 / line->rate));
                    loops[i] = -1;
                }
                continue;
            }
            if (slot == 17 || (slot == 19 && id == 1 && (Read<u32>(voice, 12) >> 24) == 0x63))
                continue; // Vehicle profiles own horn rates and engine timing.
            const auto sample = SharedEffect(voice, id, slot);
            const bool auxiliary = sample.index >= CSoundEffects::SurfaceBase;
            const auto& header = auxiliary ? surfaces : sounds;
            const unsigned index = sample.index - (auxiliary ? CSoundEffects::SurfaceBase : 0);
            if (index >= header.count)
                continue;
            const auto& entry = header.entries[index];
            const auto& buffer = auxiliary ? surfaceBanks[liberty] : *pcm;
            const auto end = index + 1 < header.count ? header.entries[index + 1].offset
                                                       : u32(buffer.size() - sizeof(header));
            const auto ms = [&](u32 frames) { return int16_t(std::min<uint64_t>(32767, uint64_t(frames) * 1000 / entry.rate)); };
            lengths[i] = ms((end - entry.offset) / 2);
            loops[i] = entry.loop >= 0 && CSoundEffects::Repeats(slot, id) ? ms(entry.loop) : -1;
        }
    }

    void CGameAudio::Install()
    {
        Require(host::Matches(VehicleAudioIndex, "\x2d\x90\x01\x00\x00"), "Unsupported SA vehicle audio index");
        host::Branch(VehicleAudioIndex, uintptr_t(&VehicleAudioLookup), 0xE8);
        // Trigger, bass, stereo main pair and tails in PlayGunSounds.
        static constexpr uintptr_t sites[] = {0x503E82, 0x503F16, 0x5040FE, 0x504175,
                                              0x50420D, 0x5042A5, 0x5043D8, 0x50445C};
        for (auto site : sites)
            request = reinterpret_cast<RequestSound>(host::OriginalCall(site, 0x4EFB10));
        for (auto site : sites)
            host::Branch(site, uintptr_t(&RequestShot), 0xE8);
        Require(host::Matches(ReportCollision + 6, "\xE9\x55\x4B\xFD\xFF"), "Unsupported SA collision audio");
        for (auto site : {0x4DB3DB, 0x4DB75E})
        {
            host::OriginalCall(site, SoundRequest);
            host::Branch(site, uintptr_t(&RequestContact), 0xE8);
        }
        positionSound = reinterpret_cast<PositionSound>(host::OriginalCall(0x4DA816, 0x4EF880));
        host::Branch(0x4DA816, uintptr_t(&PositionScrape), 0xE8);
        host::Branch(ReportCollision + 6, uintptr_t(&ReportContact), 0xE9);
        original = reinterpret_cast<SetAudioBuffer>(host::OriginalCall(0x4D8749, 0x4F0C40));
        host::Branch(0x4D8749, uintptr_t(&SetBuffer), 0xE8);
        selectAmbience = reinterpret_cast<Service>(host::OriginalCall(0x4D76EF, 0x4D6E60));
        ambientGunfire = reinterpret_cast<Service>(host::OriginalCall(0x50781E, 0x4DF210));
        host::Branch(0x4D76EF, uintptr_t(&UpdateAmbience), 0xE8);
        host::Branch(0x50781E, uintptr_t(&AmbientGunfire), 0xE8);
        for (auto site : {0x50539E, 0x505482, 0x505509})
        {
            weatherCheck = reinterpret_cast<WeatherCheck>(host::OriginalCall(site, 0x4EF570));
            host::Branch(site, uintptr_t(&CheckWeatherLoop), 0xE8);
        }
        CVehicleAudio::Install();
    }
    void CGameAudio::Open(const CModelInfo& models, std::ostream& log)
    {
        CVehicleAudio::Close();
        // Even a partial open can publish chassis mappings before the PCM bank is available.
        audioOwner = &models;
        liberty = models.m_Elements.Game() == eStory::LCS;
        active = nullptr;
        pcm = nullptr;
        audioBases.fill(0);
        vehicles.clear();
        shots.fill({});
        reported.clear();
        const auto& manifest = CGameResources::Active().m_Manifest;
        const auto root = manifest.m_Root;
        const auto& slots = CGameResources::Active().m_Bindings.m_VehicleSlots;
        for (const auto& [source, binding] : slots)
        {
            const auto [slot, donor] = binding;
            Require(models.GetModelId(source) == slot && size_t(slot) < audioBases.size() && !audioBases[slot],
                    "Invalid Stories vehicle audio slot");
            const auto chassis = eChassis(models.m_Vehicles.at(slot).chassis);
            audioBases[slot] = uint16_t(chassis == eChassis::JetSki ? 473 : donor);
        }
        if (liberty)
        {
            log << "LCS vehicle audio bases=" << slots.size() << "\n";
            if (!fs::is_regular_file(root / install::LibertyEngines) ||
                !fs::is_regular_file(root / install::VehicleAudio))
            {
                log << "LCS vehicle bank unavailable, retaining SA audio\n";
                return;
            }
        }
        auto& voices = playerVoices[liberty];
        if (voices.front().empty())
        {
            try
            {
                if (fs::is_regular_file(root / install::PlayerVoiceBank))
                    voices = install::ReadPlayerVoiceBank(install::SmallFile(root / install::PlayerVoiceBank), liberty);
                else if (const auto iso = install::CPackageLocator::Disc(root, manifest.m_Story); !iso.empty())
                {
                    install::CISOReader disc(iso, manifest.m_Story);
                    voices = install::ConvertPlayerVoices(disc, liberty);
                }
            }
            catch (const std::exception& e)
            {
                log << "SFX player voice unavailable " << e.what() << "\n";
            }
        }
        unsigned records = 0;
        for (const auto& group : voices)
            records += group.size();
        log << "SFX player bank=" << (liberty ? "LCS" : "VCS") << " records=" << records << "\n";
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
        auto& extra = surfaceBanks[liberty];
        if (extra.empty())
        {
            if (fs::is_regular_file(root / install::SurfaceBank))
                extra = install::SmallFile(root / install::SurfaceBank);
            else if (const auto iso = install::CPackageLocator::Disc(root, manifest.m_Story); !iso.empty())
            {
                install::CISOReader source(iso, manifest.m_Story);
                extra = install::ConvertSurfaceBank(source, liberty);
            }
        }
        surfaces = {};
        collision = {};
        reports = {};
        if (!extra.empty())
        {
            Require(extra.size() > sizeof(surfaces) + sizeof(collision) + sizeof(reports), "Missing surface audio");
            memcpy(&surfaces, extra.data(), sizeof(surfaces));
            memcpy(&collision, extra.data() + sizeof(surfaces), sizeof(collision));
            memcpy(&reports, extra.data() + sizeof(surfaces) + sizeof(collision), sizeof(reports));
            Require(surfaces.entries[0].offset == sizeof(collision) + sizeof(reports), "Bad sound profile size");
            Require(surfaces.count == (liberty ? 36u : 35u), "Incorrect Stories surface bank");
            for (unsigned i = 0; i < surfaces.count; ++i)
            {
                const auto& e = surfaces.entries[i];
                const auto end = i + 1 == surfaces.count ? extra.size() - sizeof(surfaces)
                                                         : surfaces.entries[i + 1].offset;
                Require(e.rate && e.loop == -1 && !(e.offset % 2) && e.offset < end &&
                            end <= extra.size() - sizeof(surfaces), "Invalid Stories surface entry");
            }
        }
        log << "SFX menu and surface samples=" << surfaces.count << "\n";
        pcm = &storage;
        memcpy(&sounds, storage.data(), sizeof(sounds));
        Require(liberty || slots.empty() || slots.size() == models.m_Vehicles.size(),
                "Incomplete SA vehicle audio bases");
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
            log << "LCS SFX PS2 samples=" << sounds.count << " vehicles=" << vehicles.size()
                << " nearBanks=" << mapped << "\n";
        }
        // PlayGunSounds returns after requesting a cold bank (0x503D48).
        // Queue SA's shared weapon layers before the first shot.
        auto hardware = reinterpret_cast<u8*>(0xB5F8B8);
        using Loaded = bool(__thiscall*)(void*, int, int);
        using Load = void(__thiscall*)(void*, int, int);
        if (Read<void*>(hardware, 0xD98) && !reinterpret_cast<Loaded>(0x4D88C0)(hardware, 143, 5))
            reinterpret_cast<Load>(0x4D88A0)(hardware, 143, 5);
        trace = CFileMgr::HasArgument(" -stories-smoke") || GetEnvironmentVariableA("STORIES_SFX_AUDIT", nullptr, 0);
        active = &models;
        if (!liberty)
            log << "SFX PS2 samples=" << sounds.count << " vehicles=" << vehicles.size() << "\n";
    }
    void CGameAudio::ReleaseBanks()
    {
        // Only after CAudioEngine::Shutdown has stopped the last native PCM reader.
        pcm = nullptr;
        for (auto& bank : banks)
            Bytes().swap(bank);
        for (auto& bank : surfaceBanks)
            Bytes().swap(bank);
    }

    void CGameAudio::Close(const CModelInfo& models)
    {
        if (audioOwner == &models)
        {
            CVehicleAudio::Close();
            audioBases.fill(0);
            shots.fill({});
            reported.clear();
            audioOwner = nullptr;
            active = nullptr;
            pcm = nullptr;
            vehicles.clear();
        }
    }
} // namespace stories

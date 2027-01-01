#include "Platform/SA/VehicleAudio.h"
#include "Platform/SA/GameAudio.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Streaming/ModelInfo.h"
#include <cmath>

namespace stories
{
    namespace
    {
        using namespace sa::addr;
        using Kind = eEngineKind;
        constexpr uintptr_t Manager = 0xB62CB0;
        constexpr unsigned VoiceSize = 0x74;
        constexpr int Slot = 19, Carrier = 1;
        struct tPosition
        {
            float x, y, z;
        };
        struct tTime
        {
            int16_t length, loop;
            unsigned rate;
        };
        struct tVoice
        {
            u8* sound{};
            unsigned token{}, trigger{};
            int sample{-1};
        };
        struct tEngine
        {
            u8* car{};
            int source{};
            bool driver{};
            u32 updated{}, hornUntil{}, gateUntil{};
            int gateSample = -1;
            bool sailing{};
            bool train{};
            CVehicleAudioEntity entity;
            std::array<tVoice, unsigned(eVehicleLayer::Count)> voices{};
        };
        std::map<int, tEngine> engines;
        const CModelInfo* models{};
        const std::map<int, tVehicleAudio>* profiles{};
        tVehicleAudioTuning tuning{};
        std::array<tTime, 400> times{};
        unsigned sampleCount{}, serial{};
        bool installed{}, liberty{};

        template <typename T> T Read(const u8* p, unsigned offset)
        {
            T value;
            memcpy(&value, p + offset, sizeof(T));
            return value;
        }
        template <typename T> void Write(u8* p, unsigned offset, T value)
        {
            memcpy(p + offset, &value, sizeof(T));
        }
        u32 Now()
        {
            return *reinterpret_cast<const u32*>(TimeInMilliseconds);
        }
        tPosition Position(const u8* entity)
        {
            const auto matrix = Read<const u8*>(entity, PlaceableMatrix);
            return matrix ? Read<tPosition>(matrix, MatrixPosition) : Read<tPosition>(entity, SimplePosition);
        }
        float Distance(tPosition a, tPosition b)
        {
            return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
        }
        bool Active()
        {
            return models && host::booted && (liberty ? host::lcsSelected : host::selected);
        }
        // The sound manager recycles its 300 slots independently of vehicle handles.
        // Only mutate a slot while its owner, generation token and physical reference match.
        bool Owns(const tEngine& engine, const tVoice& voice)
        {
            auto* s = voice.sound;
            return s && Read<uint16_t>(s, 0x58) && !Read<int16_t>(s, 0x68) &&
                   Read<unsigned>(s, 0xc) == voice.token && Read<u8*>(s, 4) == engine.car + 0x138 &&
                   Read<u8*>(s, 8) == engine.car;
        }
        void Forget(u8* sound)
        {
            reinterpret_cast<void(__thiscall*)(u8*)>(0x4ef850)(sound);
        }
        void Stop(tEngine& engine)
        {
            for (auto& voice : engine.voices)
                if (Owns(engine, voice))
                    Forget(voice.sound);
            engine = {};
        }
        void Update(tEngine& engine, tVoice& voice, const tVehicleVoice& layer, tPosition position, float radius)
        {
            const bool live = Owns(engine, voice);
            const bool same = voice.sample == layer.sample && voice.trigger == layer.trigger;
            if (live && !same)
                Forget(voice.sound);
            if (unsigned(layer.sample) >= sampleCount)
            {
                voice = {};
                return;
            }
            const float volume = 20.f * std::log10(layer.gain);
            if (same && live)
            {
                Write(voice.sound, 0x14, volume);
                Write(voice.sound, 0x1c, layer.speed);
                return;
            }
            if (same && layer.trigger)
                return; // Finished one-shot, still on the same attack.
            voice = {};
            // VEHICLE_GEN stays resident. The carrier supplies a virtual channel only.
            // SetBuffer supplies the Stories PCM, and ServiceTimes supplies its timing.
            alignas(4) u8 temp[VoiceSize]{};
            using Init =
                void(__thiscall*)(u8*, int, int, u8*, tPosition, float, float, float, float, int, int, float, int);
            reinterpret_cast<Init>(0x4efe50)(temp, Slot, Carrier, engine.car + 0x138, position, volume, radius,
                                             layer.speed, 1.f, 0, 0x80, 0.f, 0);
            reinterpret_cast<void(__thiscall*)(u8*, u8*)>(0x4ef820)(temp, engine.car);
            using Request = u8*(__thiscall*)(void*, u8*);
            auto* sound = reinterpret_cast<Request>(0x4efb10)(reinterpret_cast<void*>(Manager), temp);
            if (!sound)
            {
                Forget(temp);
                return;
            }
            const unsigned token = 0x63000000u | (++serial & 0xffffffu);
            Write(sound, 0xc, token);
            Write(sound, 0x6c, 0.f);
            voice = {sound, token, layer.trigger, layer.sample};
        }

        using GetTimes = void(__thiscall*)(void*, int16_t*);
        void __fastcall ServiceTimes(void* hardware, void*, int16_t* loops)
        {
            reinterpret_cast<GetTimes>(0x4d8eb0)(hardware, loops);
            auto* lengths = reinterpret_cast<int16_t*>(Manager + 0x8800);
            CGameAudio::ServiceTimes(lengths, loops);
            if (engines.empty())
                return;
            // Service just copied the length table before the loop table.
            const auto now = Now();
            for (auto it = engines.begin(); it != engines.end();)
            {
                auto& engine = it->second;
                if (!Active() || now - engine.updated > 350 ||
                    reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(it->first) != engine.car)
                {
                    Stop(engine);
                    it = engines.erase(it);
                    continue;
                }
                for (const auto& v : engine.voices)
                {
                    if (!Owns(engine, v))
                        continue;
                    const auto index = (uintptr_t(v.sound) - Manager - 4) / VoiceSize;
                    if (index >= 300)
                        continue;
                    lengths[index] = times[v.sample].length;
                    loops[index] = times[v.sample].loop;
                }
                ++it;
            }
        }
        Kind Classify(int type, int subtype, int source, const tVehicleAudio& v)
        {
            if (liberty && (v.bank == 17 || v.bank == 18))
                return Kind::RC;
            if (!liberty && v.bank == 24)
                return Kind::Hovercraft;
            if (v.bank == 35 || subtype == 4 || (liberty && source == 164))
                return Kind::Plane;
            if (v.bank == 30 || subtype == 3)
                return Kind::Helicopter;
            if (type == 6)
                return Kind::Train;
            if (type == 5)
            {
                if (liberty && source == 192)
                    return Kind::Ferry;
                if (!liberty && source == 233)
                    return Kind::JetSki;
                return Kind::Boat;
            }
            return type == 9 ? Kind::Bike : Kind::Road;
        }

        void Dynamics(tVehicleAudioParams& p, const u8* car, const u8* vp, int type)
        {
            p.speed = Read<float>(vp, 0x1c);
            p.throttle = Read<float>(car, VehiclePedals);
            p.brake = Read<float>(car, VehiclePedals + 4);
            p.health = Read<float>(car, 0x4c0);
            p.gear = std::min<int>(Read<u8>(car, VehicleCurrentGear), 5);
            p.running = (car[VehicleControlFlags] & 0x10) != 0;
            p.water = type == 5 && (car[BoatFlags] & 1);
            if (auto* matrix = Read<const u8*>(car, PlaceableMatrix))
                p.slope = Read<float>(matrix, 0x18);
            if (p.kind == Kind::Helicopter && Read<int>(car, VehicleSubType) == 3)
                p.rotor = Read<float>(car, HeliRotorSpeed) / .22f;
            if (auto* h = Read<const u8*>(car, VehicleHandling))
            {
                p.gears = h[HandlingGears];
                p.maxSpeed = std::max(.05f, Read<float>(h, HandlingMaxSpeed));
                const auto gear = h + HandlingTransmission + 12 * p.gear;
                p.gearHigh = Read<float>(gear, 0);
                p.gearLow = Read<float>(gear, 8);
            }
            if (p.driver && type == 0 && p.kind == Kind::Road)
            {
                p.contact = false;
                for (unsigned i = 0; i < 4; i++)
                {
                    if (Read<float>(car, PreviousWheelCompression + i * 4) >= 1.f)
                        continue;
                    p.contact = true;
                    p.slipping |= Read<int>(car, AutomobileWheelStates + i * 4) == 1;
                }
                p.slipping |= (car[VehicleControlFlags] & 0x20) && std::abs(p.speed) < .01f;
            }
            if (p.kind == Kind::Train || p.kind == Kind::Ferry)
                p.running |= std::abs(p.speed) > .001f;
        }

        // These call sites are exclusive to trains. LCS runs its own
        // timetable, including intervals with no active audio channel.
        using TrainEvent = void(__fastcall*)(u8*, void*, int, float);
        TrainEvent trainEvent{};
        void __fastcall TrackJoint(u8* audio, void* edx, int event, float volume)
        {
            if (!Active() || !liberty)
            {
                [[clang::musttail]] return trainEvent(audio, edx, event, volume);
            }
        }

        bool Process(u8* audio, const u8* vp, bool special)
        {
            if (!Active())
                return false;
            auto* car = Read<u8*>(vp, 0x10);
            if (!car || car + 0x138 != audio || Read<u8*>(audio, 4) != car)
                return false;
            const auto model = Read<uint16_t>(car, EntityModelOffset);
            if (!models->m_VehicleSources.contains(model))
                return false;
            const auto handle = reinterpret_cast<int(__cdecl*)(const void*)>(GetVehicleRef)(car);
            const int source = models->VehicleSource(handle, model);
            auto found = profiles->find(source);
            if (handle < 0 || found == profiles->end())
                return false;
            const auto& v = found->second;
            const auto type = Read<int>(car, VehicleType), subtype = Read<int>(car, VehicleSubType);
            tVehicleAudioParams p{};
            p.kind = Classify(type, subtype, source, v);
            if (p.kind == Kind::Ferry)
                return true; // Driven by the route, including operation without a driver.
            if (subtype == 10 || (special && p.kind != Kind::RC && p.kind != Kind::Hovercraft) ||
                (p.kind == Kind::Train && !liberty) ||
                (p.kind == Kind::Road && (v.count < 3 || !v.idle || (type != 0 && type != 2))))
                return false;
            p.liberty = liberty;
            p.driver = audio[0xa5] != 0;
            const auto position = Position(car);
            p.distance = Distance(position, Position(reinterpret_cast<const u8*>(TheCamera)));
            const bool flying = p.kind == Kind::Helicopter || p.kind == Kind::Plane;
            if (!p.driver && p.distance > (flying ? 200.f : 110.f))
                return true;
            Dynamics(p, car, vp, type);
            if (v.count >= 3)
            {
                p.idleRate = times[v.idle].rate;
                p.revRate = times[v.rev].rate;
                p.pullRate = times[v.first].rate;
                p.cruiseRate = times[v.first + 1].rate;
                p.releaseRate = times[v.first + 2].rate;
                p.pullMs = times[v.first].length;
                p.releaseMs = times[v.first + 2].length;
                p.cruiseLoop = times[v.first + 1].loop >= 0;
            }
            const auto now = Now();
            auto& engine = engines[handle];
            if (engine.car != car || engine.source != source || p.driver != engine.driver ||
                now - engine.updated > 350)
            {
                Stop(engine);
                engine.car = car;
                engine.source = source;
                engine.driver = p.driver;
            }
            engine.updated = now;
            const auto previous = engine.entity.Phase();
            const auto mix = engine.entity.Process(p, v, tuning, now);
            for (unsigned i = 0; i < mix.size(); ++i)
                Update(engine, engine.voices[i], mix[i], position, flying ? 4.f : 2.f);
            if (p.driver && previous != engine.entity.Phase())
                host::LogLine("SFX drive title=%s source=%d phase=%s gear=%d/%d speed=%.3f gas=%.2f load=%.2f "
                              "distance=%.1f samples=%d,%d,%d,%d",
                              liberty ? "LCS" : "VCS", source, CVehicleAudioEntity::Name(engine.entity.Phase()),
                              engine.entity.Gear(), p.gear, double(p.speed), double(p.throttle),
                              double(engine.entity.Load()), double(p.distance), mix[0].sample, mix[1].sample,
                              mix[2].sample, mix[3].sample);
            return true;
        }
        // SALF dispatches by the original return address. A tail call preserves
        // that address, ECX and the one stack argument on the native path.
        using EngineCall = void(__fastcall*)(u8*, void*, const u8*);
        template <uintptr_t Site> EngineCall previous{};
        template <uintptr_t Site> void __fastcall Engine(u8* audio, void* edx, const u8* vp)
        {
            if constexpr (Site == 0x501f3b || Site == 0x501f4f || Site == 0x501f70)
            {
                if (Active() && liberty)
                    return;
            }
            if (Site == 0x501f3b || !Process(audio, vp, Site == 0x501ef9))
            {
                [[clang::musttail]] return previous<Site>(audio, edx, vp);
            }
        }
        template <uintptr_t Site> void Hook(uintptr_t target)
        {
            previous<Site> = reinterpret_cast<EngineCall>(host::OriginalCall(Site, target));
            host::Branch(Site, uintptr_t(&Engine<Site>), 0xe8);
        }
    } // namespace

    void CVehicleAudio::Train(int handle, bool lead, float speed)
    {
        // SLUS-21423 0x1A50D0. One trainloop (SDT 297) per consist,
        // at its recorded frequency. Route speed is in units per second.
        constexpr int sample = 296;
        if (!lead || !Active() || !liberty || sampleCount <= sample)
            return;
        auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car || Read<int>(car, VehicleType) != 6)
            return;
        auto& engine = engines[handle];
        if (engine.car != car || !engine.train)
        {
            Stop(engine);
            engine.car = car;
            engine.train = true;
        }
        engine.updated = Now();
        const auto position = Position(car);
        const float distance = Distance(position, Position(reinterpret_cast<const u8*>(TheCamera)));
        tVehicleVoice layer{};
        if (distance < 140.f && speed > 0.f)
        {
            const auto volume = std::min(1.f, speed / 50.f * (250.f / 51.f)) * (70.f / 127.f);
            if (engine.voices[0].sample != sample && GetEnvironmentVariableA("STORIES_SFX_AUDIT", nullptr, 0))
                host::LogLine("SFX train lead=%d range=%.1f speed=%.2f sample=%d", handle, distance, speed, sample);
            layer = {sample, volume * (1.f - distance * distance / (140.f * 140.f)), 1.f};
        }
        Update(engine, engine.voices[0], layer, position, 14.f);
    }

    void CVehicleAudio::ReleaseFerry(int handle)
    {
        if (auto it = engines.find(handle); it != engines.end() && it->second.source == 192 && liberty)
        {
            Stop(it->second);
            engines.erase(it);
        }
    }

    void CVehicleAudio::Ferry(int handle, unsigned id, bool moving, bool arrived, int gate)
    {
        if (!Active() || !liberty || sampleCount <= 184)
            return;
        auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car)
            return;
        const auto position = Position(car);
        const float distance = Distance(position, Position(reinterpret_cast<const u8*>(TheCamera)));
        if (distance >= 200.f)
        {
            ReleaseFerry(handle);
            return;
        }
        const auto now = Now();
        auto& e = engines[handle];
        if (e.car != car)
        {
            Stop(e);
            e.car = car;
            e.source = 192;
        }
        e.updated = now;
        const auto weight = [distance](float range) { return 1.f - distance * distance / (range * range); };
        // LCS bank 0, ProcessFerryNoise and PlayArrivedHorn. The same native
        // SA sound objects own spatialization, SFX gain, pausing and culling.
        tVehicleMix mix{};
        auto duration = [](int sample, unsigned frequency)
        { return unsigned(times[sample].length) * times[sample].rate / frequency; };
        if (moving && distance < 160.f)
            mix[0] = {17, 40.f / 127.f * weight(160), 12000.f / times[17].rate};
        if (moving && distance < 70.f)
            mix[1] = {18, 30.f / 127.f * weight(70), 1.f + float(id * 100 % 987) / times[18].rate};
        if (arrived)
            e.hornUntil = now + duration(50, 18000); // one play of the looped truck sample at 18 kHz
        if (int32_t(e.hornUntil - now) > 0 && e.hornUntil)
            mix[2] = {50, 1.f - distance / 200.f, 18000.f / times[50].rate, e.hornUntil};
        if (gate && distance < 70.f)
        {
            e.gateSample = gate == 1 ? 183 : 184;
            e.gateUntil = now + duration(e.gateSample, 22050);
        }
        if (e.gateSample >= 0 && int32_t(e.gateUntil - now) > 0 && distance < 70.f)
            mix[3] = {e.gateSample, weight(70), 22050.f / times[e.gateSample].rate, e.gateUntil};
        constexpr float radii[] = {16.f, 7.f, 20.f, 7.f};
        for (unsigned i = 0; i < 4; ++i)
            Update(e, e.voices[i], mix[i], position, radii[i]);
        if (gate || arrived || e.sailing != moving)
            host::LogLine("SFX ferry=%u range=%.1f moving=%d arrival=%d gate=%d samples=%d,%d,%d,%d", id,
                          double(distance), int(moving), int(arrived), gate, mix[0].sample, mix[1].sample,
                          mix[2].sample, mix[3].sample);
        e.sailing = moving;
    }

    int CVehicleAudio::Sample(const u8* voice)
    {
        if (!models || Read<int16_t>(voice, 0) != Slot || Read<int16_t>(voice, 2) != Carrier ||
            (Read<unsigned>(voice, 0xc) >> 24) != 0x63)
            return -1;
        for (const auto& [_, engine] : engines)
            for (const auto& v : engine.voices)
                if (v.sound == voice && Owns(engine, v))
                    return v.sample;
        return -1;
    }
    void CVehicleAudio::Install()
    {
        // SA US 1.0 CAEVehicleAudioEntity::ProcessVehicle. Leave the caller,
        // radio, vehicle events and secondary effects on the host's own path.
        if (!host::DirectsTo(0x4f0117, 0x4d8eb0))
            return;
        Hook<0x501fd6>(0x4fbb10);
        Hook<0x5021c2>(0x4fbb10);
        Hook<0x501fe4>(0x501480);
        Hook<0x5021d0>(0x501480);
        Hook<0x501f0e>(0x5003a0);
        Hook<0x5020c2>(0x501c50);
        Hook<0x5020f8>(0x501c50);
        Hook<0x502119>(0x501c50);
        Hook<0x501f3b>(0x4fa3f0);
        trainEvent = reinterpret_cast<TrainEvent>(host::OriginalCall(0x6f91d0, 0x4f6420));
        host::Branch(0x6f91d0, uintptr_t(&TrackJoint), 0xe8);
        Hook<0x501f4f>(0x500710);
        Hook<0x501f70>(0x500710);
        Hook<0x501ef9>(0x501ab0);
        host::Branch(0x4f0117, uintptr_t(&ServiceTimes), 0xe8);
        installed = true;
    }
    void CVehicleAudio::Open(const CModelInfo& bindings, const std::map<int, tVehicleAudio>& vehicles,
                             const install::tSoundBank& bank, unsigned bytes, std::istream& input,
                             std::ostream& log)
    {
        liberty = bindings.m_Elements.Game() == eStory::LCS;
        if (!installed || !tuning.Read(input, liberty))
        {
            log << "Vehicle engines retaining SA behavior: "
                << (installed ? "missing or invalid tuning" : "incompatible calls") << "\n";
            return;
        }
        sampleCount = bank.count;
        for (unsigned i = 0; i < sampleCount; ++i)
        {
            const auto& entry = bank.entries[i];
            const unsigned end = i + 1 < sampleCount ? bank.entries[i + 1].offset : bytes;
            auto ms = [&](unsigned frames)
            { return int16_t(std::min<uint64_t>(32767, uint64_t(frames) * 1000 / entry.rate)); };
            times[i].rate = entry.rate;
            times[i].length = ms((end - entry.offset) / 2);
            times[i].loop = entry.loop < 0 ? -1 : ms(entry.loop);
        }
        profiles = &vehicles;
        models = &bindings;
        log << "Stories engine audio " << (liberty ? "LCS" : "VCS") << " profiles=" << vehicles.size() << "\n";
    }
    void CVehicleAudio::Close()
    {
        for (auto& [_, engine] : engines)
            Stop(engine);
        engines.clear();
        models = nullptr;
        profiles = nullptr;
    }
} // namespace stories

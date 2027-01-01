#include "Platform/SA/Radio.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/StreamingDecoder.h"
#include "Audio/Audio.h"
#include <cmath>

namespace stories::sa
{
    namespace
    {
        // US 1.0. Keep the real station manager, its transport and its channel.
        auto* const manager = reinterpret_cast<void*>(0x8CB6F8);
        auto* const hardware = reinterpret_cast<void*>(0xB5F8B8);
        const auto startRadio = reinterpret_cast<void(__thiscall*)(void*, int, int, float, bool)>(0x4EB3C0);
        const auto stopRadio = reinterpret_cast<void(__thiscall*)(void*, void*, bool)>(0x4E9820);
        const auto playTrack =
            reinterpret_cast<void(__thiscall*)(void*, int, int, u32, int, bool, bool)>(0x4D8F10);
        constexpr int Off = 13;
        constexpr int Tag = 0x53540000;
        CAERadioTrackManager* radio{}; // Game thread only.
        std::mutex requestLock;
        std::shared_ptr<tRadioPlayback> pending;
        int token = Tag;

        void* __fastcall Load(void* self, void*, int id)
        {
            if ((id & 0xFFFF0000u) != Tag)
                return reinterpret_cast<void*(__thiscall*)(void*, int)>(0x4F35F0)(self, id);
            std::lock_guard guard(requestLock);
            if (!pending || id != token || pending->cancelled)
                return nullptr;
            return CreateRadioDecoder(pending, pending->carrier);
        }

        void __fastcall Play(void* self, void*, int track, int next, u32 ms, int flags, bool user, bool nextUser)
        {
            if (!radio)
                return playTrack(self, track, next, ms, flags, user, nextUser);
            const auto source = radio->m_pPlayback;
            if (!source)
                return startRadio(manager, Off, 0, 0.f, false);
            // Only the loader sees this token. SA's history and time queries
            // still see a valid track ID from the original queue.
            {
                std::lock_guard guard(requestLock);
                token = Tag | ((token + 1) & 0xffff);
                pending = source;
                source->carrier = track;
            }
            playTrack(self, token, -1, u32(uint64_t(source->offset) * 7 / 256), flags | 1, true, false);
        }

        int NativeSlot(const CAERadioTrackManager& owner)
        {
            if (!owner.m_bEnabled || owner.m_nChannel == owner.RadioOff())
                return Off;
            return owner.m_nChannel + 1;
        }

        void __fastcall VehicleStart(void* self, void*, const void* settings)
        {
            if (!radio)
                return reinterpret_cast<void(__thiscall*)(void*, const void*)>(0x4EB550)(self, settings);
            // SALF replaces the vehicle overload and can restore a random
            // station after the SCM request. Let Update start the Stories
            // stream once the player is seated. Preserve an explicit Off.
            if (NativeSlot(*radio) == Off && !radio->m_pPlayback)
                startRadio(self, Off, 0, 0.f, false);
        }

        void __fastcall SetVolume(void* self, void*, int handle, int channel, float volume, int flags)
        {
            if (radio && radio->m_pPlayback && volume > -100.f)
            {
                auto& source = *radio->m_pPlayback;
                source.hostDb = volume;
                if (radio->m_bForced)
                {
                    // US 1.0 UpdateRadioVolumes uses -4 dB normally and -16
                    // for widescreen. Replace only the base level with the
                    // Stories scripted mix (1/4), retaining additional ducking.
                    const bool wide = *reinterpret_cast<const u8*>(0xB6F065) && volume <= -16.f;
                    volume += 20.f * std::log10(0.25f) - (wide ? -16.f : -4.f);
                }
                else
                {
                    const auto gain = (448.f / 1024.f) * (radio->m_bPlayingZone ? radio->m_fZoneGain : 1.f);
                    volume += 20.f * std::log10(std::max(gain, 0.00001f));
                }
                source.mixDb = volume = std::max(-100.f, volume);
            }
            reinterpret_cast<void(__thiscall*)(void*, int, int, float, int)>(0x4D8870)(self, handle, channel,
                                                                                       volume, flags);
        }

        bool __fastcall HasAmbientSource(void* engine, void*)
        {
            // CheckForPause normally stops the stream without a driver.
            // Stories also has attached passengers and positional broadcasts.
            if (radio && radio->m_pPlayback && (radio->m_bForced || radio->m_bPlayingZone))
                return true;
            return reinterpret_cast<bool(__thiscall*)(void*)>(0x507280)(engine);
        }

        void __fastcall Concatenate(void* self, void*)
        {
            // Each Stories file already contains a continuous broadcast.
            if (!radio)
                reinterpret_cast<void(__thiscall*)(void*)>(0x4EA930)(self);
        }

        using StationName = const char*(__thiscall*)(void*, int);
        StationName originalName{};

        const char* __fastcall Name(void* self, void*, int slot)
        {
            if (!radio)
                return originalName(self, slot);
            const int station = u8(slot);
            return radio->m_aLabels[station > 0 && station <= radio->RadioOff() ? station - 1 : radio->RadioOff()]
                .c_str();
        }

        const char* __fastcall HudName(void* self, void*, int slot)
        {
            // A menu lookup may preview any slot. The HUD always describes
            // the current Stories channel, including when news interrupts it.
            if (radio)
            {
                const int current = NativeSlot(*radio);
                if (radio->m_pPlayback && !radio->m_pPlayback->displayed)
                {
                    radio->m_pPlayback->displayed = true;
                    host::LogLine("RADIO HUD native=%d requested=%d label=%s", int(u8(slot)), current,
                                  Name(self, nullptr, current));
                }
                slot = current;
            }
            return Name(self, nullptr, slot);
        }

        template <int Direction> bool __fastcall Step(void* pad, void*)
        {
            const auto pressed =
                reinterpret_cast<bool(__thiscall*)(void*)>(Direction > 0 ? 0x5405B0 : 0x5405E0)(pad);
            if (!radio || !pressed)
                return pressed;
            radio->Rotate(Direction);
            return false;
        }

        void __fastcall Scroll(void* engine, void*, int raw)
        {
            if (radio)
            {
                int slot = u8(raw);
                if (slot > radio->RadioOff() && slot < Off)
                    slot = slot == Off - 1 ? radio->RadioOff() : Off;
                *reinterpret_cast<u8*>(addr::FrontEndMenuManager + 0x52) = u8(slot);
                raw = slot;
            }
            reinterpret_cast<void(__thiscall*)(void*, int)>(0x507E10)(engine, raw);
        }

        void __fastcall Preview(void* self, void*, int raw, int bass, float gain, bool skip)
        {
            if (!radio)
                return startRadio(self, raw, bass, gain, skip);
            if (radio->m_bForced || !radio->m_bEnabled || radio->m_bRestricted)
                return;
            const int slot = u8(raw);
            radio->Tune(slot > 0 && slot <= radio->RadioOff() ? slot - 1 : radio->RadioOff(), -1, false);
            if (radio->m_nChannel == radio->RadioOff())
            {
                if (!radio->m_bInCar)
                    startRadio(self, Off, bass, gain, skip);
                return;
            }
            radio->m_nStream = radio->m_nChannel;
            radio->m_bPlayingZone = false;
            radio->StartStream();
        }
    } // namespace

    void CRadio::Install()
    {
        auto hook = [](uintptr_t site, uintptr_t target, uintptr_t replacement)
        {
            if (!host::DirectsTo(site, target))
                host::Stop("Incompatible SA radio call site");
            host::Branch(site, replacement, 0xE8);
        };
        hook(0x4EBB11, 0x4D8F10, uintptr_t(Play));
        hook(0x4F13FF, 0x4F35F0, uintptr_t(Load));
        hook(0x4F1365, 0x4F35F0, uintptr_t(Load));
        if (!host::Matches(0x507DFE, "\xb9\xf8\xb6\x8c\x00\xe9\x48\x37\xfe\xff"))
            host::Stop("Incompatible SA vehicle radio entry");
        host::Branch(0x507E03, uintptr_t(VehicleStart), 0xE9);
        hook(0x4EA258, 0x4D8870, uintptr_t(SetVolume));
        hook(0x4EA5C3, 0x507280, uintptr_t(HasAmbientSource));
        hook(0x4EBE9E, 0x4EA930, uintptr_t(Concatenate));
        const auto target = host::OriginalCall(0x4E9EF3, 0x4E9E10);
        originalName = reinterpret_cast<StationName>(target);
        hook(0x4E9EF3, target, uintptr_t(HudName));
        hook(0x4EB72A, 0x5405B0, uintptr_t(Step<1>));
        hook(0x4EB753, 0x5405E0, uintptr_t(Step<-1>));
        hook(0x573A43, 0x507E10, uintptr_t(Scroll));
        hook(0x4EB90A, 0x4EB3C0, uintptr_t(Preview));
        hook(0x4EB985, 0x4EB3C0, uintptr_t(Preview));
        if (!host::Matches(0x507000, "\xb9\xf8\xb6\x8c\x00\xe9") ||
            0x50700A + *reinterpret_cast<const u32*>(0x507006) != target)
            host::Stop("Incompatible SA station name entry");
        host::Branch(0x507005, uintptr_t(Name), 0xE9);
    }

    const char* CRadio::StationNameForMenu(int slot)
    {
        return reinterpret_cast<StationName>(0x507000)(reinterpret_cast<void*>(addr::AudioEngine), slot);
    }

    bool CRadio::IsOn()
    {
        return reinterpret_cast<bool(__thiscall*)(void*)>(0x4E8350)(manager);
    }

    void CRadio::Register(CAERadioTrackManager* owner)
    {
        radio = owner;
    }

    void CRadio::Unregister(CAERadioTrackManager* owner)
    {
        if (radio == owner)
            radio = nullptr;
    }

    void CRadio::Start(CAERadioTrackManager& owner)
    {
        if (&owner != radio)
            return;
        const int slot = owner.m_bPlayingZone && owner.m_pPlayback ? 1 : NativeSlot(owner);
        startRadio(manager, slot, 0, 0.f, false);
    }

    void CRadio::Stop(CAERadioTrackManager& owner)
    {
        if (&owner != radio)
            return;
        stopRadio(manager, nullptr, true);
        std::lock_guard guard(requestLock);
        pending.reset();
    }

    int CRadio::Time(const CAERadioTrackManager& owner)
    {
        if (&owner != radio || !owner.m_pPlayback || owner.m_pPlayback->carrier < 0)
            return -1;
        using Query = int(__thiscall*)(void*);
        if (reinterpret_cast<Query>(0x4D8F90)(hardware) != owner.m_pPlayback->carrier)
            return -1;
        const int ms = reinterpret_cast<Query>(0x4D8F60)(hardware);
        // Until the first DirectSound cursor refresh SA may still report
        // elapsed time from the preceding stream. Do not commit it as a seek.
        const auto& source = *owner.m_pPlayback;
        if (ms >= 0 && source.cursors == 1)
        {
            const int start = int(uint64_t(source.offset) * 7 / 256);
            if (ms < start)
                return -1;
            // US 1.0 can count the prefilled second half of the DirectSound
            // ring after a rapid retune. It cannot have played faster than
            // the wall time since our request. Correct only a full half ahead.
            constexpr int halfMs = 0x60000 / (CStoriesDecoder::Rate * 4 / 1000);
            if (ms >= start + halfMs && u32(ms - start) > GetTickCount() - source.requestedAt + halfMs / 2)
                return ms - halfMs;
        }
        return ms;
    }
} // namespace stories::sa

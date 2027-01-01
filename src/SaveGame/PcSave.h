#pragma once
#include "Scripts/Script.h"
#include "Scripts/ScriptMarkers.h"
#include "Renderer/TimeCycle.h"
#include <type_traits>
#include "Entities/PlayerInfo.h"
namespace stories::save
{
    constexpr u32 maxFile = 4 * 1024 * 1024;
    constexpr char tag[] = "SALF.STORIES/1";
    class C_PcSave
    {
    public:
        Bytes bytes;
        size_t pos = 0;
        bool reading = false;
        void Serialise(void* dst, size_t size);
        void SerialiseItem(bool& x);
        void SerialiseItem(std::string& s);
        void SerialiseItem(scm::SCRIPT_VAR& v);
        template <class T> void SerialiseItem(T& x)
        {
            static_assert(std::is_arithmetic_v<T>);
            Serialise(&x, sizeof x);
            if constexpr (std::is_floating_point_v<T>)
                Require(std::isfinite(x), "invalid number");
        }
        template <class... T> void SerialiseFields(T&... x)
        {
            (SerialiseItem(x), ...);
        }
        u32 GetLength(size_t n, u32 limit);
        void SerialiseScripts(scm::CScriptVM& vm);
    };
    class CPedSaveStructure
    {
    public:
        int area = 0;
        float x = 0, y = 0, z = 0, heading = 0;
        int hp = 100, armour = 0, cash = 0, hour = 0, minute = 0, wanted = 0, selected = 0;
        int passed = 0, days = 0;
        bool ferryEnabled = false;
        u32 ferryClock = 0;
        u32 collectedImports = 0;
        tDrivingStats driving;
        tEmpireStats empire;
        tActivityStats activities;
        CScriptMarkers::tMapBlips mapBlips;
        u8 maxHealth = 100, maxArmour = 100;
        int pendingKills = 0, legitimateKills = 0;
        u32 largestEmpireEarning = 0, empireEarnings = 0;
        float progress = 0, total = 0;
        std::string entrance, lastMission;
        struct Gun
        {
            int id = 0, ammo = 0, clip = 0;
        };
        std::array<Gun, 13> weapons{};
        std::map<u32, int> rooms;
        CTimeCycle::State weather{}, stored{};
        bool hasStored = false, extraOn = false, freeze = false;
        int palette = -1, station = 0;
        float blend = 0;
        void Synchronise(C_PcSave& s);
    };
    fs::path Path(const fs::path& dir, int slot, eStory game = eStory::VCS);
    fs::path LoadPath(const fs::path& local, const fs::path& lab, int slot, eStory game);
    void Safe(const fs::path& p);
    Bytes Pack(CPedSaveStructure& player, scm::CScriptVM& vm);
    CPedSaveStructure Unpack(Bytes bytes, scm::CScriptVM* vm = nullptr,
                             eStory expected = eStory::VCS);
    Bytes Read(const fs::path& file);
    void Commit(const fs::path& dir, int slot, const Bytes& bytes, bool replace, eStory game = eStory::VCS);
    void Erase(const fs::path& dir, int slot, eStory game = eStory::VCS);
} // namespace stories::save

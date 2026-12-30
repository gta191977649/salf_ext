#pragma once
#include "Core/Story.h"
#include <compare>
#include <optional>

namespace stories
{
    enum class eElement : u8
    {
        Vehicle, Ped, Player, Weapon, Projectile, Pickup, Building, Dummy, Object
    };

    enum class eChassis : int
    {
        Unknown = -1, Car, Boat, JetSki, Train, Heli, Plane, Bike, Ferry, BMX, Quad, Monster
    };

    struct tElementId
    {
        eStory game;
        eElement kind;
        int source;
        auto operator<=>(const tElementId&) const = default;
    };

    // One store per CWorld. The engine handle includes its pool generation.
    // Weapons use the inventory slot. Active scenery uses the owning dummy
    // handle plus one, leaving zero for independent script objects.
    class CElementStore
    {
    public:
        struct tInstance
        {
            eElement kind;
            int handle;
            int slot = 0;
            auto operator<=>(const tInstance&) const = default;
        };
        struct tLaunch
        {
            eElement owner;
            int handle;
            u32 expires;
        };
        struct tBinding
        {
            tElementId id;
            int native;
            std::optional<tLaunch> launch{};
        };
        explicit CElementStore(eStory game);
        void Bind(tInstance instance, int source, int native, std::optional<tLaunch> launch = {});
        const tBinding* Find(tInstance instance) const;
        std::optional<int> Source(tInstance instance, int native) const;
        void Release(tInstance instance);
        void ReleaseInventory(int actor);
        void Sweep(const std::function<bool(tInstance, const tBinding&)>& live);
        eStory Game() const
        {
            return m_Game;
        }
        static eChassis DecodeChassis(eStory game, int raw);

    private:
        eStory m_Game;
        std::map<tInstance, tBinding> m_Bindings;
    };
} // namespace stories

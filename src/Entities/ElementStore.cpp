#include "Entities/ElementStore.h"

namespace stories
{
    CElementStore::CElementStore(eStory game) : m_Game(game)
    {
    }

    void CElementStore::Bind(tInstance instance, int source, int native, std::optional<tLaunch> launch)
    {
        Require(instance.handle >= 0 && instance.slot >= 0 && native >= 0, "Invalid Stories element binding");
        Require(!launch || (instance.kind == eElement::Projectile && launch->handle >= 0 &&
                            (launch->owner == eElement::Ped || launch->owner == eElement::Vehicle)),
                "Invalid projectile owner");
        m_Bindings.insert_or_assign(instance, tBinding{{m_Game, instance.kind, source}, native, launch});
    }

    const CElementStore::tBinding* CElementStore::Find(tInstance instance) const
    {
        auto it = m_Bindings.find(instance);
        return it == m_Bindings.end() ? nullptr : &it->second;
    }

    std::optional<int> CElementStore::Source(tInstance instance, int native) const
    {
        const auto* binding = Find(instance);
        if (!binding || binding->native != native)
            return std::nullopt;
        return binding->id.source;
    }

    void CElementStore::Release(tInstance instance)
    {
        m_Bindings.erase(instance);
    }

    void CElementStore::ReleaseInventory(int actor)
    {
        auto it = m_Bindings.lower_bound({eElement::Weapon, actor});
        while (it != m_Bindings.end() && it->first.kind == eElement::Weapon && it->first.handle == actor)
            it = m_Bindings.erase(it);
    }

    void CElementStore::Sweep(const std::function<bool(tInstance, const tBinding&)>& live)
    {
        std::erase_if(m_Bindings, [&](const auto& pair) { return !live(pair.first, pair.second); });
    }

    eChassis CElementStore::DecodeChassis(eStory game, int raw)
    {
        if (game == eStory::VCS)
            return raw >= 0 && raw <= 10 ? static_cast<eChassis>(raw) : eChassis::Unknown;
        // SLUS-21423 omits the JetSki entry between Boat and Train.
        constexpr eChassis liberty[] = {eChassis::Car, eChassis::Boat, eChassis::Train, eChassis::Heli,
                                        eChassis::Plane, eChassis::Bike, eChassis::Ferry};
        return unsigned(raw) < std::size(liberty) ? liberty[raw] : eChassis::Unknown;
    }
} // namespace stories

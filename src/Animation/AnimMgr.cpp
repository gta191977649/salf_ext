#include "Animation/AnimMgr.h"
#include "Animation/AnimBlendAssociation.h"
#include "Platform/SA/Addresses.h"
#include <cstring>
#include <set>
#include <sstream>
#include <stdexcept>

namespace stories
{
    namespace
    {
        // SA 1.0 US CAnimBlendAssocGroup. GetAnimation subtracts firstId
        // without checking the array or its range before the blend.
        struct tAssocGroup
        {
            const void* block;
            const void* animations;
            unsigned count, firstId;
            int id;
        };
        static_assert(sizeof(tAssocGroup) == 0x14);

        template <size_t N> bool Matches(const char (&actual)[N], const std::string& expected)
        {
            return expected.size() <= N && _strnicmp(actual, expected.c_str(), N) == 0;
        }
    } // namespace

    void CAnimManager::Load(std::istream& input)
    {
        CAnimManager parsed;
        std::set<std::string> names;
        std::string line;
        int index = 0;
        while (std::getline(input, line))
        {
            std::istringstream row(line);
            int group, id;
            tAssociation assoc{};
            if (!(row >> group >> id >> assoc.flags >> assoc.name) || group < 0 || id < 0)
                throw std::runtime_error("Invalid VCS animation association");
            std::string name, block, extra;
            if (row >> name)
            {
                int ordinal;
                if (!(row >> block >> assoc.clip >> ordinal) || ordinal != index || row >> extra)
                    throw std::runtime_error("Invalid VCS animation style");
                auto& style = parsed.m_Styles.try_emplace(group, tStyle{name, block}).first->second;
                if (style.name != name || style.block != block)
                    throw std::runtime_error("Inconsistent VCS animation group");
                // GATG uses slots 2..6 for walk, back, run, sprint and idle.
                if (id >= 2 && id <= 6)
                    style.movement |= 1u << (id - 2);
            }
            else
                assoc.clip = "v" + std::to_string(id); // Legacy four-column script bank
            if (assoc.clip.size() >= 24 || !names.insert(assoc.clip).second ||
                !parsed.m_Actions[id].emplace(group, std::move(assoc)).second)
                throw std::runtime_error("Duplicate or invalid VCS animation clip");
            ++index;
        }
        if (input.bad() || !index)
            throw std::runtime_error("Missing VCS animation catalog");
        *this = std::move(parsed);
    }

    void CAnimManager::BindStyles(std::span<const CAnimationStyleDescriptor> styles)
    {
        m_ToHost.clear();
        m_ToScript.clear();
        for (const auto& [script, style] : m_Styles)
        {
            if (style.movement != 0x1f)
                continue;
            for (size_t host = 0; host < styles.size(); ++host)
            {
                const auto& def = styles[host];
                if (def.animsCount < 6 || !Matches(def.name, style.name) || !Matches(def.ifpName, style.block))
                    continue;
                m_ToHost.emplace(script, int(host));
                m_ToScript.emplace(int(host), script);
                break;
            }
        }
    }

    std::span<const CAnimationStyleDescriptor> CAnimManager::HostStyles()
    {
        // SALF relocates SA's descriptors before appending the VC bike
        // groups. GetAnimGroupName returns the first field of each record.
        const auto count = *reinterpret_cast<const unsigned*>(sa::addr::AnimAssocGroupCount);
        const auto get = reinterpret_cast<const char*(__cdecl*)(int)>(sa::addr::GetAnimGroupName);
        if (!count)
            return {};
        const auto* first = get(0);
        if (!first || (count > 1 && get(1) != first + sizeof(CAnimationStyleDescriptor)))
            throw std::runtime_error("Invalid host animation descriptor layout");
        return {reinterpret_cast<const CAnimationStyleDescriptor*>(first), count};
    }

    void CAnimManager::BindHostStyles()
    {
        BindStyles(HostStyles());
    }

    int CAnimManager::ToHostMoveGroup(int group) const
    {
        const auto it = m_ToHost.find(group);
        return it == m_ToHost.end() ? -1 : it->second;
    }

    int CAnimManager::ToScriptMoveGroup(int group) const
    {
        if (group == 0) // Base PED block
            return 0;
        const auto it = m_ToScript.find(group);
        return it == m_ToScript.end() ? -1 : it->second;
    }

    bool CAnimManager::IsMoveGroupLoaded(int group)
    {
        const auto count = *reinterpret_cast<const unsigned*>(sa::addr::AnimAssocGroupCount);
        const auto groups = *reinterpret_cast<const tAssocGroup* const*>(sa::addr::AnimAssocGroups);
        if (!groups || unsigned(group) >= count)
            return false;
        const auto& entry = groups[group];
        return entry.animations && entry.firstId == 0 && entry.count >= 6;
    }

    const CAnimManager::tAssociation* CAnimManager::MoveClip(int group, unsigned slot) const
    {
        // SA walk, run, sprint, idle. GATG inserts backwards walk at action 3.
        constexpr int actions[] = {2, 4, 5, 6};
        const auto style = m_Styles.find(group);
        if (style == m_Styles.end() || style->second.movement != 0x1f || slot >= 4)
            return nullptr;
        return Find(group, actions[slot]);
    }

    static void* MoveHierarchy(const CAnimManager::tAssociation* motion)
    {
        if (!motion)
            return nullptr;
        auto block = reinterpret_cast<unsigned char*(__cdecl*)(const char*)>(sa::addr::GetAnimationBlock)("vcposes");
        if (!block || !block[sa::addr::AnimBlockLoaded])
            return nullptr;
        return reinterpret_cast<void*(__cdecl*)(const char*, void*)>(sa::addr::GetAnimation)(motion->clip.c_str(), block);
    }

    bool CAnimManager::HasMoveClips(int group) const
    {
        for (unsigned slot = 0; slot < 4; ++slot)
            if (!MoveHierarchy(MoveClip(group, slot)))
                return false;
        return true;
    }

    void CAnimManager::UpdateMoveClips(void* clump, int group, int host, int restore) const
    {
        // CPed::SetMoveAnim looks up the current association by SA ID. Replace
        // only this clump's movement layer and keep the original blend weights.
        // AddAnimation synchronises steps and references the streamed block.
        if (!clump)
            return;
        const auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, unsigned)>(sa::addr::GetAssociationById);
        for (unsigned slot = 0; slot < 4; ++slot)
        {
            auto current = find(clump, slot);
            if (!current || current->group != host || (current->flags & CAnimBlendAssociation::PARTIAL))
                continue;
            const auto motion = MoveClip(group, slot);
            auto hierarchy = MoveHierarchy(motion);
            if (!hierarchy || (current->hierarchy == hierarchy) != (restore >= 0))
                continue;
            tAssociationState* next;
            if (restore >= 0)
                next = reinterpret_cast<tAssociationState*(__cdecl*)(void*, int, unsigned)>(
                    sa::addr::AddGroupAnimation)(clump, restore, slot);
            else
            {
                // Loop, synchronisation, root velocity and walking flags.
                next = reinterpret_cast<tAssociationState*(__cdecl*)(void*, void*, int)>(
                    sa::addr::AddHierarchyAnimation)(clump, hierarchy, motion->flags & 0x1e2);
            }
            if (!next)
                continue;
            next->group = static_cast<int16_t>(restore >= 0 ? restore : host);
            next->id = static_cast<uint16_t>(slot);
            next->speed = current->speed;
            next->amount = current->amount;
            next->delta = current->delta;
            next->flags |= current->flags & CAnimBlendAssociation::REMOVE_ON_BLEND;
            current->id = 0xffff;
            current->amount = 0.f;
            current->delta = -1.f;
            current->flags |= CAnimBlendAssociation::REMOVE_ON_BLEND;
        }
    }

    const CAnimManager::tVariants* CAnimManager::Variants(int id) const
    {
        const auto it = m_Actions.find(id);
        return it == m_Actions.end() ? nullptr : &it->second;
    }

    const CAnimManager::tAssociation* CAnimManager::Find(int group, int id) const
    {
        if (const auto* variants = Variants(id))
            if (const auto it = variants->find(group); it != variants->end())
                return &it->second;
        return nullptr;
    }
} // namespace stories

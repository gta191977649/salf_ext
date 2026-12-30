#include "Animation/AnimMgr.h"
#include "Animation/AnimBlendAssociation.h"
#include "Platform/SA/Addresses.h"
#include <cstring>
#include <fstream>
#include <vector>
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

    const CAnimManager::tWaitAnimation* CAnimManager::LibertyWait(int state)
    {
        // SLUS-21423 wait states select clips, not animation block indices.
        static const std::map<int, tWaitAnimation> clips{
            {2, {54, "IDLE_HBHB", false}}, {3, {54, "roadcross", false}},
            {16, {54, "IDLE_taxi", false}}, {29, {31, "RIOT_ANGRY", true}}, {31, {54, "bomber", false}},
            {19, {54, "IDLE_chat", true}}, {21, {54, "SEAT_down", false}}, {23, {54, "SEAT_up", false}},
            {24, {54, "SEAT_idle", true}}, {25, {54, "ATM", false}}, {35, {54, "handsup", true}},
            {38, {10, "IDLE_look", false}}, {39, {10, "IDLE_no", false}}, {40, {10, "IDLE_yes", false}},
            {41, {10, "IDLE_chat2", true}}, {42, {10, "IDLE_cough", false}},
            {43, {10, "IDLE_giggle_female", false}}, {44, {10, "IDLE_tough_chat", true}},
            {45, {10, "IDLE_cell_talk", true}}, {48, {15, "JDT2_anxious_talk", true}},
            {49, {15, "JDT2_shrug", false}}, {51, {17, "JDT5_calm_down", false}},
            {52, {17, "JDT5_point", false}}, {53, {18, "JDT6_pickup", false}},
            {72, {49, "VIC2_point_angry", false}}, {73, {50, "VIC3_waft", false}},
            {74, {50, "VIC3_pickup_roll", false}}, {75, {51, "VIC4_carry_box", true}},
            {76, {51, "VIC4_cell_look", false}}, {77, {51, "VIC4_crate_idle", true}},
            {78, {52, "VIC6_cell_angry", false}}, {83, {18, "JDT6_doorknock", false}},
        };
        auto it = clips.find(state);
        return it == clips.end() ? nullptr : &it->second;
    }

    std::string CAnimManager::LibertyBlockName(int block)
    {
        return "lcsifp" + std::to_string(block);
    }

    bool CAnimManager::IsLibertyBlockLoaded(int block)
    {
        const auto name = LibertyBlockName(block);
        auto* entry = reinterpret_cast<unsigned char*(__cdecl*)(const char*)>(
            sa::addr::GetAnimationBlock)(name.c_str());
        return entry && entry[sa::addr::AnimBlockLoaded];
    }

    void CAnimManager::ReleaseLibertyBlock(int state)
    {
        if (auto it = m_LibertyWaitBlocks.find(state); it != m_LibertyWaitBlocks.end())
        {
            // An association may still be playing after the script releases its own reference.
            reinterpret_cast<void(__cdecl*)(int)>(sa::addr::RemoveAnimBlockRefWithoutDelete)(it->second);
            m_LibertyWaitBlocks.erase(it);
        }
    }

    bool CAnimManager::RequestLibertyBlock(const std::filesystem::path& directory, int block, int state)
    {
        const auto name = LibertyBlockName(block);
        if (!IsLibertyBlockLoaded(block))
        {
            // Keep the installed IFP intact. Give the in-memory block a title-specific name
            // so that "ped" and "riot" never replace the existing SA animation groups.
            std::ifstream file(directory / "blocks" / ("lc" + std::to_string(block) + ".ifp"),
                               std::ios::binary | std::ios::ate);
            const auto length = file.tellg();
            if (length < 36 || length > 16 * 1024 * 1024)
                return false;
            std::vector<unsigned char> data(static_cast<size_t>(length));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(data.data()), data.size()) || std::memcmp(data.data(), "ANP3", 4))
                return false;
            auto word = [&](size_t offset)
            {
                uint32_t value;
                std::memcpy(&value, data.data() + offset, 4);
                return value;
            };
            const auto count = word(32);
            if (word(4) != data.size() - 8 || !count || count > 2500)
                return false;
            // Validate compressed tracks and keep only wait animations from the large ped bank.
            size_t input = 36, output = 36;
            uint32_t retained = 0;
            for (unsigned i = 0; i < count; ++i)
            {
                if (data.size() - input < 36 || !std::memchr(data.data() + input, 0, 24))
                    return false;
                const auto start = input;
                const auto tracks = word(input + 24), bytes = word(input + 28);
                if (!tracks || tracks > 128 || word(input + 32) != 1)
                    return false;
                input += 36;
                size_t total = 0;
                for (unsigned j = 0; j < tracks; ++j)
                {
                    if (data.size() - input < 36)
                        return false;
                    const auto type = word(input + 24), frames = word(input + 28);
                    input += 36;
                    if ((type != 3 && type != 4) || !frames || frames > 65535)
                        return false;
                    const size_t size = frames * (type == 3 ? 10 : 16);
                    if (size > data.size() - input)
                        return false;
                    input += size;
                    total += size;
                }
                if (total != bytes)
                    return false;
                if (block == 54)
                {
                    bool used = false;
                    for (int id = 1; id <= 85; ++id)
                        if (auto* anim = LibertyWait(id); anim && anim->block == block &&
                            !_stricmp(anim->clip, reinterpret_cast<const char*>(data.data() + start)))
                            used = true;
                    if (!used)
                        continue;
                }
                std::memmove(data.data() + output, data.data() + start, input - start);
                output += input - start;
                ++retained;
            }
            if (input != data.size() || !retained || *reinterpret_cast<unsigned*>(sa::addr::NumAnimBlocks) >= 180 ||
                *reinterpret_cast<unsigned*>(sa::addr::NumAnimations) > 2500 - retained)
                return false;
            const uint32_t size = output - 8;
            std::memcpy(data.data() + 4, &size, 4);
            std::memset(data.data() + 8, 0, 24);
            std::memcpy(data.data() + 8, name.data(), name.size());
            std::memcpy(data.data() + 32, &retained, 4);
            struct
            {
                void* data;
                unsigned size;
            } buffer{data.data(), unsigned(output)};
            auto stream = reinterpret_cast<void*(__cdecl*)(int, int, void*)>(sa::addr::StreamOpen)(3, 1, &buffer);
            if (!stream)
                return false;
            reinterpret_cast<void(__cdecl*)(void*, bool, const char (*)[32])>(sa::addr::LoadAnimFile)(stream, true, nullptr);
            reinterpret_cast<int(__cdecl*)(void*, void*)>(sa::addr::StreamClose)(stream, nullptr);
            if (!IsLibertyBlockLoaded(block))
                return false;
        }
        if (state && !m_LibertyWaitBlocks.contains(state))
        {
            auto index = reinterpret_cast<int(__cdecl*)(const char*)>(sa::addr::GetAnimationBlockIndex)(name.c_str());
            if (index < 0)
                return false;
            reinterpret_cast<void(__cdecl*)(int)>(sa::addr::AddAnimBlockRef)(index);
            m_LibertyWaitBlocks.emplace(state, index);
        }
        return true;
    }
} // namespace stories

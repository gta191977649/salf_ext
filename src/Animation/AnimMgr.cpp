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
        // LCS AssocGroupId, ordered as SA walk, run, sprint and idle.
        // SA has separate road-crossing and start slots. Keep those tasks native.
        struct tLibertyMovement
        {
            int group;
            const char* clips[4];
        };
        constexpr tLibertyMovement LibertyMovements[] = {
            {32, {"WALK_rocket", "run_rocket", "sprint_rocket", "IDLE_ROCKET"}},
            {34, {"WALK_armed", "run_armed", "playersprint_armed", "IDLE_armed"}},
            {36, {"WALK_AIcsaw", "run_AIcsaw", "run_AIcsaw", "IDLE_csaw"}},
            {52, {"run_fatold", "woman_runpanic", "woman_runpanic", "IDLE_stance"}},
        };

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

    const char* CAnimManager::LibertyMoveClip(int group, unsigned slot)
    {
        for (const auto& movement : LibertyMovements)
            if (movement.group == group && slot < 4)
                return movement.clips[slot];
        return nullptr;
    }

    static void* MoveHierarchy(const CAnimManager::tAssociation* motion, const char* libertyClip)
    {
        if (!motion && !libertyClip)
            return nullptr;
        auto block = reinterpret_cast<unsigned char*(__cdecl*)(const char*)>(sa::addr::GetAnimationBlock)(
            libertyClip ? "lcsifp54" : "vcposes");
        if (!block || !block[sa::addr::AnimBlockLoaded])
            return nullptr;
        return reinterpret_cast<void*(__cdecl*)(const char*, void*)>(sa::addr::GetAnimation)(
            libertyClip ? libertyClip : motion->clip.c_str(), block);
    }

    bool CAnimManager::HasMoveClips(int group, bool liberty) const
    {
        for (unsigned slot = 0; slot < 4; ++slot)
            if (!MoveHierarchy(liberty ? nullptr : MoveClip(group, slot), liberty ? LibertyMoveClip(group, slot) : nullptr))
                return false;
        return true;
    }

    unsigned CAnimManager::UpdateMoveClips(void* clump, int group, int host, bool liberty, int restore) const
    {
        // CPed::SetMoveAnim looks up the current association by SA ID. Replace
        // only this clump's movement layer and keep the original blend weights.
        // AddAnimation synchronises steps and references the streamed block.
        if (!clump)
            return 0;
        unsigned replaced = 0;
        const auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, unsigned)>(sa::addr::GetAssociationById);
        for (unsigned slot = 0; slot < 4; ++slot)
        {
            auto current = find(clump, slot);
            if (!current || current->group != host || (current->flags & CAnimBlendAssociation::PARTIAL))
                continue;
            const auto motion = liberty ? nullptr : MoveClip(group, slot);
            auto hierarchy = MoveHierarchy(motion, liberty ? LibertyMoveClip(group, slot) : nullptr);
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
                    sa::addr::AddHierarchyAnimation)(clump, hierarchy, (liberty ? current->flags : motion->flags) & 0x1e2);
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
            replaced |= 1u << slot;
        }
        return replaced;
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
            {8, {54, "IDLE_HBHB", false}}, {9, {54, "HIT_wall", false}}, {10, {54, "turn_180", false}},
            {11, {54, "HIT_wall", false}}, {12, {54, "IDLE_tired", true}}, {13, {54, "IDLE_HBHB", false}},
            {14, {54, "DUCK_down", false}}, {15, {54, "handscower", true}}, {16, {54, "IDLE_taxi", false}},
            {17, {54, "handsup", true}}, {18, {54, "handscower", true}},
            {19, {54, "IDLE_chat", true}}, {21, {54, "SEAT_down", false}}, {23, {54, "SEAT_up", false}},
            {24, {54, "SEAT_idle", true}}, {25, {54, "ATM", false}}, {29, {31, "RIOT_ANGRY", true}},
            {31, {54, "bomber", false}}, {33, {54, "KICK_floor", false}}, {35, {54, "handsup", true}},
            {36, {27, "MPNote", false}}, {37, {27, "MPNoteloop", true}},
            {38, {10, "IDLE_look", false}}, {39, {10, "IDLE_no", false}}, {40, {10, "IDLE_yes", false}},
            {41, {10, "IDLE_chat2", true}}, {42, {10, "IDLE_cough", false}},
            {43, {10, "IDLE_giggle_female", false}}, {44, {10, "IDLE_tough_chat", true}},
            {45, {10, "IDLE_cell_talk", true}}, {46, {11, "DONH2_camera", false}},
            {47, {12, "DONH3_happy", false}}, {48, {15, "JDT2_anxious_talk", true}},
            {49, {15, "JDT2_shrug", false}}, {50, {16, "JDT4_dildo_talk", true}},
            {51, {17, "JDT5_calm_down", false}},
            {52, {17, "JDT5_point", false}}, {53, {18, "JDT6_pickup", false}},
            {54, {23, "MAR1_skirt", false}}, {55, {24, "MAR2_cell_answer", false}},
            {56, {24, "MAR2_cell_end", false}}, {57, {24, "MAR2_cell_talk", true}},
            {58, {24, "MAR2_foot_tap", true}}, {59, {25, "MAR3_hoochy", true}},
            {60, {25, "MAR3_note_idle", true}}, {61, {25, "MAR3_note_pick", false}},
            {62, {33, "SAL1_briefcase_down", false}}, {63, {34, "SAL2_idle_seated", true}},
            {64, {34, "SAL2_seat_to_stand", false}}, {65, {35, "SAL3_seated_talk", true}},
            {66, {35, "SAL3_seated_idle", true}}, {67, {36, "SAL4_dustdown", false}},
            {68, {36, "SAL4_girlrun", true}}, {69, {37, "SAL6_angry_seated", true}},
            {70, {37, "SAL6_idle_seated", true}}, {71, {38, "SAL7_lookout", false}},
            {72, {49, "VIC2_point_angry", false}}, {73, {50, "VIC3_waft", false}},
            {74, {50, "VIC3_pickup_roll", false}}, {75, {51, "VIC4_carry_box", true}},
            {76, {51, "VIC4_cell_look", false}}, {77, {51, "VIC4_crate_idle", true}},
            {78, {52, "VIC6_cell_angry", false}}, {79, {46, "tourist3", false}},
            {80, {46, "tourist2", false}}, {81, {46, "tourist1", false}}, {82, {22, "MAC2_plead", true}},
            {83, {18, "JDT6_doorknock", false}}, {84, {35, "SAL3_sit_down", false}},
            {85, {53, "VIC7_prod_with_foot", false}},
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
            // Validate compressed tracks and retain only wait and movement clips from the large ped bank.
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
                    const auto* name = reinterpret_cast<const char*>(data.data() + start);
                    bool used = !_stricmp(name, "TRAIN_getin") || !_stricmp(name, "TRAIN_getout");
                    for (const auto& movement : LibertyMovements)
                        for (const auto* clip : movement.clips)
                            if (!_stricmp(clip, name))
                                used = true;
                    for (int id = 1; id <= 85; ++id)
                        if (auto* anim = LibertyWait(id); anim && anim->block == block &&
                            !_stricmp(anim->clip, name))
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

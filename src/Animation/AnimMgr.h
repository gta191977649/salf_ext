#pragma once
#include <cstdint>
#include <filesystem>
#include <istream>
#include <map>
#include <span>
#include <string>

namespace stories
{
    // VCSPC AnimMgr.h and SA 1.0 US AnimAssocDefinition, x86.
    struct tAnimationStyleData
    {
        int animId, flags;
    };

    struct CAnimationStyleDescriptor
    {
        char name[16], ifpName[16];
        int model;
        unsigned animsCount;
        const char* const* names;
        const tAnimationStyleData* data;
    };
    static_assert(sizeof(CAnimationStyleDescriptor) == 0x30);

    class CAnimManager
    {
    public:
        struct tAssociation
        {
            int flags;
            std::string name, clip;
        };
        using tVariants = std::map<int, tAssociation>;

        struct tWaitAnimation
        {
            int block;
            const char* clip;
            bool loop;
        };
        static const tWaitAnimation* LibertyWait(int state);
        static std::string LibertyBlockName(int block);
        static bool IsLibertyBlockLoaded(int block);
        bool RequestLibertyBlock(const std::filesystem::path& directory, int block, int state);
        void ReleaseLibertyBlock(int state);
        void Load(std::istream& input);
        void BindStyles(std::span<const CAnimationStyleDescriptor> styles);
        static std::span<const CAnimationStyleDescriptor> HostStyles();
        void BindHostStyles();
        int ToHostMoveGroup(int group) const;
        int ToScriptMoveGroup(int group) const;
        static bool IsMoveGroupLoaded(int group);
        const tAssociation* MoveClip(int group, unsigned slot) const;
        static const char* LibertyMoveClip(int group, unsigned slot);
        bool HasMoveClips(int group, bool liberty) const;
        unsigned UpdateMoveClips(void* clump, int group, int host, bool liberty, int restore = -1) const;
        const tAssociation* Find(int group, int id) const;
        const tVariants* Variants(int id) const;
        const auto& Associations() const { return m_Actions; }

    private:
        struct tStyle
        {
            std::string name, block;
            unsigned movement = 0;
        };
        std::map<int, int> m_LibertyWaitBlocks;
        std::map<int, tVariants> m_Actions;
        std::map<int, tStyle> m_Styles;
        std::map<int, int> m_ToHost, m_ToScript;
    };
} // namespace stories

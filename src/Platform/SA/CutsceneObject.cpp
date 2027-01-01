#include "Platform/SA/CutsceneObject.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/PedRender.h"

namespace stories::sa
{
    namespace
    {
        // RenderWare 3.7, x86. Only the fields up to the last accessed member are described.
        struct tMatrix
        {
            CVector right;
            u32 flags;
            CVector up;
            u32 pad1;
            CVector at;
            u32 pad2;
            CVector position;
            u32 pad3;
        };
        struct tFrame
        {
            u32 object;
            tFrame* parent;
            void* dirty[2];
            tMatrix local, world;
            void* objects[2];
            tFrame *child, *next, *root;
        };
        struct tNodeInfo
        {
            int id, index, flags;
            tFrame* frame;
        };
        struct tHierarchy
        {
            int flags, count;
            tMatrix* matrices;
            void* allocation;
            tNodeInfo* info;
        };
        static_assert(sizeof(tMatrix) == 64 && offsetof(tFrame, local) == 16 && offsetof(tFrame, child) == 152);
        static_assert(sizeof(tNodeInfo) == 16 && offsetof(tHierarchy, info) == 16);

        void __cdecl Collect(tFrame* frame, std::vector<tFrame*>& frames)
        {
            Require(frame && frames.size() < 512, "Invalid cutscene frame tree");
            frames.push_back(frame);
            for (auto* child = frame->child; child; child = child->next)
                Collect(child, frames);
        }
        void* __cdecl BindSkin(void* atomic, void* data)
        {
            auto* geometry = static_cast<void**>(atomic)[6];
            if (geometry && reinterpret_cast<void*(__cdecl*)(void*)>(addr::RpSkinGeometryGetSkin)(geometry))
                reinterpret_cast<void*(__cdecl*)(void*, void*)>(addr::RpSkinAtomicSetHAnimHierarchy)(atomic, data);
            return atomic;
        }
        void Rotate(tMatrix& m, const std::array<float, 4>& rotation)
        {
            const auto [x, y, z, w] = rotation;
            m.right = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)};
            m.up = {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)};
            m.at = {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)};
            m.flags = 3;
        }
    } // namespace

    void CCutsceneObject::Load(Bytes& model, Bytes& texture, const CCutsceneData::tTracks& tracks, CVector origin,
                               std::ostream& log)
    {
        Require(!tracks.empty(), "Missing cast tracks");
        CClump::Load(model, texture);
        m_Origin = origin;
        std::vector<tFrame*> frames;
        Collect(static_cast<tFrame*>(m_pRoot), frames);
        std::map<int, tFrame*> tags;
        std::map<std::string, tFrame*> names;
        for (auto* frame : frames)
        {
            if (auto* h = reinterpret_cast<void*(__cdecl*)(void*)>(addr::RpHAnimFrameGetHierarchy)(frame))
                m_pHierarchy = h;
            const int tag = reinterpret_cast<int(__cdecl*)(void*)>(addr::RpHAnimFrameGetID)(frame);
            if (tag >= 0 && frame != m_pRoot)
                tags[tag] = frame;
            if (auto name = reinterpret_cast<const char*(__cdecl*)(void*)>(addr::GetFrameNodeName)(frame);
                name && *name)
                names[name] = frame;
        }
        if (auto* h = static_cast<tHierarchy*>(m_pHierarchy))
        {
            Require(h->count > 0 && h->count <= 512 && h->matrices && h->info, "Invalid cast hierarchy");
            for (int i = 0; i < h->count; ++i)
            {
                Require(tags.contains(h->info[i].id), "Unbound skin matrix");
                m_Bones.push_back(tags.at(h->info[i].id));
            }
            h->flags &= ~0x4000;
            reinterpret_cast<void*(__cdecl*)(void*, decltype(&BindSkin), void*)>(addr::RpClumpForAllAtomics)(
                m_pClump, BindSkin, h);
        }
        const bool rigid = !m_pHierarchy && frames.size() == 2 && names.size() == 1 &&
                           names.begin()->second == frames[1] &&
                           CCutsceneData::MatchesRigidClump(tracks, names.begin()->first);
        for (auto& track : tracks)
        {
            tFrame* frame = nullptr;
            if (track.tag >= 0 && tags.contains(track.tag))
                frame = tags.at(track.tag);
            else
                for (auto& [name, node] : names)
                    if (!_stricmp(name.c_str(), track.name.c_str()))
                    {
                        frame = node;
                        break;
                    }
            if (!frame && !m_pHierarchy && frames.size() == 3 && names.size() == 2 && &track == &tracks.back() &&
                m_Bindings.size() == 1 && m_Bindings.front().frame == frames[1] && frames[2]->parent == frames[1])
            {
                for (const auto& [name, node] : names)
                    if (node == frames[2] && CCutsceneData::MatchesRigidChild(tracks, name))
                        frame = node;
            }
            if (!frame && rigid)
            {
                if (&track != &tracks.front())
                {
                    log << "CAST absent rigid part=" << track.name << "\n";
                    continue;
                }
                frame = frames.front();
            }
            if (!frame)
            {
                log << "CAST unmapped name=" << track.name << " tag=" << track.tag << "\n" << std::flush;
                // Biped end effectors are not present on every skin and carry no weights.
                auto name = track.name;
                for (auto& c : name)
                    if (c >= 'A' && c <= 'Z')
                        c += 'a' - 'A';
                Require(track.tag < 0 && name.find("nub") != std::string::npos,
                        "Unbound cast track " + track.name);
                continue;
            }
            m_Bindings.push_back({frame, &track, frame->local.position});
        }
        Require(!m_Bindings.empty() && m_Bindings.front().track->translated, "Missing root motion");
        log << "CAST bound=" << m_Bindings.size() << " tracks=" << tracks.size() << " skin=" << m_Bones.size()
            << "\n"
            << std::flush;
        Update(0);
    }

    void CCutsceneObject::Render() const
    {
        host::CPedCullMode cull;
        // This clump is outside CRenderer's entity pass. Apply the original
        // per-frame actor lamps, preserving both RW colours and light flags.
        const auto ambient = *reinterpret_cast<u8**>(addr::AmbientLight);
        const auto direct = *reinterpret_cast<u8**>(addr::DirectionalLight);
        if (!ambient || !direct)
            return CClump::Render();
        const auto set = reinterpret_cast<void*(__cdecl*)(void*, const void*)>(addr::LightSetColor);
        std::array<float, 4> oldAmbient, oldDirect;
        memcpy(oldAmbient.data(), ambient + 24, 16);
        memcpy(oldDirect.data(), direct + 24, 16);
        const auto flags = direct[2];
        set(ambient, reinterpret_cast<const void*>(addr::PedLightColour));
        set(direct, reinterpret_cast<const void*>(addr::DirectionalLightColour));
        direct[2] = 1;
        CClump::Render();
        direct[2] = flags;
        set(ambient, oldAmbient.data());
        set(direct, oldDirect.data());
    }
    void CCutsceneObject::Update(float seconds)
    {
        auto* root = static_cast<tFrame*>(m_pRoot);
        for (auto& binding : m_Bindings)
        {
            auto* frame = static_cast<tFrame*>(binding.frame);
            auto sample = binding.track->Sample(seconds);
            Rotate(frame->local, sample.rotation);
            const bool extract = &binding == &m_Bindings.front();
            frame->local.position =
                binding.track->LocalPosition(sample, binding.resetPosition, m_pHierarchy != nullptr, extract);
            if (extract)
            {
                // For a merged rigid clump the sampled rotation is already
                // on the clump root. Extract translation exactly once.
                if (frame == root)
                    root->local.position = m_Origin + sample.position;
                else
                    root->local = {{1, 0, 0}, 3, {0, 1, 0}, 0, {0, 0, 1}, 0, m_Origin + sample.position, 0};
            }
        }
        reinterpret_cast<void*(__cdecl*)(void*)>(addr::RwFrameUpdateObjects)(root);
        reinterpret_cast<void*(__cdecl*)(void*)>(addr::RwFrameGetLTM)(root);
        auto* hierarchy = static_cast<tHierarchy*>(m_pHierarchy);
        for (size_t i = 0; i < m_Bones.size(); ++i)
            hierarchy->matrices[i] = static_cast<tFrame*>(m_Bones[i])->world;
    }
} // namespace stories::sa

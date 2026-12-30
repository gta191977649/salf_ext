#include "Platform/SA/PedRender.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Renderer/PedLighting.h"

namespace stories::host
{
    CPedCullMode::CPedCullMode()
    {
        const auto engine = *reinterpret_cast<const uintptr_t*>(sa::addr::RwEngineInstance);
        if (!engine)
            return;
        const auto get = *reinterpret_cast<int(__cdecl* const*)(int, void*)>(engine + 0x24);
        const auto set = *reinterpret_cast<int(__cdecl* const*)(int, unsigned)>(engine + 0x20);
        constexpr int CullMode = 20;
        constexpr unsigned CullNone = 1;
        if (get(CullMode, &m_nPrevious) && m_nPrevious != CullNone && set(CullMode, CullNone))
            m_Set = set;
    }
    CPedCullMode::~CPedCullMode()
    {
        if (m_Set)
            m_Set(20, m_nPrevious);
    }

    namespace
    {
        // SA 1.0 US. The other call in CPed::Render belongs to vision effects.
        constexpr uintptr_t PedBodyCall = 0x5E780A, EntityRender = 0x534310;
        constexpr uintptr_t AmbientLight = 0xC886E8, ExtraLights = 0xC886F0, ExtraCount = 0xC88708;
        constexpr unsigned PhysicalFlags = 0x40, RenderScorched = 0x20000000;

        constexpr uintptr_t GetPedRef = 0x54FF60;
        // SA 1.0 US RpGeometry::matList, RpMaterial::color and RpAtomic::geometry.
        struct tMaterialList
        {
            u8** entries;
            int count, capacity;
        };
        static_assert(sizeof(tMaterialList) == 12);

        // Instanced actors can share an RpGeometry. Scope the palette to the
        // body draw so neither a sibling nor a later pass inherits its colours.
        class CPedPalette
        {
            struct tRestore
            {
                u32* address;
                u32 rgba;
            };
            std::array<tRestore, 64> m_Saved;
            int m_nChanged = 0;

        public:
            void Apply(CWorld& world, u8* ped)
            {
                const int handle = reinterpret_cast<int(__cdecl*)(void*)>(GetPedRef)(ped);
                const auto& states = world.m_Peds.m_State;
                auto state = states.find(handle);
                if (state == states.end() || !state->second.colourSet)
                    return;
                const int model = *reinterpret_cast<uint16_t*>(ped + 0x22);
                const auto& palette = world.m_ModelInfo.m_Colours;
                auto src = palette.find({model, 0}), dst = palette.find({model, int(state->second.colourSet)});
                void* clump = *reinterpret_cast<void**>(ped + 0x18);
                if (!clump || src == palette.end() || dst == palette.end())
                    return;
                auto atom = reinterpret_cast<u8*(__cdecl*)(void*)>(sa::addr::GetFirstAtomic)(clump);
                auto geometry = atom ? *reinterpret_cast<u8**>(atom + 24) : nullptr;
                if (!geometry)
                    return;
                const auto& list = *reinterpret_cast<tMaterialList*>(geometry + 0x20);
                if (!list.entries || list.count > list.capacity || list.count > int(m_Saved.size()))
                    return;
                for (int i = 0; i < list.count; ++i)
                {
                    if (!list.entries[i])
                        continue;
                    auto rgba = reinterpret_cast<u32*>(list.entries[i] + 4);
                    auto slot = std::find(src->second.begin(), src->second.end(), *rgba & 0xffffff);
                    if (slot == src->second.end())
                        continue;
                    const auto value = (*rgba & 0xff000000) | dst->second[slot - src->second.begin()];
                    if (value != *rgba)
                    {
                        m_Saved[m_nChanged++] = {rgba, *rgba};
                        *rgba = value;
                    }
                }
                static bool reported = false;
                if (m_nChanged && !reported)
                {
                    reported = true;
                    LogLine("PED_PALETTE model=%d set=%u changed=%d", model, state->second.colourSet, m_nChanged);
                }
            }
            ~CPedPalette()
            {
                while (m_nChanged)
                {
                    const auto& saved = m_Saved[--m_nChanged];
                    *saved.address = saved.rgba;
                }
            }
        };

        using Colour = CPedLighting::Colour;
        using RenderFn = void(__thiscall*)(void*);
        using SetColourFn = void*(__cdecl*)(void*, const float*);
        RenderFn renderBody;
        constexpr uintptr_t OccupantRangeCall = 0x5E7774, IsPlayer = 0x5DF8F0;
        using IsPlayerFn = bool(__thiscall*)(void*);
        IsPlayerFn isPlayer;

        // SLUS 0x41DCE8 toggles bit 14. At 0x2013AC this skips only the
        // occupant distance test, after the regular visibility checks.
        bool __fastcall SkipOccupantRange(void* ped)
        {
            if (isPlayer(ped))
                return true;
            if (!booted || !selected)
                return false;
            const auto& game = Current();
            if (!game || game->m_bStopped || !game->m_pWorld)
                return false;
            const auto& states = game->m_pWorld->m_Peds.m_State;
            const int handle = reinterpret_cast<int(__cdecl*)(void*)>(GetPedRef)(ped);
            const auto it = states.find(handle);
            return it != states.end() && (it->second.pedFlags[2] & (1ull << 14));
        }

        // RpLight begins with RwObjectHasFrame and radius. RpLightSetColor
        // also updates RenderWare's monochrome flag, including on restore.
        struct tLightPrefix
        {
            std::byte m_Object[20];
            float m_fRadius;
            Colour m_Colour;
        };
        static_assert(sizeof(void*) == 4 && offsetof(tLightPrefix, m_Colour) == 0x18 && sizeof(Colour) == 16);

        class CPlayerLights
        {
        public:
            bool Apply()
            {
                const auto count = *reinterpret_cast<const unsigned*>(ExtraCount);
                if (count > CPedLighting::MaxExtraLights)
                    return false;
                m_pAmbient = *reinterpret_cast<tLightPrefix**>(AmbientLight);
                m_pDirectional = *reinterpret_cast<tLightPrefix**>(sa::addr::DirectionalLight);
                if (!m_pAmbient || !m_pDirectional)
                    return false;
                m_Saved.m_Ambient = m_pAmbient->m_Colour;
                m_Saved.m_Directional = m_pDirectional->m_Colour;
                for (unsigned i = 0; i < count; ++i)
                {
                    m_aExtra[i] = reinterpret_cast<tLightPrefix**>(ExtraLights)[i];
                    if (!m_aExtra[i])
                        return false;
                    m_Saved.m_Extra[i] = m_aExtra[i]->m_Colour;
                }
                auto adjusted = m_Saved;
                if (!CPedLighting::Prepare(adjusted, count))
                    return false;
                m_nCount = count;
                m_bApplied = true;
                Set(adjusted);
                return true;
            }

            ~CPlayerLights()
            {
                if (m_bApplied)
                    Set(m_Saved);
            }

        private:
            tLightPrefix *m_pAmbient = nullptr, *m_pDirectional = nullptr;
            std::array<tLightPrefix*, CPedLighting::MaxExtraLights> m_aExtra{};
            CPedLighting::tLights m_Saved{};
            unsigned m_nCount = 0;
            bool m_bApplied = false;

            void Set(const CPedLighting::tLights& lights) const
            {
                const auto set = reinterpret_cast<SetColourFn>(sa::addr::LightSetColor);
                set(m_pAmbient, lights.m_Ambient.data());
                set(m_pDirectional, lights.m_Directional.data());
                for (unsigned i = 0; i < m_nCount; ++i)
                    set(m_aExtra[i], lights.m_Extra[i].data());
            }
        };

        void __fastcall RenderPedBody(void* ped)
        {
            if (booted && lcsSelected && ped)
            {
                const auto& game = Current();
                const int model =
                    *reinterpret_cast<const uint16_t*>(static_cast<const u8*>(ped) + sa::addr::EntityModelOffset);
                if (game && game->m_pWorld && game->m_pWorld->m_ModelInfo.IsTwoSidedPed(model))
                {
                    CPedCullMode cull;
                    return renderBody(ped);
                }
            }
            if (!booted || !selected || !ped || *reinterpret_cast<const bool*>(sa::addr::MenuActive) ||
                (*reinterpret_cast<const u32*>(static_cast<const u8*>(ped) + PhysicalFlags) & RenderScorched))
                return renderBody(ped);

            const auto& game = Current();
            if (!game || !game->m_pWorld || game->m_bStopped || !game->m_pWorld->m_Weather.m_bUpdated ||
                game->m_pWorld->m_Weather.m_Graphics.m_Buildings == eVisualStyle::SaPC)
                return renderBody(ped);

            CPedPalette palette;
            palette.Apply(*game->m_pWorld, static_cast<u8*>(ped));
            if (ped != *reinterpret_cast<void**>(sa::addr::PlayerPed))
                return renderBody(ped);

            // The active lamps contain the VCS timecycle, host brightness,
            // per-entity shadow attenuation and local light selection.
            CPlayerLights lights;
            static bool reported = false;
            if (lights.Apply() && !reported)
            {
                LogLine("PED_LIGHTING player=1 ambient=GS local_limit=3 skin=RW");
                reported = true;
            }
            renderBody(ped);
        }
    } // namespace

    void ResolvePedPose(void* ped, void* clump, bool firstAttachment)
    {
        // SA 1.0 US, RpAnimBlendClumpGetData and CAnimBlendClumpData.
        // An offscreen tick can advance just the root, leaving the other
        // interpolator slots uninitialised until the first full evaluation.
        constexpr uintptr_t AnimBlendPluginOffset = 0xB5F878;
        struct tClumpData
        {
            void* first;
            void* last;
            int count;
            float* movement;
            const u8* root;
        };
        static_assert(offsetof(tClumpData, root) == 0x10);
        const auto offset = *reinterpret_cast<const int*>(AnimBlendPluginOffset);
        if (offset < 0)
            return;
        const auto data = *reinterpret_cast<tClumpData**>(static_cast<u8*>(clump) + offset);
        constexpr u8 HasZVelocity = 0x10, NeedsKeyFrameUpdate = 0x20;
        // CREATE_CHAR can be followed by ATTACH_OBJECT_TO_CHAR in the same
        // tick. Before the first animation update the interpolator still
        // contains keyframe pointers and the offscreen flag is clear.
        if (!data || !data->first || !data->root || (!firstAttachment && !(*data->root & NeedsKeyFrameUpdate)))
            return;

        // Resample the existing clock, preserving the translation already
        // extracted for this physics tick. Regular peds only store XY.
        const size_t axes = (*data->root & HasZVelocity) ? 3 : 2;
        float* shift = data->movement;
        float saved[3]{};
        if (shift)
            std::copy_n(shift, axes, saved);
        reinterpret_cast<void(__cdecl*)(void*, float, bool)>(sa::addr::RpAnimBlendClumpUpdateAnimations)(
            clump, 0.f, true);
        if (shift)
            std::copy_n(saved, axes, shift);
        reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::UpdateRpHAnim)(ped);
    }

    bool StartPedFadeIn(int handle)
    {
        // Use SA's population spawn path. Visibility and collision flags are independent.
        constexpr uintptr_t SetClumpAlpha = sa::addr::SetClumpAlpha;
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(handle);
        auto clump = ped ? *reinterpret_cast<void**>(ped + 0x18) : nullptr;
        if (!clump)
            return false;
        reinterpret_cast<void(__cdecl*)(void*, int)>(SetClumpAlpha)(clump, 0);
        return true;
    }

    void InstallPedRender()
    {
        renderBody = reinterpret_cast<RenderFn>(OriginalCall(PedBodyCall, EntityRender));
        isPlayer = reinterpret_cast<IsPlayerFn>(OriginalCall(OccupantRangeCall, IsPlayer));
        Branch(OccupantRangeCall, uintptr_t(&SkipOccupantRange), 0xE8);
        Branch(PedBodyCall, uintptr_t(&RenderPedBody), 0xE8);
    }
} // namespace stories::host

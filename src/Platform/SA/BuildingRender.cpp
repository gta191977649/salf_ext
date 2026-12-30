#include "Core/GameResources.h"
#include "Platform/SA/BuildingRender.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SA/Addresses.h"
#include <unordered_map>
#include <unordered_set>
#include "Platform/SA/MeshRender.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Renderer/CustomBuildingRenderer.h"

namespace stories::host
{
    namespace
    {
        using namespace mesh;
        // SA 1.0 US checks the pipeline before replacing the DFF's named frame.
        constexpr uintptr_t CheckAtomic = 0x4C43CD, IsBuilding = 0x5D7F40, FrameNodeName = 0x72FB30;
        constexpr uintptr_t BuildingMeshCall = 0x5D7A41, DayNightMeshCall = 0x5D66F1;
        using CheckFn = int(__cdecl*)(uintptr_t);
        CheckFn checkAtomic;
        DrawFn drawMesh, drawDayNight;
        CCustomBuildingRenderer renderer;
        bool reported;

        // SA 1.0 US RpGeometry and the native ExtraVertColour plugin. Day and
        // night belong to the geometry, while each clone has its own pipeline.
        using tColour = std::array<u8, 4>;
        struct tTriangle
        {
            uint16_t vertex[3], material;
        };
        struct tGeometry
        {
            u8 object[8];
            u32 flags;
            uint16_t locked, references;
            int triangles, vertices, morphs, uvSets;
            tMaterial** materials;
            int materialCount, capacity;
            tTriangle* faces;
            tColour* prelight;
            void* uv[8];
            void* mesh;
            void* resource;
        };
        struct tExtraColours
        {
            tColour *night, *day;
            float balance;
        };
        static_assert(offsetof(tGeometry, prelight) == 0x30 && offsetof(tGeometry, resource) == 0x58);
        static_assert(sizeof(tExtraColours) == 12 && sizeof(tTriangle) == 8);

        constexpr uintptr_t RegisterCall = 0x72FBE3, RegisterPlugin = 0x74BDA0;
        constexpr uintptr_t ExtraOffset = 0x8D12BC, SetupDayNight = 0x5D71C0, SetupPlain = 0x5D7E50;
        constexpr uintptr_t UpdateDayNight = 0x5D7200, Allocate = 0x72F420, Release = 0x72F430;
        constexpr uintptr_t FreeEntry = 0x807DE0, UnlockDayNight = 0x5D6CFB;
        using UnlockFn = tGeometry*(__cdecl*)(tGeometry*);
        UnlockFn unlock;
        using ObjectFn = void*(__cdecl*)(void*, int, int);
        using CopyFn = void*(__cdecl*)(void*, const void*, int, int);
        using RegisterFn = int(__cdecl*)(int, u32, ObjectFn, ObjectFn, CopyFn);
        RegisterFn registerPlugin;
        ObjectFn destroyAtomic;
        CopyFn copyAtomic;
        bool tracking, dayNight, adaptDay;
        struct tSector
        {
            unsigned references = 0;
            u32 usage = 0;
            bool additive = false;
            std::vector<tColour> original;
            std::vector<tMaterial*> materials;
        };
        std::unordered_map<uintptr_t, tGeometry*> buildings;
        std::unordered_map<tGeometry*, tSector> sectors;
        std::unordered_map<const tMaterial*, tBuildingSampler> samplers;

        void Track(uintptr_t atomic, tGeometry* geo)
        {
            if (!buildings.emplace(atomic, geo).second)
                return;
            auto& sector = sectors[geo];
            if (!sector.references++)
                sector.usage = reinterpret_cast<u32(__cdecl*)(tGeometry*)>(0x7588D0)(geo);
        }

        void* __cdecl Destroy(void* object, int offset, int size)
        {
            if (const auto it = buildings.find(uintptr_t(object)); it != buildings.end())
            {
                const auto sector = sectors.find(it->second);
                if (!--sector->second.references)
                {
                    for (auto* material : sector->second.materials)
                        samplers.erase(material);
                    sectors.erase(sector);
                }
                buildings.erase(it);
            }
            return destroyAtomic ? destroyAtomic(object, offset, size) : object;
        }

        void* __cdecl Copy(void* dest, const void* source, int offset, int size)
        {
            auto* result = copyAtomic(dest, source, offset, size);
            const auto it = buildings.find(uintptr_t(source));
            if (result && it != buildings.end())
                Track(uintptr_t(dest), it->second);
            return result;
        }

        // Chain the existing pipeline ID callbacks without changing the plugin
        // size, stream format or allocation of unrelated RenderWare objects.
        int __cdecl Register(int size, u32 id, ObjectFn ctor, ObjectFn dtor, CopyFn copy)
        {
            if (id != 0x253F2F3 || !copy)
                return registerPlugin(size, id, ctor, dtor, copy);
            destroyAtomic = dtor;
            copyAtomic = copy;
            const int offset = registerPlugin(size, id, ctor, Destroy, Copy);
            tracking = offset >= 0;
            return offset;
        }

        tExtraColours& Colours(tGeometry* geo)
        {
            return *reinterpret_cast<tExtraColours*>(uintptr_t(geo) + *reinterpret_cast<const int*>(ExtraOffset));
        }

        tGeometry* __cdecl FinishDayNight(tGeometry* geo)
        {
            // At intermediate balances SA's x87 truncation can turn two identical
            // 255 alpha inputs into 254. Restore the original coverage while SA
            // still holds its prelight lock. Authored DN models are never tracked.
            if (dayNight && sectors.contains(geo))
            {
                const auto& colours = Colours(geo);
                if (colours.day && colours.balance > 0.f && colours.balance < 1.f)
                    for (int i = 0; i < geo->vertices; ++i)
                        geo->prelight[i][3] = colours.day[i][3];
            }
            return unlock(geo);
        }

        // PS2 sectors store shadow in the prelight and add a separate building
        // ambient. Native SA instead expects indirect daylight in the day stream.
        // Keep a reversible copy, including alpha. SA still owns the interpolation.
        void AdaptDay(tGeometry* geo, tColour* day)
        {
            auto& sector = sectors.at(geo);
            auto& original = sector.original;
            if (sector.additive || (adaptDay && !original.empty()) || (!adaptDay && original.empty()))
                return;
            if (!adaptDay)
            {
                std::copy(original.begin(), original.end(), day);
                original.clear();
                return;
            }
            original.assign(day, day + geo->vertices);
            for (int i = 0; i < geo->vertices; ++i)
            {
                if (!day[i][3])
                    continue;
                // Roll off towards white so bright surfaces retain headroom.
                for (int c = 0; c < 3; ++c)
                    day[i][c] += (60 * (255 - day[i][c]) + 127) / 255;
            }
            for (int i = 0; geo->faces && i < geo->triangles; ++i)
            {
                const auto& face = geo->faces[i];
                if (face.material < geo->materialCount && geo->materials[face.material] &&
                    geo->materials[face.material]->ambient > 1.f)
                    for (auto vertex : face.vertex)
                        if (vertex < geo->vertices)
                            day[vertex] = original[vertex];
            }
        }

        bool PrepareColours(tGeometry* geo)
        {
            auto& extra = Colours(geo);
            if (extra.day || extra.night)
            {
                if (!extra.day || !extra.night)
                    return false;
                AdaptDay(geo, extra.day);
                return true;
            }
            auto allocate = reinterpret_cast<tColour*(__cdecl*)(unsigned, unsigned)>(Allocate);
            auto release = reinterpret_cast<void(__cdecl*)(void*)>(Release);
            const auto bytes = unsigned(geo->vertices) * sizeof(tColour);
            auto* day = allocate(bytes, 0);
            auto* night = allocate(bytes, 0);
            if (!day || !night)
            {
                if (day)
                    release(day);
                if (night)
                    release(night);
                return false;
            }
            std::copy_n(geo->prelight, geo->vertices, day);
            std::copy_n(day, geo->vertices, night);
            // Median night/day ratio of neutral, opaque SA building vertices.
            if (!sectors.at(geo).additive)
                for (int i = 0; i < geo->vertices; ++i)
                    for (int c = 0; c < 3; ++c)
                        night[i][c] = u8((18 * day[i][c] + 50) / 100);
            // A vertex shared with an emissive face must stay lit at night.
            for (int i = 0; geo->faces && i < geo->triangles; ++i)
            {
                const auto& face = geo->faces[i];
                if (face.material >= geo->materialCount || !geo->materials[face.material] ||
                    geo->materials[face.material]->ambient <= 1.f)
                    continue;
                for (auto vertex : face.vertex)
                    if (vertex < geo->vertices)
                        night[vertex] = day[vertex];
            }
            // SA's plugin destructor frees both arrays with the matching allocator.
            AdaptDay(geo, day);
            extra = {night, day, -1.f};
            return true;
        }

        int __cdecl IsBuildingAtomic(uintptr_t atomic)
        {
            const int attached = checkAtomic(atomic);
            if (attached || (!selected && !lcsSelected))
                return attached;

            // Converted Stories world clumps carry a single prelit UV set and no
            // pipeline extension. Let SA attach its normal building instancer.
            const auto geometry = *reinterpret_cast<const uintptr_t*>(atomic + 0x18);
            const auto frame = *reinterpret_cast<const uintptr_t*>(atomic + 4);
            if (!geometry || !frame || (*reinterpret_cast<const u32*>(geometry + 8) & 0xFF) != 0x4E)
                return false;
            const auto node = reinterpret_cast<const char*(__cdecl*)(uintptr_t)>(FrameNodeName)(frame);
            if (!node)
                return false;
            const std::string_view name(node, strnlen(node, 24));
            if (!CGameResources::Active().m_Bindings.IsBuilding(name) &&
                !(selected && (name.starts_with("vco") || name.starts_with("bx"))))
                return false;
            if (activeMods.contains(std::string(name) + ".dff"))
                return false;

            auto* geo = reinterpret_cast<tGeometry*>(geometry);
            if (tracking && *reinterpret_cast<const int*>(ExtraOffset) > 0 && geo->prelight &&
                geo->vertices > 0 && geo->vertices <= 65536 && geo->morphs == 1 && !Colours(geo).day &&
                !Colours(geo).night)
            {
                Track(atomic, geo);
                auto& sector = sectors.at(geo);
                const auto& bindings = CGameResources::Active().m_Bindings;
                sector.additive = bindings.IsAdditiveBuilding(name);
                // Converted DFFs own their materials. Cloned atomics share the geometry.
                const auto it = bindings.m_BuildingSamplers.find(name);
                if (it != bindings.m_BuildingSamplers.end() && it->second.size() == unsigned(geo->materialCount))
                {
                    sector.materials.assign(geo->materials, geo->materials + geo->materialCount);
                    for (unsigned i = 0; i < sector.materials.size(); ++i)
                        samplers.emplace(sector.materials[i], it->second[i]);
                }
                // SA's AtomicSetup follows this predicate and selects DN when
                // ExtraVertColour is populated. PreRenderUpdate handles first use.
                if (dayNight)
                {
                    if (PrepareColours(geo))
                        geo->flags |= Light;
                    else
                        LogLine("BUILDING DN allocation failed vertices=%d", geo->vertices);
                }
            }
            return true;
        }

        void __cdecl Draw(tHeader* header, tInstance* instance, u32 flags, void* texture)
        {
            // Keep the host's environment, custom shader and non-sector paths.
            const auto& mat = *instance->material;
            if ((flags & (Prelit | Normals | Textured)) == (Prelit | 4) && !instance->vertexShader &&
                mat.specular == 0.f && mat.ambient == 1.f && mat.diffuse == 1.f && Active())
            {
                const auto& weather = Current()->m_pWorld->m_Weather;
                const auto& row = weather.m_Current;
                const auto pipe = weather.m_Graphics.m_Buildings;
                const auto it = pipe == eVisualStyle::LcsPS2 ? samplers.find(&mat) : samplers.end();
                const auto* sampler = it == samplers.end() ? nullptr : &it->second;
                if (pipe != eVisualStyle::SaPC &&
                    renderer.Render(Device(), Bind(header, instance, texture), row, pipe, sampler))
                {
                    if (!reported)
                    {
                        LogLine("BUILDING_RENDER flags=%x textured=%d Amb=%.1f,%.1f,%.1f AmbBL=%.1f,%.1f,%.1f",
                                flags, texture != nullptr, row[0], row[1], row[2], row[6], row[7], row[8]);
                        reported = true;
                    }
                    return;
                }
            }
            drawMesh(header, instance, flags, texture);
        }

        // The opt-in graphics probe samples actual D3D state after SA
        // submits the mesh and before the host sampler is restored.
        unsigned filterSamples, filterErrors, pendingSamples, detailSkips;

        bool CheckFilter(IDirect3DDevice9* device, const tBuildingSampler& sampler)
        {
            const auto matches = [device](D3DSAMPLERSTATETYPE type, DWORD expected)
            {
                DWORD value{};
                return SUCCEEDED(device->GetSamplerState(0, type, &value)) && value == expected;
            };
            return matches(D3DSAMP_MINFILTER, D3DTEXF_LINEAR) && matches(D3DSAMP_MAGFILTER, D3DTEXF_LINEAR) &&
                   matches(D3DSAMP_MIPFILTER, sampler.maximum ? D3DTEXF_LINEAR : D3DTEXF_NONE) &&
                   matches(D3DSAMP_ADDRESSU, sampler.clamp & 1 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP) &&
                   matches(D3DSAMP_ADDRESSV, sampler.clamp & 2 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP) &&
                   matches(D3DSAMP_MAXANISOTROPY, 1);
        }

        u8* HostDetailPass()
        {
            using namespace salf::offset;
            const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA("SALF.asi"));
            if (!base)
                return nullptr;
            // Both SALF 1.0.0 primitive callbacks test the same per-atomic
            // byte before drawing the additional detail texture.
            for (auto site : {base + DetailPrimitive, base + DetailIndexed})
            {
                uintptr_t flag;
                std::memcpy(&flag, reinterpret_cast<const void*>(site + 5), sizeof(flag));
                if (!Matches(site, "\x55\x8B\xEC\x80\x3D") || flag != base + DetailActive ||
                    !Matches(site + 9, "\x00\x74"))
                    return nullptr;
            }
            return reinterpret_cast<u8*>(base + DetailActive);
        }

        void __cdecl DrawDayNight(tHeader* header, tInstance* instance, u32 flags, void* texture)
        {
            if (!lcsSelected || !dayNight || !texture || !(flags & Textured))
                return drawDayNight(header, instance, flags, texture);
            const auto it = samplers.find(instance->material);
            if (it == samplers.end() || !Active())
                return drawDayNight(header, instance, flags, texture);

            // Preserve SA's native DN mesh, lighting and alpha callbacks.
            // Suppress only SALF's second detail draw for this LCS material.
            static auto* const detail = HostDetailPass();
            const u8 saved = detail ? *detail : 0;
            if (saved)
                *detail = 0;
            Bind(header, instance, texture);
            auto* device = Device();
            CBuildingFilter filter(device, it->second);
            drawDayNight(header, instance, flags, texture);
            if (saved)
                *detail = saved;
            if (pendingSamples)
            {
                --pendingSamples;
                ++filterSamples;
                detailSkips += saved != 0;
                if (!detail || !filter.Ready() || !CheckFilter(device, it->second))
                    ++filterErrors;
            }
        }
    } // namespace

    void SetBuildingDayNight(bool enable, bool saTimecycle)
    {
        const bool adapt = enable && lcsSelected && saTimecycle;
        if (dayNight == enable && adaptDay == adapt)
            return;
        dayNight = enable;
        adaptDay = adapt;
        std::unordered_set<tGeometry*> updated;
        const auto setup = reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t)>(enable ? SetupDayNight : SetupPlain);
        for (const auto& [atomic, geo] : buildings)
        {
            if (*reinterpret_cast<tGeometry**>(atomic + sa::addr::AtomicGeometry) != geo ||
                (enable && !PrepareColours(geo)) || !Colours(geo).day)
                continue;
            setup(atomic);
            if (!updated.insert(geo).second)
                continue;
            if (!enable)
                AdaptDay(geo, Colours(geo).day);
            // Stories stores shadows as zero prelight. SA's stock prelit
            // buildings also enable rpGEOMETRYLIGHT for the ambient term.
            if (enable)
                geo->flags |= Light;
            else
            {
                geo->flags &= ~Light;
                reinterpret_cast<void(__cdecl*)(tGeometry*, u32)>(0x7588B0)(geo, sectors.at(geo).usage);
            }
            // Rebuild the D3D declaration on the next draw after changing
            // DYNAMICPRELIT. The resource owner reference belongs to RW.
            if (geo->resource)
                reinterpret_cast<int(__cdecl*)(void*)>(FreeEntry)(geo->resource);
            if (enable)
                reinterpret_cast<void(__cdecl*)(uintptr_t, bool)>(UpdateDayNight)(atomic, true);
            else
            {
                reinterpret_cast<tGeometry*(__cdecl*)(tGeometry*, int)>(sa::addr::GeometryLock)(geo, 8);
                std::copy_n(Colours(geo).day, geo->vertices, geo->prelight);
                Colours(geo).balance = 0.f;
                reinterpret_cast<tGeometry*(__cdecl*)(tGeometry*)>(sa::addr::GeometryUnlock)(geo);
            }
        }
        LogLine("BUILDING DN enabled=%d tracking=%d atomics=%u geometries=%u", enable, tracking,
                unsigned(buildings.size()), unsigned(updated.size()));
    }

    bool CheckBuildingDayNight()
    {
        // Called only by the opt-in graphics probe, after streaming and pre-render.
        constexpr uintptr_t Balance = 0x8D12C0, DnPipeline = 0xC02C1C, PlainPipeline = 0xC02C68;
        const float expected = dayNight ? *reinterpret_cast<float*>(Balance) : 0.f;
        const auto pipeline = *reinterpret_cast<uintptr_t*>(dayNight ? DnPipeline : PlainPipeline);
        unsigned current = 0, errors = 0, bound = 0;
        std::unordered_set<tGeometry*> seen;
        for (const auto& [atomic, geo] : buildings)
        {
            if (*reinterpret_cast<tGeometry**>(atomic + sa::addr::AtomicGeometry) != geo)
                continue;
            if (*reinterpret_cast<uintptr_t*>(atomic + 0x6C) != pipeline || bool(geo->flags & Light) != dayNight)
                ++errors;
            if (!seen.insert(geo).second)
                continue;
            for (auto* material : sectors.at(geo).materials)
            {
                if (!samplers.contains(material))
                    ++errors;
                ++bound;
            }
            const auto& extra = Colours(geo);
            if (!extra.day || !extra.night)
            {
                if (dayNight)
                    ++errors;
                continue;
            }
            if (std::abs(extra.balance - expected) > .02f)
                continue; // Off-screen geometry is updated lazily by SA.
            ++current;
            for (int i = 0; i < geo->vertices; ++i)
            {
                const auto& colour = geo->prelight[i];
                if (colour[3] != extra.day[i][3] || (!dayNight && colour != extra.day[i]) ||
                    (sectors.at(geo).additive && extra.night[i] != extra.day[i]))
                {
                    if (!errors)
                        LogLine("TEST prelight mismatch alpha=%u day=%u night=%u balance=%.7f",
                                colour[3], extra.day[i][3], extra.night[i][3], extra.balance);
                    ++errors;
                }
                for (int c = 0; dayNight && c < 3; ++c)
                    if (std::abs(colour[c] - std::lerp(float(extra.day[i][c]), float(extra.night[i][c]),
                                                       extra.balance)) > 1.01f)
                    {
                        if (!errors)
                            LogLine("TEST prelight mismatch colour=%u day=%u night=%u balance=%.7f",
                                    colour[c], extra.day[i][c], extra.night[i][c], extra.balance);
                        ++errors;
                    }
            }
        }
        if (lcsSelected && !CGameResources::Active().m_Bindings.m_BuildingSamplers.empty())
        {
            if (!bound || pendingSamples || filterErrors)
                ++errors;
            if (filterSamples || pendingSamples)
                LogLine("TEST building filter samples=%u errors=%u pending=%u detailSkipped=%u", filterSamples,
                        filterErrors, pendingSamples, detailSkips);
            filterSamples = filterErrors = detailSkips = 0;
            pendingSamples = dayNight ? 64 : 0;
        }
        LogLine("TEST building dn=%d balance=%.3f geometries=%u current=%u errors=%u samplers=%u", dayNight,
                expected, unsigned(seen.size()), current, errors, bound);
        return current > 0 && !errors;
    }

    void InstallBuildingRender()
    {
        unlock = reinterpret_cast<UnlockFn>(OriginalCall(UnlockDayNight, sa::addr::GeometryUnlock));
        Branch(UnlockDayNight, uintptr_t(&FinishDayNight), 0xE8);
        registerPlugin = reinterpret_cast<RegisterFn>(OriginalCall(RegisterCall, RegisterPlugin));
        Branch(RegisterCall, uintptr_t(&Register), 0xE8);
        checkAtomic = reinterpret_cast<CheckFn>(OriginalCall(CheckAtomic, IsBuilding));
        drawMesh = reinterpret_cast<DrawFn>(OriginalCall(BuildingMeshCall, MeshDraw));
        Branch(CheckAtomic, uintptr_t(&IsBuildingAtomic), 0xE8);
        Branch(BuildingMeshCall, uintptr_t(&Draw), 0xE8);
        drawDayNight = reinterpret_cast<DrawFn>(OriginalCall(DayNightMeshCall, MeshDraw));
        Branch(DayNightMeshCall, uintptr_t(&DrawDayNight), 0xE8);
    }

    void CloseBuildingRender()
    {
        renderer.Close();
        filterSamples = filterErrors = pendingSamples = detailSkips = 0;
        reported = false;
    }
} // namespace stories::host

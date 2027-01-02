#include "Platform/SA/TxdStore.h"
#include "Core/GameResources.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace stories::host
{
    namespace
    {
        using namespace sa::addr;
        // SA US 1.0 initialises the mixed slot once in CGame::InitialiseRenderWare.
        // SALF reloads worlds on the same device. Shutdown clears all texture refs,
        // but zeroing the slot count lets the next typed Setup overwrite slot 0
        // (including any small/non-square textures already returned to it).
        constexpr uintptr_t ShutdownBuffersCall = 0x53CAEC, ShutdownBuffers = 0x730A00;
        constexpr uintptr_t TextureBufferCount = 0xC87C60, TextureBuffers = 0xC87C68;
        struct tTextureBuffer
        {
            unsigned format, width;
            int levels;
            unsigned capacity, requests, count;
            IDirect3DTexture9** textures;
        };
        static_assert(sizeof(tTextureBuffer) == 0x1C && offsetof(tTextureBuffer, count) == 0x14);
        bool preserveBuffers = false;

        void __cdecl ShutdownWorldBuffers()
        {
            auto& slots = *reinterpret_cast<unsigned*>(TextureBufferCount);
            const auto* buffers = reinterpret_cast<const tTextureBuffer*>(TextureBuffers);
            const bool keep = std::exchange(preserveBuffers, false) && slots <= 17 && buffers[0].textures;
            // A previous native-only reload can leave the mixed array allocated
            // with a zero slot count. Include it in SA's release loop as well.
            if (keep && !slots)
                slots = 1;
            const auto used = slots;
            unsigned cached = 0;
            if (keep)
                for (unsigned i = 0; i < used; ++i)
                    cached += buffers[i].count;

            reinterpret_cast<void(__cdecl*)()>(ShutdownBuffers)();
            if (!keep)
                return;
            // The empty arrays still belong to D3DResourceSystem. CancelBuffering
            // destroys them when RenderWare itself shuts down.
            slots = used;
            unsigned remaining = 0;
            for (unsigned i = 0; i < slots; ++i)
                remaining += buffers[i].count;
            LogLine("D3D cache slots=%u textures=%u remaining=%u", slots, cached, remaining);
        }

        struct tSlot
        {
            void* dictionary;
            short refs, parent;
            unsigned hash;
        };
        struct tPool
        {
            tSlot* slots;
            unsigned char* flags;
            int count;
        };
        struct tTexture
        {
            void *raster, *dictionary, *next, *prev;
            char name[32], mask[32];
            unsigned filter;
            int refs;
        };
        static_assert(sizeof(tSlot) == 12 && offsetof(tTexture, refs) == 0x54);
        using Callback = void*(__cdecl*)(void*, void*);
        const auto visitTextures = reinterpret_cast<void*(__cdecl*)(void*, Callback, void*)>(AllTextures);
        const auto visitDictionaries = reinterpret_cast<int(__cdecl*)(Callback, void*)>(AllDictionaries);

        struct tIdentity
        {
            void *texture, *raster;
            std::array<char, 32> name;
            bool operator==(const tIdentity&) const = default;
        };
        struct tContents
        {
            std::vector<tIdentity> textures;
            bool exclusive = true;
        };
        std::map<void*, std::vector<tIdentity>> previous;

        constexpr uintptr_t ReadTexture = 0x7F3AC0, DestroyTexture = 0x7F3820;
        constexpr uintptr_t InitDirt = 0x5D5BC0, DirtTable = 0xC02BD0;
        constexpr uintptr_t DestroyGeometry = 0x74CCC0, FindSlot = 0x731850;
        const auto readTexture = reinterpret_cast<tTexture*(__cdecl*)(const char*, const char*)>(ReadTexture);
        const auto destroyTexture = reinterpret_cast<int(__cdecl*)(tTexture*)>(DestroyTexture);
        tTexture* dirtSource = nullptr;

        tTexture* __cdecl ReadDirt(const char* name, const char* mask)
        {
            dirtSource = readTexture(name, mask);
            return dirtSource;
        }

        int __cdecl InitDirtTextures()
        {
            // SALF can keep the car pipeline across restarts. SA overwrites all
            // sixteen slots unconditionally. A full native shutdown already nulled them.
            unsigned retired = 0;
            for (auto& texture : *reinterpret_cast<tTexture*(*)[16]>(DirtTable))
                if (auto* old = std::exchange(texture, nullptr))
                {
                    destroyTexture(old);
                    ++retired;
                }
            const int result = reinterpret_cast<int(__cdecl*)()>(InitDirt)();
            // CopyTexture has finished reading the source. The TXD retains its own ref.
            if (auto* source = std::exchange(dirtSource, nullptr))
                destroyTexture(source);
            LogLine("TXD dirt retired=%u", retired);
            return result;
        }

        template <uintptr_t Slot> tTexture* __cdecl ReplaceTexture(const char* name, const char* mask)
        {
            // CWeaponEffects::Init may run twice without Shutdown in between.
            // Acquire first, since both reads can return the same texture.
            auto* next = readTexture(name, mask);
            if (auto* old = std::exchange(*reinterpret_cast<tTexture**>(Slot), nullptr))
                destroyTexture(old);
            return next;
        }

        int __cdecl ReleaseClouds(tTexture* clouds)
        {
            // CClouds::Shutdown releases its other three textures but omits gpMoonMask.
            if (auto* moon = std::exchange(*reinterpret_cast<tTexture**>(0xC6AA74), nullptr))
                destroyTexture(moon);
            return destroyTexture(clouds);
        }

        void* __cdecl SetPlantGeometry(void* atomic, void* geometry, unsigned flags)
        {
            // AtomicCreatePrelitIfNeeded creates a fresh geometry. SetGeometry
            // takes a second reference. Drop the creator's reference so destroying
            // the last grass atomic also releases its materials and their textures.
            using SetGeometry = void*(__cdecl*)(void*, void*, unsigned);
            auto* result = reinterpret_cast<SetGeometry>(RpAtomicSetGeometry)(atomic, geometry, flags);
            reinterpret_cast<int(__cdecl*)(void*)>(DestroyGeometry)(geometry);
            return result;
        }

        int __cdecl FindPlantDictionary(const char* name)
        {
            // At this point CPlantMgr::Shutdown has released all model and
            // texture arrays. The separate tex_gras07Si read is still outstanding.
            if (auto* grass = std::exchange(*reinterpret_cast<tTexture**>(0xC09174), nullptr))
            {
                LogLine("TXD grass refs=%d", grass->refs);
                destroyTexture(grass);
            }
            return reinterpret_cast<int(__cdecl*)(const char*)>(FindSlot)(name);
        }

        // SA US 1.0 FxManager_c::Exit clears the blueprint list without calling
        // FxPrimBP_c destructors. Each populated slot owns one RwTextureRead reference.
        constexpr uintptr_t ClearBlueprintsCall = 0x4A9A33, RemoveAll = 0x4A8EB0;
        struct tPrimitive
        {
            u8 prefix[12];
            tTexture* textures[4];
        };
        struct tBlueprint
        {
            tBlueprint *prev, *next;
            u8 fields[19], count;
            tPrimitive** primitives;
            void* sphere;
        };
        struct tFxManager
        {
            tBlueprint *head, *tail;
            unsigned count;
            u8 fields[28];
            int slot;
        };
        static_assert(sizeof(tBlueprint) == 0x24 && offsetof(tBlueprint, primitives) == 0x1C);
        static_assert(offsetof(tFxManager, slot) == 0x28 && offsetof(tPrimitive, textures) == 0xC);
        bool releaseFx = false;

        void ReleaseFxTextures(tFxManager& fx)
        {
            const auto* pool = *reinterpret_cast<tPool**>(TxdPool);
            if (!pool || !pool->slots || !pool->flags || fx.slot < 0 || fx.slot >= pool->count ||
                (pool->flags[fx.slot] & 0x80))
                return;
            auto* dictionary = pool->slots[fx.slot].dictionary;
            if (!dictionary)
                return;
            std::map<tTexture*, unsigned> uses;
            auto* bp = fx.head;
            for (unsigned i = 0; bp && i < fx.count; ++i, bp = bp->next)
                for (unsigned j = 0; j < bp->count; ++j)
                    if (auto* primitive = bp->primitives[j])
                        for (auto* texture : primitive->textures)
                            if (texture)
                                ++uses[texture];
            // Only touch live members of this FX dictionary. Keep its own reference
            // for the native RemoveTxdSlot that follows, plus any unrelated references.
            const auto total = unsigned(uses.size());
            visitTextures(dictionary, [](void* item, void* data) -> void*
            {
                auto& counts = *static_cast<std::map<tTexture*, unsigned>*>(data);
                auto* texture = static_cast<tTexture*>(item);
                if (auto it = counts.find(texture); it != counts.end() && texture->refs > int(it->second))
                {
                    for (unsigned i = 0; i < it->second; ++i)
                        destroyTexture(texture);
                    counts.erase(it);
                }
                return item;
            }, &uses);
            LogLine("TXD FX blueprints=%u textures=%u unmatched=%u", fx.count, total, unsigned(uses.size()));
        }

        void __fastcall ClearBlueprints(tFxManager* fx, void*)
        {
            if (std::exchange(releaseFx, false))
                ReleaseFxTextures(*fx);
            reinterpret_cast<void(__thiscall*)(void*)>(RemoveAll)(fx);
        }

        bool ReadPool(std::set<void*>& slots)
        {
            const auto* pool = *reinterpret_cast<tPool**>(TxdPool);
            if (!pool || !pool->slots || !pool->flags || pool->count <= 0 || pool->count > 32768)
                return false;
            for (int i = 0; i < pool->count; ++i)
                if (!(pool->flags[i] & 0x80) && pool->slots[i].dictionary)
                    slots.insert(pool->slots[i].dictionary);
            return !slots.empty();
        }

        tContents Inspect(void* dictionary)
        {
            tContents result;
            visitTextures(dictionary, [](void* item, void* data) -> void*
            {
                auto& contents = *static_cast<tContents*>(data);
                auto& texture = *static_cast<tTexture*>(item);
                contents.exclusive &= texture.refs == 1;
                contents.textures.push_back({item, texture.raster, std::to_array(texture.name)});
                return item;
            }, &result);
            return result;
        }

        std::vector<void*> Registered()
        {
            std::vector<void*> live;
            visitDictionaries([](void* dictionary, void* data) -> void*
            {
                static_cast<std::vector<void*>*>(data)->push_back(dictionary);
                return dictionary;
            }, &live);
            return live;
        }
    }

    void CTxdStore::Install()
    {
        if (DirectsTo(ShutdownBuffersCall, ShutdownBuffers) &&
            Matches(ShutdownBuffers, "\xa1\x60\x7c\xc8\x00\x53\x55") &&
            Matches(0x730A45, "\x89\x2d\x60\x7c\xc8\x00") &&
            Matches(0x730847, "\x89\x1d\x68\x7c\xc8\x00") && DirectsTo(0x53BC21, 0x730900))
            Branch(ShutdownBuffersCall, uintptr_t(&ShutdownWorldBuffers), 0xE8);
        if (DirectsTo(0x5DD12D, 0x74CA90) && DirectsTo(0x5DD1CB, RpAtomicSetGeometry) &&
            DirectsTo(0x749D54, 0x74CCB0) && DirectsTo(0x749D64, DestroyGeometry) &&
            Matches(0x5DD1D0, "\x83\xc4\x10\x5f\x8b\xc6\x5e\x5d\x5b"))
            Branch(0x5DD1CB, uintptr_t(&SetPlantGeometry), 0xE8);
        if (DirectsTo(0x5DDA3C, ReadTexture) && Matches(0x5DDA4B, "\xa3\x74\x91\xc0\0") &&
            DirectsTo(0x5DBAC1, FindSlot) && DirectsTo(0x5DBAD1, 0x731CD0))
            Branch(0x5DBAC1, uintptr_t(&FindPlantDictionary), 0xE8);
        if (DirectsTo(0x5B8FFD, InitDirt) && DirectsTo(0x5D5BE5, ReadTexture) &&
            Matches(0x5D5C24, "\x89\x04\xad\xd0\x2b\xc0\x00") &&
            Matches(0x5D5AE5, "\xc7\x06\0\0\0\0"))
        {
            Branch(0x5D5BE5, uintptr_t(&ReadDirt), 0xE8);
            Branch(0x5B8FFD, uintptr_t(&InitDirtTextures), 0xE8);
        }
        if (DirectsTo(0x742B38, ReadTexture) && DirectsTo(0x742B4C, ReadTexture) &&
            DirectsTo(0x742B60, ReadTexture) && Matches(0x742B47, "\xa3\x18\xa8\xc8\0") &&
            Matches(0x742B5B, "\xa3\x10\xa8\xc8\0") && Matches(0x742B6A, "\xa3\x14\xa8\xc8\0"))
        {
            Branch(0x742B38, uintptr_t(&ReplaceTexture<0xC8A818>), 0xE8);
            Branch(0x742B4C, uintptr_t(&ReplaceTexture<0xC8A810>), 0xE8);
            Branch(0x742B60, uintptr_t(&ReplaceTexture<0xC8A814>), 0xE8);
        }
        if (DirectsTo(0x713911, ReadTexture) && Matches(0x713920, "\xa3\x74\xaa\xc6\0") &&
            DirectsTo(0x712FD2, DestroyTexture))
            Branch(0x712FD2, uintptr_t(&ReleaseClouds), 0xE8);
    }

    void CTxdStore::DiscardQueuedShadows()
    {
        // CShadows::Init resets static and permanent shadows only. A skipped
        // render leaves leaf and paper draws borrowing the outgoing particle TXD.
        // SALF relocates the array, but the renderer still uses SA's count.
        if (Matches(0x70AA3F, "\x0f\xb7\x05\xdc\x03\xc4\0"))
        {
            auto& count = *reinterpret_cast<uint16_t*>(0xC403DC);
            LogLine("TXD queued shadows=%u", unsigned(std::exchange(count, 0)));
        }
    }

    void CTxdStore::PrepareShutdown()
    {
        preserveBuffers = DirectsTo(ShutdownBuffersCall, uintptr_t(&ShutdownWorldBuffers));
        if (!preserveBuffers)
            LogLine("D3D cache unsupported shutdown path");
        previous.clear();
        // This call runs after DestroyAllFxSystems and before the FX pool is freed.
        if (DirectsTo(ClearBlueprintsCall, RemoveAll) &&
            Matches(ClearBlueprintsCall + 5, "\x8d\x4e\x1c\xc7\x46\x18\0\0\0\0") &&
            DirectsTo(0x4A9A4B, 0x731CD0) && Matches(0x5C0A5B, "\x89\x43\x0c"))
            Branch(ClearBlueprintsCall, uintptr_t(&ClearBlueprints), 0xE8);
        releaseFx = DirectsTo(ClearBlueprintsCall, uintptr_t(&ClearBlueprints));
        if (!releaseFx)
            LogLine("TXD FX unsupported shutdown path");
    }

    void CTxdStore::BeforeWorldChange()
    {
        PrepareShutdown();
        std::set<void*> slots;
        if (!ReadPool(slots))
            return;
        // Only the outgoing SA pool can transfer ownership. Never collect free-standing
        // dictionaries belonging to the UI, the renderer or a third-party plugin.
        for (auto dictionary : Registered())
            if (slots.contains(dictionary))
                previous.emplace(dictionary, Inspect(dictionary).textures);
    }

    void CTxdStore::AfterWorldChange()
    {
        preserveBuffers = false;
        releaseFx = false;
        if (previous.empty())
            return;
        auto outgoing = std::exchange(previous, {});
        std::set<void*> slots;
        if (!ReadPool(slots))
            return;
        const auto current = reinterpret_cast<void*(__cdecl*)()>(CurrentTxd)();
        const auto vehicle = *reinterpret_cast<void**>(VehicleTxd);
        unsigned released = 0, textures = 0;
        // SALF replaces the pool on a full restart. RW can reuse a dictionary address
        // immediately, so require the entire original texture list to match as well.
        for (auto dictionary : Registered())
        {
            auto found = outgoing.find(dictionary);
            if (found == outgoing.end() || found->second.empty() || slots.contains(dictionary) ||
                dictionary == current || dictionary == vehicle)
                continue;
            const auto contents = Inspect(dictionary);
            if (!contents.exclusive || contents.textures != found->second)
                continue;
            if (reinterpret_cast<int(__cdecl*)(void*)>(DestroyTxd)(dictionary))
            {
                ++released;
                textures += contents.textures.size();
            }
        }
        LogLine("TXD retired dictionaries=%u textures=%u", released, textures);
    }

    tIconFrame CTxdStore::MeasureIcon(void* texture)
    {
        // SA 1.0 RwRaster. The lock exposes the actual raster stride,
        // including pitch padding, for the active Stories TXD or replacement.
        struct tRaster
        {
            void *parent, *pixels, *palette;
            int width, height, depth, stride;
            short offsetX, offsetY;
            unsigned char type, flags, privateFlags, format;
        };
        static_assert(offsetof(tRaster, format) == 35);
        auto* raster = static_cast<tRaster*>(static_cast<tTexture*>(texture)->raster);
        if (!raster || raster->width < 1 || raster->height < 1)
            return {};
        const auto w = raster->width, h = raster->height;
        tIconFrame frame{0, 0, w, h, w, h};
        // Only inspect 8888 rasters. Leave opaque or compressed replacement
        // textures intact if RenderWare cannot expose an alpha channel.
        if ((raster->format & 15) != 5 || raster->depth != 32)
            return frame;
        auto pixels = reinterpret_cast<const u8*(__cdecl*)(void*, u8, int)>(RasterLock)(raster, 0, 2);
        if (!pixels)
            return frame;
        int left = w, top = h, right = 0, bottom = 0;
        if (raster->stride >= w * 4)
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (pixels[y * raster->stride + x * 4 + 3] >= 128)
                    {
                        left = std::min(left, x);
                        right = std::max(right, x + 1);
                        top = std::min(top, y);
                        bottom = std::max(bottom, y + 1);
                    }
        reinterpret_cast<void*(__cdecl*)(void*)>(RasterUnlock)(raster);
        if (right > left && bottom > top)
            frame = {left, top, right, bottom, w, h};
        return frame;
    }

    void* CTxdStore::WeaponIcon(int model)
    {
        const auto info = ModelInfo(model);
        if (!info)
            return nullptr;
        const int index = *reinterpret_cast<const short*>(info + 0xA);
        const auto* pool = *reinterpret_cast<tPool**>(TxdPool);
        if (!pool || !pool->slots || !pool->flags || index < 0 || index >= pool->count ||
            (pool->flags[index] & 0x80) || !pool->slots[index].dictionary)
        {
            reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(model, 0);
            return nullptr;
        }
        // Liberty uses the source model name, Vice publishes an SA-style
        // alias of the original icon. Never search the shared SA dictionary.
        const auto& icons = CGameResources::Active().m_Bindings.m_WeaponIcons;
        if (const auto it = icons.find(model); it != icons.end())
        {
            auto* original = reinterpret_cast<void*(__cdecl*)(void*, const char*)>(FindTexture)(
                pool->slots[index].dictionary, it->second.c_str());
            if (original)
                return original;
        }
        // Search only the bound weapon dictionary. Never retain a streamed
        // texture pointer across frames or across a pack switch.
        tTexture* icon = nullptr;
        visitTextures(pool->slots[index].dictionary, [](void* item, void* result) -> void* {
            const auto texture = static_cast<tTexture*>(item);
            const auto n = strnlen(texture->name, sizeof(texture->name));
            if (n >= 4 && !_strnicmp(texture->name + n - 4, "icon", 4))
            {
                *static_cast<tTexture**>(result) = texture;
                return nullptr;
            }
            return item;
        }, &icon);
        return icon;
    }

    void CTxdStore::ReportUsage()
    {
        std::set<void*> slots;
        if (!ReadPool(slots))
            return;
        unsigned detached = 0, textures = 0;
        for (auto dictionary : Registered())
            if (!slots.contains(dictionary))
            {
                ++detached;
                textures += Inspect(dictionary).textures.size();
            }
        LogLine("SWITCH TEST slots=%u externalDictionaries=%u externalTextures=%u", slots.size(), detached, textures);
    }
}

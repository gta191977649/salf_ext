#include "Platform/SA/TxdStore.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include <set>

namespace stories::host
{
    namespace
    {
        using namespace sa::addr;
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

    void CTxdStore::BeforeWorldChange()
    {
        previous.clear();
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

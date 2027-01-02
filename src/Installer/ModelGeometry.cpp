#include "Installer/ModelGeometry.h"
#include "Installer/CollisionConverter.h"
#include "Installer/TextureConverter.h"
#include "Installer/VehicleColours.h"

#include <algorithm>
#include <numeric>
#include <storiesconv.h>

struct ResourceImage;
extern ResourceImage* gamedata;
rw::Clump* LoadAny(sChunkHeader&, rw::uint8*, const char*);
rw::Clump* LoadVehicle(rw::uint8* data);
rw::Clump* LoadPed(rw::uint8* data);
rw::Clump* LoadSimple(rw::uint8* data, rw::uint32 size, const char* name, int count);

namespace stories::install
{
    static_assert(sizeof(void*) == 4 && sizeof(sChunkHeader) == 32);

    CModelTextureScope::CModelTextureScope()
        : m_Previous(rw::TexDictionary::getCurrent()), m_Local(rw::TexDictionary::create())
    {
        Require(m_Local != nullptr, "Cannot create private model texture dictionary");
        rw::TexDictionary::setCurrent(m_Local);
    }

    CModelTextureScope::~CModelTextureScope()
    {
        rw::TexDictionary::setCurrent(m_Previous);
        m_Local->destroy();
    }

    std::mutex& CModelGeometry::Mutex()
    {
        static std::mutex lock;
        return lock;
    }

    void CModelGeometry::Relocate(Bytes& image)
    {
        const auto length = Word(image, 8), table = Word(image, 16), count = Word(image, 20);
        Require(length <= image.size() && table <= length && table >= 32 && count <= (length - table) / 4,
                "bad relocation directory");
        for (u32 k = 0; k < count; ++k)
        {
            const auto p = Word(image, table + 4 * k);
            Require(p >= 32 && p <= length - 4 && (p <= table - 4 || p >= table + count * 4) &&
                        Word(image, p) < length,
                    "bad relocation");
        }
        cRelocatableChunk(Word(image, 0), Word(image, 4)).Fixup(image.data());
    }

    CModelGeometry::CModelGeometry(View game) : m_Resident(game.begin(), game.end())
    {
        Relocate(m_Resident);
        Initialise();
    }

    int CModelGeometry::Initialise()
    {
        static const bool initialized = []()
        {
            Require(rw::Engine::init(), "Cannot initialize model converter");
            gta::attachPlugins();
            Require(rw::Engine::open(nullptr) && rw::Engine::start(), "Cannot start model converter");
            rw::Texture::setCreateDummies(1);
            atmOffset = rw::Atomic::registerPlugin(sizeof(void*), 0x1000000, nullptr, nullptr, nullptr);
            rw::version = 0x36003;
            rw::platform = rw::PLATFORM_D3D9;
            return true;
        }();
        (void)initialized;
        return atmOffset;
    }

    static rw::Frame* FindFrame(rw::Frame* frame, std::string_view name)
    {
        if (name == gta::getNodeName(frame))
            return frame;
        for (auto child = frame->child; child; child = child->next)
            if (auto found = FindFrame(child, name))
                return found;
        return nullptr;
    }

    static rw::Frame* AddFrame(rw::Frame* root, const char* name)
    {
        auto frame = rw::Frame::create();
        strcpy(gta::getNodeName(frame), name);
        root->addChild(frame);
        return frame;
    }

    static void AddWheel(rw::Clump* body, View game, Bytes& resident, u32 wheelId, float factor)
    {
        const auto model = Word(game, Word(game, 60) + 4 * wheelId);
        Require(model && model <= game.size() - 57 && game[model + 16] == 1 && game[model + 56],
                "bad wheel model");
        const auto p = Word(game, Word(game, model + 40));
        Require(p && p <= resident.size() - sizeof(RslElement) && resident[p] == 1, "bad resident wheel");
        // Resident materials already hold RslTexture pointers. Only streamed materials use names.
        auto atomic = convertAtomic(reinterpret_cast<RslElement*>(resident.data() + p));
        auto geometry = atomic->geometry;
        Require(geometry && geometry->numMorphTargets == 1 && geometry->numVertices > 0 && factor > 0 &&
                    factor < 10,
                "bad wheel geometry");
        auto& morph = geometry->morphTargets[0];
        for (int i = 0; i < geometry->numVertices; ++i)
            morph.vertices[i] = rw::scale(morph.vertices[i], factor);
        geometry->calculateBoundingSphere();
        auto anchor = FindFrame(body->getFrame(), "wheel_rf_dummy");
        Require(anchor, "missing front wheel dummy");
        atomic->setFrame(AddFrame(anchor, "wheel"));
        body->addAtomic(atomic);
    }

    static std::string Lower(std::string name)
    {
        for (char& c : name)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        return name;
    }

    static std::set<std::string> MaterialNames(rw::Clump* body)
    {
        std::set<std::string> needed;
        FORLIST(link, body->atomics)
        {
            auto* atom = rw::Atomic::fromClump(link);
            auto& list = atom->geometry->matList;
            for (int i = 0; i < list.numMaterials; ++i)
                if (auto tex = list.materials[i]->texture)
                    needed.insert(Lower(tex->name));
        }
        needed.erase("");
        return needed;
    }

    tModelGeometry CModelGeometry::DecodeActor(Bytes model)
    {
        Require(Word(model, 0) == 0x6d646c, "Bad VCS actor model");
        CModelTextureScope textures;
        Relocate(model);
        struct tResidentScope
        {
            ResourceImage* previous = gamedata;
            ~tResidentScope()
            {
                gamedata = previous;
            }
        } scope;
        gamedata = reinterpret_cast<ResourceImage*>(m_Resident.data() + 32);
        auto raw = LoadAny(*reinterpret_cast<sChunkHeader*>(model.data()), model.data() + 32, "object");
        std::unique_ptr<rw::Clump, void (*)(rw::Clump*)> actor(raw, [](auto ptr) { ptr->destroy(); });
        Require(bool(actor), "Invalid VCS cutscene model");
        tModelGeometry result;
        result.missingTextures = MaterialNames(actor.get());
        rw::StreamMemory out;
        result.mesh.resize(actor->streamGetSize() + 12);
        out.open(result.mesh.data(), 0, result.mesh.size());
        Require(actor->streamWrite(&out) && !out.eof() && out.getLength() == result.mesh.size(),
                "Failed to serialize VCS actor");
        return result;
    }

    Bytes CModelGeometry::DecodeTextures(Bytes textures)
    {
        Require(Word(textures, 0) == 0x746578, "Bad VCS texture stream");
        Relocate(textures);
        auto raw = convertTXD(reinterpret_cast<RslTexList*>(textures.data() + 32));
        std::unique_ptr<rw::TexDictionary, void (*)(rw::TexDictionary*)> txd(raw,
                                                                             [](auto ptr) { ptr->destroy(); });
        Require(bool(txd), "Invalid VCS cutscene textures");
        Bytes bytes(txd->streamGetSize() + 12);
        rw::StreamMemory out;
        out.open(bytes.data(), 0, bytes.size());
        txd->streamWrite(&out);
        Require(!out.eof() && out.getLength() == bytes.size(), "Failed to serialize VCS actor textures");
        return bytes;
    }

    static void AddResidentTextures(View game, tModelGeometry& result, rw::Clump* body)
    {
        auto needed = MaterialNames(body);
        auto& txd = result.textures;
        unsigned count = Word(txd, 24) & 65535;
        size_t pos = 28;
        for (unsigned i = 0; i < count; ++i)
        {
            Require(Word(txd, pos) == 21, "bad vehicle texture chunk");
            needed.erase(Lower(NameAt(txd, pos + 32, 32)));
            pos += 12 + Word(txd, pos + 4);
        }
        Require(pos + 12 == txd.size(), "bad TXD trailer");
        txd.resize(pos);
        const auto reloc = Word(game, 16), n = Word(game, 20);
        // Inspect only relocated raster references. RslTexture links point back to the same node.
        for (u32 i = 0; i < n && !needed.empty(); ++i)
        {
            const auto p = Word(game, reloc + 4 * i);
            if (p > game.size() - 48)
                continue;
            const auto next = Word(game, p + 8), prev = Word(game, p + 12);
            if (!next || !prev || next > game.size() - 8 || prev > game.size() - 4 ||
                Word(game, next + 4) != p + 8 || Word(game, prev) != p + 8)
                continue;
            auto name = NameAt(game, p + 16, 32);
            if (!needed.erase(Lower(name)))
                continue;
            const auto r = Word(game, p), flags = Word(game, r + 12);
            Require((flags & 63) <= 9 && ((flags >> 6) & 63) <= 9 && (flags >> 20) == 1,
                    "unsupported resident raster");
            unsigned w = 1u << (flags & 63), h = 1u << ((flags >> 6) & 63);
            auto image = Dictionary(name, Raster(game, r, w, h), w, h);
            Append(txd, View(image).subspan(28, image.size() - 40));
            ++count;
        }
        result.missingTextures = std::move(needed);
        Append(txd, Chunk(3, {}));
        const u32 size = txd.size() - 12;
        memcpy(txd.data() + 4, &size, 4);
        txd[24] = u8(count);
        txd[25] = u8(count >> 8);
    }

    // In the US image the two colour-only ped streams use sPspGeometry
    // inside a PS2 relocatable clump. Never classify a mesh by sector count.
    static u32 GeometryHeader(View model, u32 kind)
    {
        const auto end = Word(model, 12);
        Require(end >= 48 && end <= model.size(), "invalid model bounds");
        u32 atom = Word(model, kind == 7 ? 36 : 32);
        if (kind == 7)
        {
            Require(atom >= 32 && atom <= end - 16 && model[atom] == 2, "invalid ped clump");
            const auto link = Word(model, atom + 8);
            Require(link >= 32 + offsetof(RslElement, inElementGroupLink), "invalid ped list");
            atom = link - offsetof(RslElement, inElementGroupLink);
        }
        Require(atom >= 32 && atom <= end - 24 && model[atom] == 1, "invalid model atomic");
        const auto geometry = Word(model, atom + offsetof(RslElement, geometry));
        Require(geometry >= 32 && geometry <= end - sizeof(RslGeometry) && model[geometry] == 8,
                "invalid native geometry");
        return geometry + sizeof(RslGeometry);
    }

    bool CModelGeometry::HasGeometry(View model, u32 kind)
    {
        if (kind != 4)
            return true;
        const auto h = GeometryHeader(model, kind);
        Require(Word(model, 12) - h >= sizeof(sPs2Geometry), "truncated weapon geometry");
        // FINGERS has a valid atomic and material references but the native
        // header is allocator fill. The DMA offset and packet count are unusable.
        return Word(model, h + 16) != 0xaaaaaaaa || Word(model, h + 20) != 0xaaaaaaaa;
    }

    static bool PrepareSkin(Bytes& model)
    {
        const u32 h = GeometryHeader(model, 7), end = Word(model, 12);
        Require(end - h >= sizeof(sPspGeometry), "missing skin header");
        if (Word(model, h + 4) != 0x1c321)
            return false;
        const auto size = Word(model, h), strips = Word(model, h + 8), start = Word(model, h + 64);
        const auto materials = Word(model, h - sizeof(RslGeometry) + 16);
        const auto skin = Word(model, h - sizeof(RslGeometry) + 24);
        Require(size <= end - h && size >= sizeof(sPspGeometry) && start <= size && strips &&
                    strips <= (size - sizeof(sPspGeometry)) / sizeof(sPspGeometryMesh) &&
                    start == sizeof(sPspGeometry) + strips * sizeof(sPspGeometryMesh) && skin && skin <= end - 4,
                "invalid compact skin");
        const auto bones = Word(model, skin);
        Require(bones == 24 || bones == 25, "unexpected compact bone palette");
        u32 vertices = 0;
        for (u32 i = 0; i < strips; ++i)
        {
            const auto strip = h + sizeof(sPspGeometry) + i * sizeof(sPspGeometryMesh);
            const auto offset = Word(model, strip), info = Word(model, strip + 4), count = (info & 65535) + 2;
            Require((info >> 16) < materials && offset <= size - start && count <= (size - start - offset) / 20 &&
                        offset == vertices * 20,
                    "invalid compact strip");
            vertices += count;
            for (u32 j = 0; j < count; ++j)
            {
                auto weights = model.data() + h + start + offset + j * 20;
                Require(std::accumulate(weights, weights + 8, 0) == 128, "invalid compact vertex weights");
                std::array<unsigned, 8> order{0, 1, 2, 3, 4, 5, 6, 7};
                for (auto k : order)
                    Require(!weights[k] || model[strip + 40 + k] < bones, "invalid compact bone");
                std::stable_sort(order.begin(), order.end(),
                                 [&](unsigned a, unsigned b) { return weights[a] > weights[b]; });
                // RW's PC skin has four influences. Renormalize the strongest
                // four in the original fixed point domain with an exact sum.
                if (!weights[order[4]])
                    continue;
                unsigned total = 0;
                for (unsigned k = 0; k < 4; ++k)
                    total += weights[order[k]];
                unsigned left = 128;
                for (unsigned k = 1; k < 8; ++k)
                {
                    auto& w = weights[order[k]];
                    w = k < 4 ? u8((128 * w + total / 2) / total) : 0;
                    left -= w;
                }
                weights[order[0]] = u8(left);
            }
        }
        Require(vertices == Word(model, h + 44), "compact strip vertex total");
        return true;
    }

    u32 CModelGeometry::CollisionSource(View game, u32 id)
    {
        const auto table = Word(game, 60), count = Word(game, 56);
        Require(id < count, "bad vehicle index");
        const auto model = Word(game, table + id * 4);
        Require(model && model <= game.size() - 0x276 && game[model + 16] == 6, "bad vehicle record");
        if (Word(game, model + 20))
            return id;
        // g3DTZ CVehicleModelInfo: chassis, both wheel scales, 15 padded
        // dummy positions, component rules and steer angle. TOPFUN lacks an
        // owned COL. Accept only a unique match in the same disc's model table.
        Require(!game[model + 18] && !Word(game, model + 84), "missing owned vehicle collision");
        u32 source = count;
        for (u32 n = 0; n < count; ++n)
        {
            const auto p = Word(game, table + 4 * n);
            if (!p || p > game.size() - 0x276 || game[p + 16] != 6 || !Word(game, p + 20))
                continue;
            if (!memcmp(game.data() + p + 84, game.data() + model + 84, 344 - 84) &&
                (Word(game, p + 0x270) & 65535) == (Word(game, model + 0x270) & 65535))
            {
                Require(source == count, "ambiguous shared vehicle collision");
                source = n;
            }
        }
        Require(source < count, "no matching vehicle chassis");
        return source;
    }

    tModelGeometry CModelGeometry::Convert(View game, u32 id, Bytes model, View textures)
    {
        Require(id < Word(game, 56), "vehicle index out of range");
        const auto p = Word(game, Word(game, 60) + 4 * id);
        Require(p && p <= game.size() - 32 && Word(model, 0) == 0x6d646c, "bad model record");
        const auto kind = game[p + 16];
        Require(kind == 4 || kind == 7 || (kind == 6 && p <= game.size() - 0x276), "unsupported model record");
        const auto name = kind == 6 ? std::string(VehicleName(Word(game, p + 8))) : "vcs" + std::to_string(id);
        const auto collisionOffset =
            kind == 6 ? Word(game, Word(game, Word(game, 60) + 4 * CollisionSource(game, id)) + 20) : 0;
        Require(HasGeometry(model, kind), "missing native geometry");
        const bool compact = kind == 7 && PrepareSkin(model);
        Require(compact || model.size() <= 46 * 2048, "unexpected PS2 packet extent");
        auto object = Word(model, kind == 7 ? 36 : 32);
        Require(object >= 32 && object < Word(model, 12) && model[object] == (kind == 4 ? 1 : 2),
                "invalid clump root");
        Relocate(model);
        auto data = model.data() + 32;
        struct tGeometryMode
        {
            const rw::bool32 previous = RslPSP;
            ~tGeometryMode()
            {
                RslPSP = previous;
            }
        } mode;
        RslPSP = compact;
        auto raw = kind == 6   ? LoadVehicle(data)
                   : kind == 7 ? LoadPed(data)
                               : LoadSimple(data, Word(model, 12), name.c_str(), Word(model, 28) >> 16);
        RslPSP = mode.previous;
        std::unique_ptr<rw::Clump, void (*)(rw::Clump*)> body(raw, [](auto ptr) { ptr->destroy(); });
        Require(bool(body), "unsupported clump " + name);
        tModelGeometry result;
        if (kind == 6)
        {
            if (Word(game, p + 84) == 0)
            {
                result.wheelId = Word(game, p + 0x270) & 65535;
                AddWheel(body.get(), game, m_Resident, result.wheelId, std::bit_cast<float>(Word(game, p + 88)));
            }

            // VCS boats and jet skis use slot 0 for the seat. Other chassis use slot 4.
            const auto type = Word(game, p + 84);
            auto attach = [&](const char* key, unsigned slot)
            {
                if (FindFrame(body->getFrame(), key))
                    return;
                rw::V3d v;
                memcpy(&v, game.data() + p + 0x60 + slot * 16, sizeof(v));
                if (v.x || v.y || v.z)
                    AddFrame(body->getFrame(), key)->translate(&v, rw::COMBINEREPLACE);
            };
            if (type == 1 || type == 2)
                attach("ped_frontseat", 0);
            else
            {
                Require(type == 0 || type == 4 || type == 5 || type == 6 || type == 8 || type == 9,
                        "Unsupported VCS chassis");
                attach("headlights", 0);
                attach("taillights", 1);
                attach("ped_frontseat", 4);
                if (type != 4)
                {
                    attach("ped_backseat", 5);
                    attach("exhaust", 6);
                }
            }
        }
        result.textures = StreamDictionary(textures);
        AddResidentTextures(game, result, body.get());

        // librwgta registers a {size, data} collision plugin and deletes its byte array with the clump.
        if (collisionOffset)
        {
            auto collision = ConvertCollision(game, collisionOffset, name);
            result.hasCollision = true;
            auto plugin = reinterpret_cast<u8*>(body.get()) + gta::collisionOffset;
            const u32 size = collision.size();
            auto data = new u8[size];
            memcpy(data, collision.data(), size);
            memcpy(plugin, &size, 4);
            memcpy(plugin + 4, &data, sizeof(data));
        }
        rw::StreamMemory output;
        result.mesh.resize(body->streamGetSize() + 12);
        output.open(result.mesh.data(), 0, result.mesh.size());
        Require(body->streamWrite(&output) && !output.eof() && output.getLength() == result.mesh.size(),
                "failed to write vehicle DFF");
        return result;
    }
} // namespace stories::install

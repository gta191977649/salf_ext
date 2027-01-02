#include "Installer/LcsModelDecoder.h"
#include "Installer/ModelGeometry.h"
#include "LibertyReader.h"

namespace stories::install
{
    namespace
    {
        template <class T> Bytes Write(T* object)
        {
            Require(object != nullptr, "Cannot decode LCS model resource");
            std::unique_ptr<T, void (*)(T*)> owner(object, [](T* item) { item->destroy(); });
            Bytes data(object->streamGetSize() + 12);
            rw::StreamMemory memory;
            memory.open(data.data(), 0, data.size());
            object->streamWrite(&memory);
            Require(!memory.eof() && memory.getLength() == data.size() && Word(data, 4) + 12 == data.size(),
                    "Failed to serialize LCS model resource");
            return data;
        }
    } // namespace

    Bytes CLcsModelDecoder::Decode(Bytes source)
    {
        static_assert(sizeof(void*) == 4 && sizeof(sChunkHeader) == 32);
        const auto type = Word(source, 0);
        Require(type == liberty::MDL_IDENT || type == liberty::TEX_IDENT, "Invalid LCS model stream");
        std::lock_guard lock(CModelGeometry::Mutex());
        liberty::atmOffset = CModelGeometry::Initialise();
        CModelGeometry::Relocate(source);
        auto data = source.data() + sizeof(sChunkHeader);
        if (type == liberty::TEX_IDENT)
            return Write(liberty::convertTXD(reinterpret_cast<liberty::RslTexList*>(data)));
        CModelTextureScope textures;
        struct tRelease
        {
            ~tRelease()
            {
                liberty::ReleaseTextures();
            }
        } release;
        return Write(liberty::LoadAny(*reinterpret_cast<sChunkHeader*>(source.data()), data, "object"));
    }
} // namespace stories::install

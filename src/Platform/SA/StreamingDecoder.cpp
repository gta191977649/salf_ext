#include "Platform/SA/StreamingDecoder.h"

namespace stories::sa
{
    namespace
    {
        // SA US 1.0 uses the MSVC x86 scalar deleting destructor in slot six.
        // An explicit table avoids exposing the MinGW C++ ABI to the host.
        struct tDecoder
        {
            const uintptr_t* vtable;
            void* dataStream;
            CStoriesDecoder decoder;
            int carrier;
        };
        static_assert(sizeof(void*) == 4);

        bool __fastcall Initialise(tDecoder* self, void*)
        {
            if (self->decoder.Open())
                return true;
            self->decoder.m_Source->failed = true;
            return false;
        }
        u32 __fastcall Fill(tDecoder* self, void*, void* buffer, u32 bytes)
        {
            return self->decoder.Read(buffer, bytes);
        }
        u32 __fastcall Length(tDecoder* self, void*)
        {
            return self->decoder.Length();
        }
        u32 __fastcall Time(tDecoder* self, void*)
        {
            return self->decoder.Time();
        }
        void __fastcall Cursor(tDecoder* self, void*, u32 ms)
        {
            self->decoder.Seek(ms);
        }
        int __fastcall Rate(tDecoder*, void*)
        {
            return CStoriesDecoder::Rate;
        }
        void* __fastcall Destroy(tDecoder* self, void*, unsigned flags)
        {
            if (flags & 1)
                delete self;
            else
                self->~tDecoder();
            return self;
        }
        int __fastcall Id(tDecoder* self, void*)
        {
            return self->carrier;
        }
        const uintptr_t methods[] = {uintptr_t(Initialise), uintptr_t(Fill), uintptr_t(Length),  uintptr_t(Time),
                                     uintptr_t(Cursor),     uintptr_t(Rate), uintptr_t(Destroy), uintptr_t(Id)};
    } // namespace

    void* CreateRadioDecoder(std::shared_ptr<tRadioPlayback> source, int carrier)
    {
        return new tDecoder{methods, nullptr, CStoriesDecoder(std::move(source)), carrier};
    }
} // namespace stories::sa

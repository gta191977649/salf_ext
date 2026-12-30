#pragma once
#include "SaveGame/PcSave.h"
#include "Core/FileMgr.h"
namespace stories
{
    // Shared transaction state of the native menu and the current DLC session.
    // A cancelled dialog must never publish the preview buffer.
    class CGenericGameStorage
    {
    public:
        inline static Bytes ms_PendingLoad, ms_PendingWrite;
        inline static bool ms_bSaving = false, ms_bFinished = false, ms_bCommitted = false;
        inline static std::string ms_Failure;
        static bool Probe(const char* flag);
        static const fs::path& Directory();
        static void Validate(const Bytes& bytes, eStory game);
    };
} // namespace stories

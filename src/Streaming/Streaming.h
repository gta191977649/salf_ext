#pragma once
#include "Core/General.h"
namespace stories
{
    namespace sa
    {
        class CScriptEngine;
    }

    class CStreaming
    {
    public:
        static int StreamArchive(int id);

        class CModelRequest
        {
            sa::CScriptEngine& m_Engine;
            int m_nRequested = -1;

        public:
            CModelRequest(sa::CScriptEngine& engine, int model, bool allowRequest);
            ~CModelRequest();
            CModelRequest(const CModelRequest&) = delete;
            CModelRequest& operator=(const CModelRequest&) = delete;
        };
    };
} // namespace stories

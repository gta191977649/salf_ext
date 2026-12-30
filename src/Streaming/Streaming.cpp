#include "Platform/SA/Addresses.h"
#include "Streaming/Streaming.h"
#include "Platform/SA/ScriptEngine.h"
namespace stories
{
    // Independent LCS slots can be missing even when their SA donors are resident.
    // Hold only our own request through native construction, including failed spawns.
    CStreaming::CModelRequest::CModelRequest(sa::CScriptEngine& engine, int model, bool allowRequest)
        : m_Engine(engine)
    {
        if (allowRequest && model >= 0 && !m_Engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
        {
            m_nRequested = model;
            m_Engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            m_Engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        }
    }

    CStreaming::CModelRequest::~CModelRequest()
    {
        if (m_nRequested >= 0)
            m_Engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, m_nRequested);
    }

    int CStreaming::StreamArchive(int id)
    {
        // Limit adjusters can relocate the streaming pool at startup.
        auto info = *reinterpret_cast<const u8* const*>(sa::addr::StreamingInfoArray);
        return info && id >= 0 ? int(info[id * 20 + 7]) : -1;
    }
} // namespace stories

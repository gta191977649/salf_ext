#pragma once
#include "Frontend/SavePageInput.h"
#include <filesystem>

namespace stories::host::setup
{
    enum class eStoriesMessage
    {
        Disclaimer,
        Missing,
        Invalid
    };
    enum class eStoriesAction
    {
        None,
        Acknowledge,
        Browse,
        Back
    };

    class CStoriesMessageScreen
    {
    public:
        void Show(eStoriesMessage message, bool liberty);
        eStoriesAction Process();
        std::filesystem::path Browse();
        void Draw();
        static void Checking();

    private:
        eStoriesMessage m_Message{};
        bool m_bLiberty = false, m_bWaitRelease = true, m_bCursor = false, m_bBrowsing = false;
        int m_nChoice = 0, m_nX = -1, m_nY = -1;
        unsigned m_nFrames = 0;
        CSavePageInput m_Mouse;
    };
} // namespace stories::host::setup

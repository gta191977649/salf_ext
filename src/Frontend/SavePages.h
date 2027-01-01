#pragma once
#include "Frontend/Frontend.h"
#include "Frontend/SavePageInput.h"
#include "SaveGame/GenericGameStorage.h"
namespace stories::host::setup
{
    // Runs inside setup. SALF 1.0 only has title IDs 0..2. Stories never passes
    // another ID or a VCS filename to any of its save/load/delete functions.
    void SnapMenu(unsigned);
    extern uintptr_t salfBase;
    class CMenuManager
    {
    public:
        enum Step
        {
            List,
            Confirm,
            Done,
            Failure
        } m_Step = List;
        int m_nPage = 0, m_nSlot = 1, m_nLastScreen = -1;
        bool m_bYes = false, m_bWaitRelease = false;
        int m_nLastKey = 0;
        unsigned m_nFrames = 0;
        bool m_bProbeUsed = false;
        unsigned m_nNativeFrames = 0;
        struct Item
        {
            std::string name, date, digest;
            fs::path file;
            bool exists = false, ok = false;
        };
        std::array<Item, 8> m_aSlots;
        CSavePageInput m_Mouse;
        float m_fArrowX = 0;
        eStory m_Story = eStory::VCS;
        int DisplayTitle() const;
        static int Title();
        int DisplayPage() const;
        void SelectTitle(int title);
        bool Pointer(int& edge);
        void Scan();
        void Open(int target);
        void Close(bool leave);
        void Submit();
        void Act(int k);
        bool Process();
        void Native(MenuCallback draw, void* self);
    };
    CMenuManager& Slots();

    void BindNativeSlots();
} // namespace stories::host::setup

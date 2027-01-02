#pragma once
#include "Audio/Audio.h"
#include "Audio/ScriptSound.h"
#include "Animation/FacialAnimation.h"
#include "Animation/AnimMgr.h"
#include "Cutscenes/CutsceneClock.h"
#include <chrono>
#include <deque>
#include <optional>
#include "Cutscenes/CutsceneData.h"
#include "Platform/SA/CutsceneObject.h"
namespace stories
{
    class CWorld;
    class CCutsceneMgr
    {
    public:
        std::map<std::string, CFacialAnimation> m_Faces;
        std::string m_AnimationBlock;
        unsigned m_nAudioOffset = 0, m_nPreviewOffset = 0;
        CAnimManager m_Animations;
        std::string m_JawClip;
        std::set<int> m_AnimationGroups;
        std::map<std::string, std::string> m_Messages, m_GameText;
        std::map<std::string, int> m_TextLengths;
        CWorld& m_World;
        explicit CCutsceneMgr(CWorld& owner);
        struct Camera
        {
            tCameraShot shot;
            float roll, fov;
        };
        struct Pose
        {
            CVector position, angles;
        };
        struct Actor
        {
            int mid = 0;
            bool IsPed() const
            {
                return (mid >= 17 && mid <= 19) || (mid >= 4763 && mid <= 4803);
            }
            char clip[16]{};
            std::string animation;
            unsigned endTick = 0;
            int handle = 0;
            bool keysCurrent = false;
            std::vector<Pose> transforms;
        };
        struct Cue
        {
            unsigned from, to;
            std::string text;
        };
        std::vector<Actor> m_aCast;
        std::vector<Camera> m_Track;
        std::vector<bool> m_ShotStarts;
        CCutsceneClock m_Clock;
        std::chrono::steady_clock::time_point m_LastSample;
        double m_Sample = 0.;
        std::vector<Cue> m_Cues;
        unsigned m_nIndex = 0, m_nNextCue = 0, m_nValidClips = 0;
        bool m_bLoaded = false, m_bPlaying = false, m_bPaused = false, m_bSkipped = false;
        uint64_t m_nSkipFadeEnd = 0;
        CAudioVoice m_Voice, m_PassedTune, m_EndGameTune;
        CAudioVoice m_aScriptTones[8];
        CAudioVoice m_PoliceVoice;
        std::deque<unsigned> m_PoliceQueue;
        std::map<unsigned, std::pair<fs::path, unsigned>> m_PoliceSamples;
        unsigned m_nNextTone = 0;
        std::map<int, CScriptSound> m_Sounds;
        unsigned m_nNextSound = 0;
        int m_nSceneArea = 0;
        std::string m_Scene;
        std::string m_PermanentHelp;
        static constexpr unsigned BigStyles = 7;
        // SA retains pointers to the label and substitution even after a GXT bank change.
        std::set<std::string> m_QueuedText;
        const char* RetainText(const std::string& text);
        struct tExtraMessage
        {
            uint64_t owner;
            std::string text;
            unsigned duration;
            std::optional<int> number;
            int secondNumber, thirdNumber;
        };
        std::optional<tExtraMessage> m_ExtraMessage;
        std::optional<uint64_t> m_FailureTitleOwner;
        void ShowBigMessage(unsigned style, const std::string& text, unsigned duration, std::optional<int> number,
                            int secondNumber, int thirdNumber);
        void FlushExtraMessage();
        const char* m_pFrameBrief = nullptr;
        void ReleaseFrameBrief();
        void HoldFrameBrief(const char* text, unsigned duration);
        void LoadMissionText(const std::string& table);
        std::map<std::string, std::string> m_CaptionText;
        std::map<int, CAudioVoice> m_Slots;
        std::map<int, CVector> m_VoicePositions;
        std::map<std::string, std::pair<fs::path, unsigned>> m_SpeechEntries;
        void IndexMissionSpeech();
        void LoadVoice(int slot, const std::string& name);
        std::set<int> m_EndedSlots, m_ReleaseSlots, m_RetainedSlots;
        int m_nAudioMode = 0;
        void SampleAudio();
        std::map<int, std::string> m_Names;
        std::map<std::string, std::string> m_Lines;
        std::set<u32> m_SpeechIds;
        std::string m_DefaultSound;
        std::string ResolveMissionSound(std::string key) const;
        void Print(const std::string& s, unsigned ms, unsigned short flags = 1);
        void LoadSceneAssets(const std::string& scene);
        std::unique_ptr<CCutsceneData> m_pCutscene;
        std::vector<std::unique_ptr<sa::CCutsceneObject>> m_Objects;
        void BindCamera(const CCutsceneData& movie);
        void RenderObjects();
        void LoadCutsceneData(const std::string& scene);
        void StartCutscene(unsigned startMs = 0);
        void Synchronise(bool pause);
        void SkipCutscene();
        void FinishSkip();
        bool HasCutsceneFinished() const;
        void UpdateCutscene();
        void UpdateOffscreenActors();
        void DeleteCutsceneData();
        bool ProcessCutsceneCommands(scm::CRunningScript& t, const scm::tScriptCommand& d);
    };
} // namespace stories

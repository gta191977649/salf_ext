#include "Core/GameResources.h"
#include "Debug/DebugLog.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/Addresses.h"
#include "Cutscenes/CutsceneManager.h"
#include "World/World.h"
#include "Core/FileMgr.h"
#include "Installer/Installer.h"
#include "Installer/SpeechBank.h"
#include <cctype>
#include "Cutscenes/CutsceneData.h"
#include "Cutscenes/CutsceneAssets.h"
namespace stories
{
    CCutsceneMgr::CCutsceneMgr(CWorld& owner) : m_World(owner)
    {
        if (!owner.IsVcs())
        {
            LoadMissionText("MAIN");
            return;
        }
        auto bytes = install::SmallFile(ResourcePath("GAME_TEXT"));
        auto end = install::Word(bytes, 4) + 8;
        Require(end <= bytes.size(), "invalid GXT directory");
        for (u32 p = 8; p < end; p += 12)
        {
            auto table = install::GxtTable(bytes, install::NameAt(bytes, p, 8));
            for (auto& [key, text] : table)
                install::TranslateSubtitle(text);
            m_CaptionText.insert(table.begin(), table.end());
        }
        LoadMissionText("MAIN");
        std::string name;
        for (const auto index : {"SPEECH", "RESIDENT_SPEECH"})
        {
            std::ifstream speech(ResourcePath(index));
            while (speech >> name)
                m_Lines[name] = m_CaptionText.contains(name) ? m_CaptionText.at(name) : "";
        }
        const auto lookup = install::SmallFile(ResourcePath("MISSION_AUDIO"));
        Require(lookup.size() > 8 && lookup.size() % 4 == 0, "invalid mission audio directory");
        m_DefaultSound = install::NameAt(lookup, 0, 8);
        for (size_t p = 8; p < lookup.size(); p += 4)
            m_SpeechIds.insert(install::Word(lookup, p));
        Require(m_Lines.contains(m_DefaultSound) && m_SpeechIds.contains(install::SoundId(m_DefaultSound)),
                "invalid PS2 mission audio fallback");
        std::ifstream ext(ResourcePath("LINES"));
        while (ext >> name)
        {
            ext.get();
            std::getline(ext, m_Lines[name]);
            install::TranslateSubtitle(m_Lines[name]);
        }
        std::ifstream motions(ResourcePath("POSES"));
        m_Animations.Load(motions);
        m_Animations.BindHostStyles();
        if (const auto jaw = m_Animations.Find(0, 1); jaw && jaw->name == "jaw_test")
            m_JawClip = jaw->clip;
    }

    void CCutsceneMgr::IndexMissionSpeech()
    {
        const auto root = ResourcePath("SFX");
        std::ifstream slots(root / "pcm.tsv"), speech(root / "speech.tsv");
        std::map<unsigned, std::pair<fs::path, unsigned>> entries;
        const auto index = install::SmallFile(root / "bank2.sdt");
        const auto speechBase = (install::SmallFile(root / "bank0.sdt").size() +
                                 install::SmallFile(root / "bank1.sdt").size()) / 12;
        std::string header, path;
        Require(std::getline(slots, header) && index.size() % 12 == 0, "Bad speech directory");
        unsigned group, sample, id;
        while (slots >> group >> sample >> path >> id)
        {
            if (group == 0 && path == "audio/sfx/lcs0_0")
                m_PoliceSamples.try_emplace(sample, root / "lcs0_0", id);
            if (group != 2)
                continue;
            Require(sample < index.size() / 12 && path.starts_with("audio/sfx/lcs2_") &&
                        path.find_first_not_of("0123456789", 15) == std::string::npos,
                    "Bad speech entry");
            entries.try_emplace(sample, root / fs::path(path).filename(), id);
            const unsigned global = unsigned(speechBase) + sample;
            if (global == 0xF74 || global == 0xF75)
                m_PoliceSamples.emplace(global, entries.at(sample));
        }
        Require(slots.eof() && !entries.empty(), "Invalid LCS speech bank");
        std::string key;
        while (speech >> key >> sample)
        {
            Require(sample < index.size() / 12 && key.size() <= 8, "Invalid LCS speech ID");
            // Headerless samples have no decodable PCM entry. Keep those keys unsupported.
            if (const auto it = entries.find(sample); it != entries.end())
                m_SpeechEntries.try_emplace(key, it->second);
        }
        Require(speech.eof() && !m_SpeechEntries.empty(), "Missing LCS speech entries");
    }

    void CCutsceneMgr::LoadVoice(int slot, const std::string& name)
    {
        if (m_World.IsVcs())
            m_Slots[slot].Load(ResourcePath("AUDIO") / (name + ".wav"));
        else
        {
            const auto& [path, id] = m_SpeechEntries.at(name);
            m_Slots[slot].LoadBankEntry(path, id);
        }
    }

    std::string CCutsceneMgr::ResolveMissionSound(std::string key) const
    {
        // SLUS 0x1C65F0 uppercases the label before looking up its bank entry.
        for (char& ch : key)
            ch = char(std::toupper(static_cast<unsigned char>(ch)));
        if (!m_World.IsVcs())
            return m_SpeechEntries.contains(key) ? key : std::string{};
        if (!install::SpeechKey(key))
            return {};
        if (!m_SpeechIds.contains(install::SoundId(key)))
            return m_DefaultSound;
        return m_Lines.contains(key) ? key : std::string{};
    }

    void CCutsceneMgr::LoadMissionText(const std::string& table)
    {
        auto bytes = install::SmallFile(ResourcePath("GAME_TEXT"));
        std::istringstream f(install::ScriptText(install::GxtTable(bytes, "MAIN"), install::GxtTable(bytes, table),
                                                m_World.IsVcs() ? &m_TextLengths : nullptr));
        m_Messages.clear();
        m_GameText.clear();
        std::string key;
        while (std::getline(f, key, '\t'))
        {
            std::getline(f, m_Messages[key]);
            if (m_Messages[key].ends_with('\r'))
                m_Messages[key].pop_back();
            install::TranslateSubtitle(m_Messages[key]);
            auto& s = m_GameText[key];
            s = m_Messages[key];
            for (size_t i = 0; i + 2 < s.size();)
                if (s[i] == '~' && s[i + 2] == '~' && strchr("yYrRgGbBwWpPhHlL", s[i + 1]))
                    s.erase(i, 3);
                else
                    ++i;
        }
    }

    void CCutsceneMgr::SampleAudio()
    {
        if (m_PoliceVoice.Done())
            m_PoliceVoice.Close();
        if (!m_bPaused && !m_PoliceVoice.m_Device && !m_PoliceQueue.empty())
        {
            const auto sample = m_PoliceQueue.front();
            m_PoliceQueue.pop_front();
            try
            {
                const auto& [file, id] = m_PoliceSamples.at(sample);
                m_PoliceVoice.LoadBankEntry(file, id);
                m_PoliceVoice.Play();
            }
            catch (const std::exception& error)
            {
                m_PoliceVoice.Close();
                m_PoliceQueue.clear();
                m_World.m_Scripts.m_Log << "POLICE RADIO sample=" << sample << " failed " << error.what() << '\n';
            }
        }
        if (!m_Sounds.empty() && !m_bPaused && m_World.IsPedValid(m_World.m_Player.m_nActor))
        {
            const auto listener = m_World.GetPosition(m_World.m_Player.m_nActor);
            for (auto& [handle, sound] : m_Sounds)
                sound.Update(listener);
        }
        for (auto& tone : m_aScriptTones)
            if (tone.Done())
                tone.Close();
        if (m_PassedTune.Done())
        {
            m_World.m_Scripts.m_Log << "MISSION_TUNE complete " << (m_World.IsVcs() ? "MISCOM2" : "MISCOM") << "\n" << std::flush;
            m_PassedTune.Close();
        }
        m_EndedSlots.clear();
        for (auto& [n, v] : m_Slots)
            if (v.Done())
            {
                m_EndedSlots.insert(n);
                if (m_ReleaseSlots.erase(n))
                {
                    v.Close();
                    m_Names.erase(n);
                }
            }
    }

    void CCutsceneMgr::Print(const std::string& s, unsigned ms, unsigned short flags)
    {
        reinterpret_cast<void(__cdecl*)(const char*, unsigned, unsigned short, bool)>(sa::addr::AddMessageJump)(
            s.c_str(), ms, flags, false);
    }

    void CCutsceneMgr::LoadCutsceneData(const std::string& scene)
    {
        Require(!m_bLoaded && !m_bPlaying, "cutscene already active");
        if (!m_World.IsVcs())
        {
            LoadSceneAssets(scene);
            return;
        }
        const auto& assets = GetCutsceneAssets(scene);
        m_AnimationBlock = assets.block;
        m_Scene = scene;
        m_nSceneArea = assets.area;
        auto cinemaDir = ResourcePath("RETARGET") / assets.folder;
        CCutsceneData movie(ResourcePath("ANIM"), scene);
        std::ifstream g(cinemaDir / "actors.bin", std::ios::binary);
        char magic[4];
        u32 count = movie.m_Frames.size(), other, actors;
        static_assert(sizeof(Camera) == 32 && sizeof(Pose) == 24);
        BindCamera(movie);
        Require(g.read(magic, 4) && !memcmp(magic, "ACT2", 4) && g.read((char*)&other, 4) && other == count &&
                    g.read((char*)&actors, 4) && actors == assets.count && count == assets.frames,
                "actor tracks mismatch " + scene);
        m_aCast.clear();
        m_aCast.resize(actors);
        for (auto& a : m_aCast)
        {
            a.transforms.resize(count);
            Require(g.read((char*)&a.mid, 4) && g.read(a.clip, 16) && !a.clip[15] &&
                        g.read((char*)&a.endTick, 4) && a.endTick &&
                        g.read((char*)a.transforms.data(), sizeof(Pose) * count),
                    "missing poses");
            Require(a.IsPed() || (a.mid >= 19081 && a.mid <= 19084) || (a.mid >= 3136 && a.mid <= 3163),
                    "bad cast model");
            a.animation = assets.block.starts_with("vcsgrp") ? assets.folder + "_" + a.clip : std::string(a.clip);
            Require(a.animation.size() < 24, "animation name too long");
            Require(movie.m_Clips.contains(a.clip), "unbound cutscene clip " + std::string(a.clip));
            const auto faces = cinemaDir / "faces";
            if (a.IsPed() &&
                (a.mid == 17 || a.mid == 18 || fs::is_regular_file(faces / (std::string(a.clip) + ".bin"))))
                m_Faces[a.clip].Load(faces, a.clip, count);
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, CGameResources::Active().m_Bindings.LegacySlot(a.mid));
        }
        m_Cues.clear();
        for (auto& c : movie.m_Captions)
        {
            const auto& text = m_Messages.contains(c.key) ? m_Messages : m_CaptionText;
            Require(text.contains(c.key), "missing caption " + c.key);
            m_Cues.push_back({c.start, c.stop, text.at(c.key)});
        }
        m_World.m_Scripts.m_Log << "CUTS anim/cuts.img scene=" << scene << " clips=" << movie.m_Clips.size()
                                << " captions=" << m_Cues.size() << "\n"
                                << std::flush;
        m_Voice.Load(ResourcePath("AUDIO") / (scene + ".wav"));
        m_World.m_Scripts.m_Log << "OFFICE streaming models and animation\n" << std::flush;
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, m_AnimationBlock.c_str());
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        Require(m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_ANIMATION_LOADED, m_AnimationBlock.c_str()),
                "office IFP streaming");
        for (auto& a : m_aCast)
            Require(m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, CGameResources::Active().m_Bindings.LegacySlot(a.mid)),
                    "office asset " + std::to_string(a.mid));
        m_bLoaded = true;
        m_World.m_Scripts.m_Log << "OFFICE loaded camera=" << count << " actors=" << actors
                                << " voice_ms=" << m_Voice.GetLength() << "\n"
                                << std::flush;
    }

    void CCutsceneMgr::StartCutscene(unsigned startMs)
    {
        m_nAudioOffset = startMs;
        Require(m_bLoaded && !m_bPlaying, "invalid start");
        m_World.m_Camera.m_nDuration = 0;
        m_Clock.Reset(startMs);
        m_Sample = std::min<double>(m_Track.size() - 1, startMs * CCutsceneClock::SamplesPerSecond / 1000.);
        m_nIndex = unsigned(m_Sample);
        m_nNextCue = m_nValidClips = 0;
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, 0);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR, 0);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, m_World.m_Player.m_nActor, 0);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CHAR_POSITION, m_World.m_Player.m_nActor, 1);
        auto at = m_Track[m_nIndex].shot.eye;
        if (!m_pCutscene)
            m_World.SwapShells(m_nSceneArea, at);
        const int sceneArea = m_World.ApplySceneArea(m_nSceneArea);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
        for (auto& a : m_aCast)
        {
            auto p = a.transforms[m_nIndex].position;
            p.z += 1.f; // CUT actor origin is one unit above the camera origin.
            m_World.m_Scripts.m_Log << "OFFICE bind " << a.animation.c_str() << "\n" << std::flush;
            if (a.IsPed())
            {
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, CGameResources::Active().m_Bindings.LegacySlot(a.mid), p.x, p.y, p.z,
                                                      sa::tScriptOutput{0});
                a.handle = m_World.m_ScriptEngine.GetResult();
                Require(a.handle > 0, "office actor");
                debug::CDebugLog::Created("Cutscene actor");
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_AREA_VISIBLE, a.handle, sceneArea);
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COLLISION, a.handle, 0);
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CHAR_POSITION, a.handle, 1);
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, a.handle, 0.f);
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_PLAY_ANIM_NON_INTERRUPTABLE, a.handle,
                                                      a.animation.c_str(), m_AnimationBlock.c_str(), 1000.f, 0, 0,
                                                      0, 1, -1);
            }
            else
            {
                // SALF relocates the model table; use the table read by CObject::Init.
                Require(memcmp(reinterpret_cast<void*>(sa::addr::ModelTableInstruction), "\x8b\x14\x8d", 3) == 0,
                        "unknown CObject::Init");
                uintptr_t* table = nullptr;
                memcpy(&table, reinterpret_cast<void*>(sa::addr::ModelTableOperand), sizeof(table));
                auto info = table[a.mid];
                Require(info, "missing prop info");
                // The streamed COL may be unloaded when switching to area 2.
                // Give non-physical props persistent, non-owning bounds in that case.
                if (!*reinterpret_cast<uintptr_t*>(info + 0x14))
                {
                    struct Bounds
                    {
                        CVector min{-1, -1, -1}, max{1, 1, 1}, center{};
                        float radius = 1.74f;
                        u32 flags = 0x400;
                        void* data = nullptr;
                    };
                    static_assert(sizeof(Bounds) == 48);
                    static std::map<int, Bounds> fallback;
                    reinterpret_cast<void(__thiscall*)(void*, void*, bool)>(sa::addr::SetColModel)(
                        reinterpret_cast<void*>(info), &fallback[a.mid], false);
                    m_World.m_Scripts.m_Log << "OFFICE static bounds " << a.mid << "\n" << std::flush;
                }
                Require(*reinterpret_cast<uintptr_t*>(info + 0x14) != 0, "missing prop bounds");
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_OBJECT, a.mid, p.x, p.y, p.z,
                                                      sa::tScriptOutput{0});
                a.handle = m_World.m_ScriptEngine.GetResult();
                Require(a.handle > 0, "office prop");
                debug::CDebugLog::Created("Cutscene object");
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_AREA_VISIBLE, a.handle, sceneArea);
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COLLISION, a.handle, 0);
            }
        }
        m_World.m_Camera.Aim(m_World.m_ScriptEngine, m_Track[m_nIndex].shot);
        m_bSkipped = false;
        m_nSkipFadeEnd = 0;
        m_World.m_bControlReady = false;
        m_bPlaying = true;
        m_Voice.Play(m_nAudioOffset);
        m_LastSample = std::chrono::steady_clock::now();
        m_World.m_Scripts.m_Log << "CUTSCENE started scene=" << m_Scene << " duration=" << m_Voice.GetLength()
                                << "\n"
                                << std::flush;
        m_World.m_Scripts.m_Log << "OFFICE started\n" << std::flush;
    }

    void CCutsceneMgr::Synchronise(bool pause)
    {
        if (m_bPaused == pause)
            return;
        m_bPaused = pause;
        if (!pause && m_bPlaying)
        {
            m_Clock.Reset(m_Sample * 1000. / CCutsceneClock::SamplesPerSecond);
            m_LastSample = std::chrono::steady_clock::now();
        }
        auto apply = [&](CAudioVoice& v)
        {
            if (v.m_Device && v.m_bPlayed && !v.Done())
                (pause ? waveOutPause : waveOutRestart)(v.m_Device);
        };
        apply(m_Voice);
        apply(m_PassedTune);
        apply(m_PoliceVoice);
        apply(m_EndGameTune);
        for (auto& tone : m_aScriptTones)
            apply(tone);
        for (auto& [handle, sound] : m_Sounds)
            sound.Pause(pause);
        for (auto& [n, v] : m_Slots)
            apply(v);
    }

    void CCutsceneMgr::SkipCutscene()
    {
        if (!m_bPlaying || m_bSkipped || m_nSkipFadeEnd)
            return;
        m_World.m_bSkipPending = false;
        if (!m_World.IsVcs())
        {
            // LCS keeps the scene playing during the skip fade. The resident
            // script waits for completion and owns the next fade-in.
            constexpr int fadeMs = 1000;
            m_nSkipFadeEnd = m_World.m_Scripts.m_VM.m_nClock + fadeMs;
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DO_FADE, fadeMs, 0);
            m_World.m_Scripts.m_Log << "CUTSCENE skip fade scene=" << m_Scene
                                    << " start=" << m_World.m_Scripts.m_VM.m_nClock << std::endl;
            return;
        }
        FinishSkip();
    }

    void CCutsceneMgr::FinishSkip()
    {
        if (m_nSkipFadeEnd)
        {
            m_nSkipFadeEnd = 0;
            m_Sample = double(m_Track.size() - 1);
        }
        m_bSkipped = true;
        m_Voice.Close();
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_PRINTS);
        m_World.m_Scripts.m_Log << "SKIP office frame=" << m_nIndex << " subtitles=" << m_nNextCue << "\n"
                                << std::flush;
    }

    bool CCutsceneMgr::HasCutsceneFinished() const
    {
        return m_bPlaying && !m_nSkipFadeEnd && (m_bSkipped || (m_Voice.Done() && m_nIndex + 1 == m_Track.size()));
    }

    void CCutsceneMgr::UpdateCutscene()
    {
        if (!m_bPlaying || m_bSkipped || m_bPaused)
            return;
        if (m_nSkipFadeEnd && m_World.m_Scripts.m_VM.m_nClock >= m_nSkipFadeEnd &&
            !m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_FADING_STATUS))
        {
            FinishSkip();
            return;
        }
        auto now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double, std::milli>(now - m_LastSample).count();
        m_LastSample = now;
        bool finished = m_Voice.Done();
        auto ms =
            finished ? m_Voice.GetLength() : std::min(m_Voice.GetLength(), m_Voice.GetPosition() + m_nAudioOffset);
        unsigned prev = m_nIndex;
        m_Sample = std::min<double>(m_Clock.Advance(elapsed, ms, finished), m_Track.size() - 1);
        m_nIndex = unsigned(m_Sample);
        if (finished)
            ms = unsigned(m_Sample * 1000. / CCutsceneClock::SamplesPerSecond);
        unsigned next = std::min<unsigned>(m_nIndex + 1, m_Track.size() - 1);
        float fraction = float(m_Sample - m_nIndex);
        auto& shot = m_Track[m_nIndex];
        auto& target = m_Track[next].shot;
        float blend = m_ShotStarts[next] ? 0.f : fraction;
        m_World.m_Camera.Aim(m_World.m_ScriptEngine, {shot.shot.eye + (target.eye - shot.shot.eye) * blend,
                                                      shot.shot.aim + (target.aim - shot.shot.aim) * blend});
        // SA evaluates the request on its next camera tick. A 1 ms request can
        // expire first, alternating the authored FOV with SA's default 70 degrees.
        // Equal endpoints hold this sample without smoothing across a camera cut.
        // Renew on each update and cancel the hold in DeleteCutsceneData.
        constexpr int fovHoldMs = 1000;
        const float fov = shot.fov + (m_Track[next].fov - shot.fov) * blend;
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CAMERA_SET_LERP_FOV, fov, fov, fovHoldMs, 0);
        unsigned clips = 0;
        for (auto& object : m_Objects)
        {
            object->Update(float(m_Sample / CCutsceneClock::SamplesPerSecond));
            ++clips;
        }
        for (auto& a : m_aCast)
        {
            auto& pose = a.transforms[m_nIndex];
            auto& to = a.transforms[next];
            auto delta = to.position - pose.position;
            // A hidden prop can be parked several metres away in a single key.
            float t = delta.GetLength() > .5f ? 0.f : fraction;
            auto p = pose.position + delta * t;
            p.z += 1.f;
            if (a.IsPed())
            {
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, a.handle, p.x,
                                                      p.y, p.z);
                if (auto it = m_Faces.find(a.clip); it != m_Faces.end())
                    it->second.Update(a.handle, CGameResources::Active().m_Bindings.LegacySlot(a.mid), m_nIndex, blend);
                if (m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_PLAYING_ANIM, a.handle,
                                                          a.animation.c_str()))
                {
                    // The director owns this association. If SA also adds its
                    // simulation step, the next seek can move a limb backwards.
                    m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_ANIM_SPEED, a.handle,
                                                          a.animation.c_str(), 0.f);
                    m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_ANIM_CURRENT_TIME, a.handle,
                                                          a.animation.c_str(),
                                                          std::min(.99998f, float(m_Sample / a.endTick)));
                    clips++;
                }
            }
            else
            {
                m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_OBJECT_COORDINATES, a.handle, p.x, p.y, p.z);
                auto angle = [t](float from, float end) { return from + std::remainder(end - from, 360.f) * t; };
                m_World.m_ScriptEngine.ExecuteCommand(
                    sa::COMMAND_SET_OBJECT_ROTATION, a.handle, angle(pose.angles.x, to.angles.x),
                    angle(pose.angles.y, to.angles.y), angle(pose.angles.z, to.angles.z));
            }
        }
        if (m_nIndex / 600 != prev / 600 || clips != m_nValidClips ||
            (m_nIndex + 1 == m_Track.size() && prev != m_nIndex))
            m_World.m_Scripts.m_Log << "OFFICE frame=" << m_nIndex << " audio=" << ms << " anims=" << clips
                                    << " subtitles=" << m_nNextCue << "\n"
                                    << std::flush;
        if (m_nIndex / 600 != prev / 600 || (!m_nValidClips && clips) ||
            (m_nIndex + 1 == m_Track.size() && prev != m_nIndex))
        {
            size_t vertices = 0;
            for (auto& [key, face] : m_Faces)
                vertices += face.m_Ids.size();
            auto applied = [&](const char* name)
            { return m_Faces.contains(name) ? m_Faces.at(name).m_nApplied : 0; };
            m_World.m_Scripts.m_Log << "FACE sample=" << m_nIndex << " victor=" << applied("csplr")
                                    << " jerry=" << applied("csjerry") << " vertices=" << vertices
                                    << " tracks=" << m_Faces.size() << "\n"
                                    << std::flush;
        }
        m_nValidClips = clips;
        while (m_nNextCue < m_Cues.size() && ms >= m_Cues[m_nNextCue].from)
        {
            auto& c = m_Cues[m_nNextCue++];
            if (ms < c.to)
                Print(c.text, c.to - ms);
        }
    }

    void CCutsceneMgr::UpdateOffscreenActors()
    {
        // SA always evaluates native cutscene objects, but the retargeted
        // cast uses peds. CEntity::UpdateAnim can cull these using the old
        // camera. Resolve the current pose before rendering a new shot.
        if (!m_bPlaying || m_bPaused || m_bSkipped || !m_nValidClips)
            return;
        for (const auto& actor : m_aCast)
        {
            if (!actor.IsPed())
                continue;
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor.handle);
            if (!ped || !(*reinterpret_cast<const unsigned*>(ped + sa::addr::EntityFlagsOffset) &
                          sa::addr::EntityOffscreen))
                continue;
            auto clump = *reinterpret_cast<void**>(ped + 0x18);
            if (!clump)
                continue;
            // Zero delta avoids advancing any associations a second time.
            reinterpret_cast<void(__cdecl*)(void*, float, bool)>(sa::addr::RpAnimBlendClumpUpdateAnimations)(
                clump, 0.f, true);
            reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::UpdateRpHAnim)(ped);
        }
    }

    void CCutsceneMgr::DeleteCutsceneData()
    {
        Require(HasCutsceneFinished(), "premature cutscene clear");
        m_World.m_bControlReady = true;
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_HUD,
                                              int(!m_World.m_bHudHidden && !m_World.m_nHiddenHudOwner));
        m_World.UpdateRadar();
        m_Voice.Close();
        m_bPlaying = m_bLoaded = false;
        for (auto& [key, face] : m_Faces)
            face.Restore();
        for (auto& a : m_aCast)
        {
            m_World.m_ScriptEngine.ExecuteCommand(a.IsPed() ? sa::COMMAND_DELETE_CHAR : sa::COMMAND_DELETE_OBJECT,
                                                  a.handle);
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, CGameResources::Active().m_Bindings.LegacySlot(a.mid));
        }
        m_Faces.clear();
        m_aCast.clear();
        if (!m_pCutscene)
        {
            m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ANIMATION, m_AnimationBlock.c_str());
            m_World.SwapShells(m_World.m_nArea, m_World.GetPosition(m_World.m_Player.m_nActor));
        }
        m_Objects.clear();
        m_pCutscene.reset();
        m_World.m_Scripts.m_Log << "CUTSCENE released scene=" << m_Scene << " frame=" << m_nIndex
                                << " skipped=" << m_bSkipped << std::endl;
        m_World.ApplySceneArea(m_World.m_nArea);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CHAR_POSITION, m_World.m_Player.m_nActor, 0);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, m_World.m_Player.m_nActor, 1);
        m_World.m_ScriptEngine.ExecuteCommand(sa::COMMAND_CAMERA_SET_LERP_FOV, 70.f, 70.f, 1, 0);
        m_World.m_Scripts.m_Log << "OFFICE cleared\n" << std::flush;
    }

    void CCutsceneMgr::BindCamera(const CCutsceneData& movie)
    {
        static_assert(sizeof(Camera) == sizeof(CCutsceneData::Frame));
        m_Track.resize(movie.m_Frames.size());
        m_ShotStarts = movie.m_ShotStarts;
        for (size_t i = 0; i < m_Track.size(); ++i)
            m_Track[i] = std::bit_cast<Camera>(movie.m_Frames[i]);
    }

    void CCutsceneMgr::RenderObjects()
    {
        if (m_bPlaying && !m_bSkipped)
            for (const auto& object : m_Objects)
                object->Render();
    }

    void CCutsceneMgr::LoadSceneAssets(const std::string& scene)
    {
        Require(!m_pCutscene && !scene.empty() &&
                    scene.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_") ==
                        std::string::npos,
                "Invalid cutscene request");
        auto movie = std::make_unique<CCutsceneData>(ResourcePath("ANIM"), scene, true);
        Require(!movie->m_Frames.empty() && !movie->m_Cast.empty(), "Missing cutscene data");
        auto& log = m_World.m_Scripts.m_Log;
        const auto& origin = movie->m_aOrigin;
        std::vector<std::unique_ptr<sa::CCutsceneObject>> objects;
        for (auto entry : movie->m_Cast)
        {
            for (auto* key : {&entry.clip, &entry.name})
                for (auto& c : *key)
                    if (c >= 'A' && c <= 'Z')
                        c += 'a' - 'A';
            Require(movie->m_Clips.contains(entry.clip), "Missing animation " + entry.clip);
            auto asset = m_World.m_ModelInfo.Store().ReadCastModel(entry.name);
            log << "CAST model=" << entry.name << " slot=" << asset.slot << " txd=" << asset.texture << std::endl;
            Require(!asset.txd.empty(), "Missing cast textures");
            auto& actor = objects.emplace_back(std::make_unique<sa::CCutsceneObject>());
            actor->Load(asset.dff, asset.txd, movie->m_Clips.at(entry.clip),
                        {float(origin[0]), float(origin[1]), float(origin[2]) + 1.f}, log);
        }
        m_Cues.clear();
        for (const auto& cue : movie->m_Captions)
        {
            const auto& text = m_Messages.contains(cue.key) ? m_Messages : m_CaptionText;
            Require(text.contains(cue.key), "Missing caption " + cue.key);
            m_Cues.push_back({cue.start, cue.stop, text.at(cue.key)});
        }
        BindCamera(*movie);
        m_Voice.LoadStereo(
            install::DecodeStereoStream(install::SmallFile(ResourcePath("AUDIO") / "cutscene" / (scene + ".vb"))),
            32000);
        log << "CUTSCENE assets=" << scene << " actors=" << objects.size()
            << " cameraFrames=" << movie->m_Frames.size() << std::endl;
        m_Scene = scene;
        m_nSceneArea = m_World.m_nArea;
        m_pCutscene = std::move(movie);
        m_Objects = std::move(objects);
        m_bLoaded = true;
    }
} // namespace stories

#include "Scripts/ScriptImage.h"
#include "Cutscenes/CutsceneAssets.h"
#include "Cutscenes/CutsceneData.h"
// Exercise the same installer as the ASI in a disposable test tree.
#include "Installer/Installer.h"
#include "Installer/SpeechBank.h"
#include "Installer/TextureConverter.h"
using namespace vcs;
int main(int argc, char** argv)
try
{
    auto verifyPager = [](install::View wav)
    {
        Require(wav.size() == 44 + 7112 * 2 && install::Word(wav, 24) == 11025 &&
                    Hash256(Bytes(wav.begin() + 44, wav.end())) == "66d02c113002cc405d76d4b0cebc0ed75253673c7cd3a7647ef823e6801fa7f5",
                "incorrect pagermono PCM");
    };
    if (argc == 3 && std::string(argv[1]) == "--check-audio")
    {
        install::CISOReader disc(argv[2]);
        const auto sounds = install::FrontendSounds(disc);
        verifyPager(sounds.at("pager"));
        auto index = disc.Read(disc.Find("MODULES/CDSTREAM.IRX"));
        for (auto& stream : install::scriptStreams)
        {
            auto path = install::NameAt(index, 0x64b0 + 40 * stream.id, 40);
            std::replace(path.begin(), path.end(), '\\', '/');
            auto member = disc.Find(path.substr(1, path.size() - 3));
            Require(member.size == stream.size && Hash256(disc.Read(member)) == stream.hash,
                    "script audio stream mismatch");
        }
        std::cout << "Verified " << sounds.size() << " frontend/positional cues, pager PCM and "
                  << std::size(install::scriptStreams) << " script streams from the US ISO\n";
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--check")
    {
        const fs::path pack = "build/sandbox/update/gtavcs";
        Require(install::Ready(pack), "invalid core receipt");
        if (fs::exists(pack / "txd/loadsc0.txd"))
            for (unsigned i = 0; i < install::SplashCount; ++i)
            {
                auto name = "loadsc" + std::to_string(i);
                auto txd = install::SmallFile(pack / "txd" / (name + ".txd"));
                Require(install::Word(txd, 0) == 22 && install::Word(txd, 4) + 12 == txd.size() &&
                            install::NameAt(txd, 60, 32) == name && install::Word(txd, 132) == 0x02000200 &&
                            install::Word(txd, 140) == 512 * 512 * 4, "invalid loading dictionary");
            }
        CScriptImage image;
        image.Load(pack / "data", true);
        for (u32 i = 0; i < image.m_Segments.size(); ++i)
            image.LoadMission(i);
        const auto data = pack / "data";
        const auto anim = pack / "anim";
        const auto gxt = install::SmallFile(pack / "text/american.gxt");
        install::Text keys;
        for (unsigned i = 8; i < 8 + install::Word(gxt, 4); i += 12)
        {
            auto table = install::GxtTable(gxt, install::NameAt(gxt, i, 8));
            keys.insert(table.begin(), table.end());
        }
        for (auto [path, count] : {std::pair{"vcsicons.txd", 49u}, {"hud.txd", 68u}, {"emphud.txd", 12u},
                                  {"vcparticle.txd", 131u}, {"fonts.txd", 4u}})
        {
            auto txd = install::SmallFile(pack / "models" / path);
            Require(install::Word(txd, 0) == 22 && install::Word(txd, 4) + 12 == txd.size() &&
                        (install::Word(txd, 24) & 65535) == count, "invalid HUD dictionary");
            size_t p = 28;
            std::set<std::string> names;
            while (p + 12 <= txd.size() && install::Word(txd, p) == 21)
            {
                Require(names.insert(install::NameAt(txd, p + 32, 32)).second, "duplicate HUD name");
                p += 12 + install::Word(txd, p + 4);
            }
            if (std::string_view(path) == "fonts.txd")
                Require(names.contains("pagertext"), "missing VCS pager font");
            if (std::string_view(path) == "hud.txd")
                Require(names.contains("pager"), "missing VCS pager sprite");
            Require(p + 12 == txd.size() && names.size() == count, "invalid HUD records");
        }
        if (fs::is_regular_file(pack / "audio/sfx/pager.wav"))
        {
            verifyPager(install::SmallFile(pack / "audio/sfx/pager.wav"));
            for (const auto& stream : install::scriptStreams)
                Require(fs::file_size(pack / "audio/streams" / (std::string(stream.name) + ".vb")) == stream.size,
                        "invalid script stream");
        }
        auto sound = install::SmallFile(pack / "audio/MISCOM2.wav");
        Require(install::Word(sound, 24) == 32000 && install::Word(sound, 40) == 129024 * 4 &&
                    sound.size() == 129024 * 4 + 44 && std::any_of(sound.begin() + 44, sound.end(), [](u8 v) { return v != 0; }),
                "missing or silent mission tune");
        std::set<std::string> cinematics;
        unsigned captions = 0;
        for (auto& stream : install::sceneStreams)
        {
            const std::string key = stream.scene;
            CCutsceneData scene(anim, key);
            Require(cinematics.insert(key).second && !scene.m_Frames.empty() && !scene.m_Clips.empty(), "bad scene");
            Require(fs::file_size(pack / "audio" / (key + ".wav")) == 44 + stream.size / 16 * 56, "bad scene PCM");
            for (auto& c : scene.m_Captions)
            {
                Require(keys.contains(c.key), "missing GXT caption " + c.key);
                ++captions;
            }
        }
        CCutsceneData intro(anim, "INTRO");
        Require(intro.m_Clips.contains("intro_point") && cinematics.size() == 48, "scene inventory");
        auto scenes = ReadCutsceneIndex(data);
        for (auto& s : scenes)
        {
            auto file = pack / ".install/retarget" / s.folder / "actors.bin";
            std::ifstream in(file, std::ios::binary);
            u32 header[3];
            Require(in.read((char*)header, sizeof(header)) && !memcmp(header, "ACT2", 4) && header[1] == s.frames &&
                        header[2] == s.count && fs::file_size(file) == 12 + s.count * (24 + s.frames * 24) &&
                        cinematics.contains(s.key), "invalid actor binding " + s.key);
        }
        Require(!fs::exists(data / "story.dat") || scenes.size() == 48, "partial cast archive");
        std::cout << "Verified 49 archives, " << captions << " GXT captions, " << scenes.size()
                  << " actor sets, 4 HUD dictionaries, 131 particle textures and the completion cue\n";
        std::cout << "Verified installed core and " << image.m_Segments.size() << " segments\n";
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--upgrade-lab")
    {
        const fs::path root = "build/sandbox/update/gtavcs";
        install::CGameInstaller task(root);
        task.m_SourcePath = fs::absolute(argv[2]);
        task.Install();
        Require(install::Ready(root), "sandbox installation failed");
        std::cout << "Installed " << task.m_nWritten << " new files. Reused " << task.m_nReused << "\n";
        return 0;
    }
    Require(argc >= 2, "missing test directory");
    fs::path root = fs::absolute(argv[1]).lexically_normal();
    Require(root.parent_path() == fs::absolute("build").lexically_normal() &&
                root.filename().string().starts_with("iso-test-"),
            "not a test path");
    std::string last;
    bool cancel = false;
    auto update = [&](const std::string& file, uint64_t n, uint64_t total)
    {
        if (file != last)
        {
            std::cout << n << "/" << total << " " << file << std::endl;
            last = file;
        }
        if (argc >= 3 && file == argv[2])
            cancel = true;
    };
    install::CGameInstaller task(root, update, [&]() { return cancel; });
    task.m_bConsent = argc >= 3 && std::string(argv[2]) == "--repair";
    task.Install();
    Require(install::Ready(root), "missing core");
    CScriptImage im;
    im.Load(root / "data", true);
    for (u32 i = 0; i < im.m_Segments.size(); i++)
        im.LoadMission(i);
    std::cout << "Loaded " << im.m_Segments.size() << " segments. Written " << task.m_nWritten << ", reused "
              << task.m_nReused << std::endl;
}
catch (const install::Cancelled&)
{
    return 2;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << std::endl;
    return 1;
}

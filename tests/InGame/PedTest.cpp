#include "Core/Game.h"
#include "Animation/AnimBlendAssociation.h"
#include "Platform/SA/Addresses.h"

namespace stories
{
    namespace
    {
        // Read the last rendered matrices, not a pose recomputed from the IFP.
        struct tSkinMatrix
        {
            CVector right;
            u32 flags;
            CVector up;
            u32 pad1;
            CVector at;
            u32 pad2;
            CVector pos;
            u32 pad3;
        };
        static_assert(sizeof(tSkinMatrix) == 64);

        void PlayPartial(void* clump, const char* bank, const char* name)
        {
            auto block = reinterpret_cast<void*(__cdecl*)(const char*)>(sa::addr::GetAnimationBlock)(bank);
            Require(block, "ped test animation block");
            auto clip = reinterpret_cast<void*(__cdecl*)(const char*, void*)>(sa::addr::GetAnimation)(name, block);
            Require(clip, "ped test animation");
            auto blend = reinterpret_cast<void*(__cdecl*)(void*, void*, int, float)>(sa::addr::BlendAnimation);
            Require(blend(clump, clip, 0x1c, 8.f), "ped test partial blend");
        }
    } // namespace

    void CGame::TestCrowd(unsigned ms, int model)
    {
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const auto centre = world.GetPosition(world.m_Player.m_nActor) + CVector{0, 5.f, 0};
        world.m_Camera.Aim(engine, {centre + CVector{0, 10.f, 3.f}, centre});
        if (!m_aCrowdTestPeds.front())
        {
            // Reuse the final streamed model to exercise many independent hierarchies
            // sharing geometry. No mission runs while the world test owns the actors.
            for (unsigned i = 0; i < m_aCrowdTestPeds.size(); ++i)
            {
                const auto p = centre + CVector{(float(i % 6) - 2.5f) * 1.25f, float(i / 6) - 1.5f, 0};
                engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, model, p.x, p.y, p.z, sa::tScriptOutput{0});
                auto& handle = m_aCrowdTestPeds[i];
                handle = engine.GetResult();
                Require(handle > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, handle),
                        "ped crowd creation");
                engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, handle, -1);
            }
            m_nPedStart = ms;
            m_nPedSample = 0;
            return;
        }
        const unsigned elapsed = ms - m_nPedStart;
        if (elapsed < 250)
            return;
        for (int handle : m_aCrowdTestPeds)
        {
            auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(handle);
            Require(ped, "ped crowd actor");
            auto clump = *reinterpret_cast<void* const*>(ped + sa::addr::EntityClump);
            Require(clump, "ped crowd clump");
            auto hier = reinterpret_cast<const u8*(__cdecl*)(void*)>(sa::addr::GetAnimHierarchyFromSkinClump)(clump);
            Require(hier && *reinterpret_cast<const int*>(hier + 4) == 32, "ped crowd skeleton");
            auto matrices = *reinterpret_cast<const tSkinMatrix* const*>(hier + 8);
            Require(matrices, "ped crowd matrices");
            for (unsigned i = 0; i < 32; ++i)
            {
                const auto& m = matrices[i];
                for (auto axis : {m.right, m.up, m.at})
                    Require(std::abs(axis.GetLength() - 1.f) < .05f, "ped crowd bone scale");
                Require(m.pos.GetLength() < 100000.f, "ped crowd bone translation");
            }
        }
        if (!m_nPedSample++)
            VcsSnapshot(720300);
        if (elapsed < 2500)
            return;
        for (int handle : m_aCrowdTestPeds)
            engine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, handle);
        engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
        engine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
        m_bWorldDone = true;
        m_Output << "PED_CROWD actors=" << m_aCrowdTestPeds.size() << " bones=32 samples=" << m_nPedSample
                 << "\nPED_TEST end\n" << std::flush;
    }

    void CGame::PedTest(unsigned ms)
    {
        const auto& info = m_pWorld->m_ModelInfo;
        const int models[] = {info.GetModelId(11), info.GetModelId(135), info.GetModelId(17)};
        if (m_nPedIndex == std::size(models))
            return TestCrowd(ms, models[std::size(models) - 1]);
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const int model = models[m_nPedIndex];
        if (!m_bWorldStarted)
        {
            m_bWorldStarted = true;
            engine.ExecuteCommand(sa::COMMAND_REQUEST_ANIMATION, "vcposes");
            m_Output << "PED_TEST start\n";
        }
        if (m_nProbeActor < 0)
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            Require(engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model), "ped test streaming");
            auto at = world.GetPosition(world.m_Player.m_nActor);
            engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, model, at.x + 1.7f, at.y, at.z, sa::tScriptOutput{0});
            m_nProbeActor = engine.GetResult();
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, m_nProbeActor, 0.f);
            engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, m_nProbeActor, -1);
            m_nPedStart = ms;
            m_nPedSample = 0;
        }
        const unsigned elapsed = ms - m_nPedStart;
        auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(m_nProbeActor);
        Require(ped && *reinterpret_cast<const short*>(ped + 0x22) == model, "ped test actor");
        auto clump = *reinterpret_cast<void* const*>(ped + 0x18);
        Require(clump, "ped test clump");
        const auto at = world.GetPosition(m_nProbeActor);
        auto target = at + CVector{0, 0, .68f};
        world.m_Camera.Aim(engine, {target + CVector{.24f, .65f, .04f}, target});
        const unsigned id = 720000 + m_nPedIndex * 100;
        if (elapsed >= 1100 && m_Captures.insert(id).second)
            PlayPartial(clump, "ped", "factalk");
        if (elapsed >= 4100 && m_Captures.insert(id + 1).second)
            PlayPartial(clump, "vcposes", "v1");
        if (elapsed >= 5700 && m_Captures.insert(id + 2).second)
            engine.ExecuteCommand(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD, m_nProbeActor, at.x, at.y + 6.f, at.z, 4, -1);
        for (auto time : {800u, 1580u, 4600u, 6850u})
            if (elapsed >= time && m_Captures.insert(id + time / 100).second)
                VcsSnapshot(id + time / 100);
        if (elapsed >= 400 && elapsed >= m_nPedSample)
        {
            auto hier = reinterpret_cast<const u8*(__cdecl*)(void*)>(sa::addr::GetAnimHierarchyFromSkinClump)(clump);
            Require(hier && *reinterpret_cast<const int*>(hier + 4) == 32, "ped test skeleton");
            const auto matrices = *reinterpret_cast<const tSkinMatrix* const*>(hier + 8);
            auto index = reinterpret_cast<int(__cdecl*)(const u8*, int)>(sa::addr::RpHAnimIDGetIndex);
            int h = index(hier, 5), j = index(hier, 8);
            Require(matrices && unsigned(h) < 32 && unsigned(j) < 32, "ped test head and jaw");
            const auto& head = matrices[h];
            const auto& jaw = matrices[j];
            auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(sa::addr::GetAssociation);
            if (auto gum = find(clump, "facgum"); gum && gum->amount > 0.f)
                m_Output << "PED_FACGUM model=" << model << " ms=" << elapsed << " blend=" << gum->amount << '\n';
            m_Output << "PED_TEST model=" << model << " ms=" << elapsed << " y=" << at.y << " relative";
            for (auto axis : {jaw.right, jaw.up, jaw.at, jaw.pos - head.pos})
                for (auto base : {head.right, head.up, head.at})
                    m_Output << ' ' << axis.x * base.x + axis.y * base.y + axis.z * base.z;
            m_Output << '\n';
            m_nPedSample = elapsed + 32;
        }
        if (elapsed < 7400)
            return;
        engine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, m_nProbeActor);
        m_nProbeActor = -1;
        if (++m_nPedIndex == std::size(models))
            engine.ExecuteCommand(sa::COMMAND_REMOVE_ANIMATION, "vcposes");
        else
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
    }
} // namespace stories

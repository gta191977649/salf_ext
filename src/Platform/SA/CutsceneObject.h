#pragma once
#include "Platform/SA/Clump.h"
#include "Cutscenes/CutsceneData.h"

namespace stories::sa
{
    class CCutsceneObject : public CClump
    {
    public:
        void Load(Bytes& model, Bytes& texture, const CCutsceneData::tTracks& tracks, CVector origin,
                  std::ostream& log);
        void Update(float seconds);
        void Render() const;

    private:
        struct tBinding
        {
            void* frame;
            const CCutsceneData::tTrack* track;
            CVector resetPosition;
        };
        void* m_pHierarchy = nullptr;
        CVector m_Origin;
        std::vector<tBinding> m_Bindings;
        std::vector<void*> m_Bones;
    };
} // namespace stories::sa

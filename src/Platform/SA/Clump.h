#pragma once
#include "Core/Vector.h"

namespace stories::sa
{
    class CClump
    {
    public:
        CClump() = default;
        CClump(const CClump&) = delete;
        CClump& operator=(const CClump&) = delete;
        ~CClump();
        void Load(Bytes& model, Bytes& texture);
        void Place(CVector position, CVector forward);
        void Render() const;

    protected:
        void* m_pClump = nullptr;
        void* m_pRoot = nullptr;

    private:
        void* m_pDictionary = nullptr;
    };
} // namespace stories::sa

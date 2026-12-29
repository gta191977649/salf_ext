#pragma once
#include "Core/General.h"
namespace stories
{
    class CScriptHandles
    {
        std::map<int, uint64_t> m_Owners;

    public:
        void Register(int handle, uint64_t owner)
        {
            m_Owners.insert_or_assign(handle, owner);
        }
        bool Contains(int handle) const
        {
            return m_Owners.contains(handle);
        }
        bool Remove(int handle)
        {
            return m_Owners.erase(handle) != 0;
        }
        std::vector<int> Release(uint64_t owner)
        {
            std::vector<int> removed;
            for (auto it = m_Owners.begin(); it != m_Owners.end();)
            {
                if (it->second != owner)
                {
                    ++it;
                    continue;
                }
                removed.push_back(it->first);
                it = m_Owners.erase(it);
            }
            return removed;
        }
        const auto& Entries() const
        {
            return m_Owners;
        }
    };
} // namespace stories

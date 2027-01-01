#pragma once
#include "Platform/SA/Addresses.h"
#include "Platform/SA/ScriptOpcodes.h"
#include "Core/General.h"
namespace stories::sa
{
    struct tScriptOutput
    {
        unsigned short index;
    };
    class CScriptEngine
    {
    public:
        alignas(8) u8 m_aThread[0xe0]{};
        u8 m_aData[256]{};
        size_t m_nOffset = 0;
        std::function<void(sa::eScriptCommands, const CScriptEngine&)> m_Observe;
        template <class T> void Push(T v)
        {
            Require(m_nOffset + sizeof(v) <= sizeof m_aData, "SA command capacity");
            memcpy(m_aData + m_nOffset, &v, sizeof(v));
            m_nOffset += sizeof(v);
        }
        void Add(int v)
        {
            Push<u8>(1);
            Push<int>(v);
        }
        void Add(float v)
        {
            Push<u8>(6);
            Push<float>(v);
        }
        void Add(tScriptOutput dest)
        {
            Push<u8>(3);
            Push<uint16_t>(dest.index);
        }
        void Add(const char* str)
        {
            auto len = strlen(str);
            Require(len < 128, "SA string length");
            Push<u8>(14);
            Push<u8>(u8(len));
            for (; *str; str++)
                Push<char>(*str);
        }
        template <class... Args> bool ExecuteCommand(sa::eScriptCommands op, Args... args)
        {
            m_nOffset = 0;
            Push(op);
            (Add(args), ...);
            static_assert(sizeof(void*) == 4);
            reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::InitialiseScript)(m_aThread);
            u8* ptr = m_aData;
            memcpy(m_aThread + 0x10, &ptr, 4);
            memcpy(m_aThread + 0x14, &ptr, 4);
            reinterpret_cast<int(__thiscall*)(void*)>(sa::addr::ProcessOneCommand)(m_aThread);
            memcpy(&ptr, m_aThread + 0x14, 4);
            Require(ptr == m_aData + m_nOffset, "SA parameter mismatch opcode " + std::to_string(op));
            if (m_Observe)
                m_Observe(op, *this);
            return m_aThread[0xc5] != 0;
        }
        int GetResult(int i = 0) const
        {
            int r;
            memcpy(&r, m_aThread + 0x3c + i * 4, 4);
            return r;
        }
        float GetFloatResult(int i) const
        {
            return std::bit_cast<float>(GetResult(i));
        }
    };

} // namespace stories::sa

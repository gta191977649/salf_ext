#include "Core/General.h"
#include <windows.h>
#include <bcrypt.h>
namespace stories
{
    void Require(bool ok, const std::string& msg)
    {
        if (!ok)
            throw std::runtime_error(msg);
    }

    std::string Hash256(const Bytes& bytes)
    {
        BCRYPT_ALG_HANDLE h = nullptr;
        Require(BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0, "SHA256 unavailable");
        u8 out[32]{};
        BCRYPT_HASH_HANDLE digest = nullptr;
        auto result = BCryptCreateHash(h, &digest, nullptr, 0, nullptr, 0, 0);
        if (!result)
            result = BCryptHashData(digest, const_cast<u8*>(bytes.data()), (ULONG)bytes.size(), 0);
        if (!result)
            result = BCryptFinishHash(digest, out, 32, 0);
        if (digest)
            BCryptDestroyHash(digest);
        BCryptCloseAlgorithmProvider(h, 0);
        Require(result == 0, "SHA256 failed");
        std::string text;
        for (u8 v : out)
        {
            text += "0123456789abcdef"[v >> 4];
            text += "0123456789abcdef"[v & 15];
        }
        return text;
    }
} // namespace stories

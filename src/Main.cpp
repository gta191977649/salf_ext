#include "Platform/SA/Host.h"
BOOL WINAPI DllMain(HMODULE self, DWORD why, LPVOID)
{
    if (why == DLL_PROCESS_ATTACH)
        stories::host::Attach(self);
    return TRUE; // The probe must stay loaded for the process lifetime.
}

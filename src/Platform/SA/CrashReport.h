#pragma once

namespace stories::host::crash
{
    void Install(void* module, bool background);
    void Arm();
    void Snapshot();
    [[noreturn]] void Stop(const char* reason);
} // namespace stories::host::crash

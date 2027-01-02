#pragma once

namespace stories::host::setup
{
    class CDisplaySettings
    {
    public:
        static void Install();
        static bool Option(int direction, int accept);
        static void Update();
        static bool HasNativePage();
    };
} // namespace stories::host::setup

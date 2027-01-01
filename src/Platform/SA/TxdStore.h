#pragma once

namespace stories::host
{
    struct tIconFrame
    {
        int left, top, right, bottom, width, height;
    };

    class CTxdStore
    {
    public:
        static void Install();
        static void DiscardQueuedShadows();
        static void PrepareFxShutdown();
        static void BeforeWorldChange();
        static void AfterWorldChange();
        static void ReportUsage();
        static void* WeaponIcon(int model);
        static tIconFrame MeasureIcon(void* texture);
    };
}

#pragma once

namespace stories::host
{
    class CTxdStore
    {
    public:
        static void BeforeWorldChange();
        static void AfterWorldChange();
        static void ReportUsage();
    };
}

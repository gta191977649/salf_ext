#pragma once

namespace vcs::host
{
    class CTxdStore
    {
    public:
        static void BeforeWorldChange();
        static void AfterWorldChange();
        static void ReportUsage();
    };
}

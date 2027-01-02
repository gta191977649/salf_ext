#include "Installer/ScriptInventory.h"
#include "Scripts/Script.h"
#include <sstream>
namespace stories::install
{
    size_t CScriptInventory::Write(const scm::CScriptImage& image, std::ostream& output,
                                   const std::function<void()>& poll, int segment, bool fromHeader)
    {
        scm::CScriptVM vm(image);
        size_t total = 0;
        const int segments = int(image.m_Offsets.size()) - 1;
        for (int id = -1; id < segments; id++)
        {
            scm::CRunningScript t;
            t.m_nMissionId = id;
            t.m_nCurrentIP = id == -1 ? (fromHeader ? 0 : image.m_nEntry) : image.m_Offsets[id];
            u32 end = image.m_Offsets[id + 1];
            size_t count = 0;
            while (t.m_nCurrentIP < end)
            {
                if (!(count % 2048) && poll)
                    poll();
                try
                {
                    auto d = vm.ReadCommand(t);
                    Require(d.next > t.m_nCurrentIP && d.next <= end, "invalid SCM instruction boundary");
                    if (fromHeader || segment == id)
                        output << Describe(t, d) << "\n";
                    // The full inventory also includes the executable jumps over the SCM header tables.
                    if (id == -1 && t.m_nCurrentIP < image.m_nEntry)
                    {
                        Require(d.operation == scm::eOperation::Jump, "unexpected SCM header instruction");
                        const auto target = u32(d.args.at(0).AsInt());
                        Require(target >= d.next && target <= image.m_nEntry, "invalid SCM header jump");
                        t.m_nCurrentIP = target;
                    }
                    else
                        t.m_nCurrentIP = d.next;
                    count++;
                }
                catch (const std::exception& e)
                {
                    std::ostringstream reason;
                    reason << id << " ip=0x" << std::hex << t.m_nCurrentIP << " " << e.what() << "\n";
                    throw std::runtime_error(reason.str());
                }
            }
            Require(t.m_nCurrentIP == end, "crossed segment boundary");
            total += count;
        }
        Require(output.good(), "Cannot write SCM inventory");
        return total;
    }
} // namespace stories::install

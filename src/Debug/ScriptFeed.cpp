#include "Debug/DebugFeed.h"
#include <algorithm>

namespace stories::debug
{
    // Only completed source instructions enter the summary. An adapter may use
    // several SA commands (or none) to perform the same action.
    void CDebugFeed::Observe(scm::eOperation op, CScriptDebugger& debugger)
    {
        using enum scm::eOperation;
        if (debugger.m_History.empty())
            return;
        const auto& event = debugger.m_History.back();
        if (!event.site.id || event.status >= scm::eOpcodeStatus::Missing)
            return;

        const auto& args = event.args;
        const int handle = args.empty() ? -1 : args.front().before.AsInt();
        auto queue = [&](scm::eOperation group, const char* category, eFeedTone tone = eFeedTone::Text)
        {
            auto it = std::find_if(m_Summaries.begin(), m_Summaries.end(),
                                   [&](const auto& s) { return s.group == group && s.row.tone == tone; });
            if (it == m_Summaries.end())
            {
                auto& summary = m_Summaries.emplace_back();
                summary.group = group;
                summary.category = category;
                summary.row.tone = tone;
                summary.row.batch = event.site.id;
                it = m_Summaries.end() - 1;
            }
            ++it->count;
            it->pending = event;
        };
        auto created = [&](scm::eOperation group)
        {
            if (args.empty() || !args.back().written)
                return;
            const int output = args.back().after.AsInt();
            if (output == -1)
                return queue(group, "CREATE FAILED", eFeedTone::Warning);
            if (group == CreateChar || group == CreateCar || group == CreatePlayer)
                m_Dead.erase({group, output});
            debugger.Created(output);
            queue(group, "CREATE", eFeedTone::Success);
        };
        auto death = [&](scm::eOperation group, bool aliveTest)
        {
            if (handle < 0 || event.raw < 0)
                return;
            const auto key = std::pair{group, handle};
            const bool dead = (event.raw != 0) != aliveTest;
            if (!dead || (group != CreatePlayer && !event.subjectExists))
            {
                m_Dead.erase(key);
                return;
            }
            if (m_Dead.insert(key).second)
                queue(group, "DEATH");
        };
        switch (op)
        {
        case CreatePlayer:
        case VcsCreatePlayer:
            return created(CreatePlayer);
        case CreateChar:
        case CreateCharAsPassenger:
        case CreateCharInsideCar:
        case CreateRandomChar:
        case CreateRandomCharAsDriver:
        case CreateRandomCharAsPassenger:
            return created(CreateChar);
        case CreateObject:
        case CreateObjectNoOffset:
        case VcsCreateObject:
        case VcsCreateObjectNoOffset:
            return created(CreateObject);
        case CreatePickup:
        case CreatePickupWithAmmo:
        case VcsCreatePickup:
        case VcsCreatePickupWithAmmo:
        case CreateMoneyPickup:
            return created(CreatePickup);
        case CreateCar:
        case CreateCarGenerator:
        case CreatePermanentCorona:
            return created(op);
        case CreateFlyingProjectileShotByCar:
        case CreateFlyingProjectileShotByChar:
            return created(CreateFlyingProjectileShotByChar);
        case StartScriptFire:
        case StartCarFire:
        case StartCharFire:
            return created(StartScriptFire);
        case AddSphere:
        case AddSphere0172:
            return created(AddSphere);
        case AddBlipForPickup:
        case AddBlipForCoordOld:
        case AddBlipForCar:
        case AddBlipForChar:
        case AddBlipForObject:
        case AddBlipForCoord:
        case AddShortRangeSpriteBlipForContactPoint:
        case AddSpriteBlipForContactPoint:
        case AddSpriteBlipForCoord:
        case AddShortRangeSpriteBlipForCoord:
        case AddSpriteBlipForEmpireBuilding:
        case AddSpriteBlipForEmpireBuilding2:
            return created(AddBlipForCoord);
        case DeleteChar:
        case DeleteCar:
            m_Dead.erase({op == DeleteChar ? CreateChar : CreateCar, handle});
            return queue(op, "DELETE");
        case DeleteObject:
        case VcsDeleteObject:
            return queue(DeleteObject, "DELETE");
        case RemovePickup:
        case VcsRemovePickup:
            return queue(RemovePickup, "DELETE");
        case RemoveSphere:
        case RemoveSphere0172:
            return queue(RemoveSphere, "DELETE");
        case RemoveScriptFire:
        case RemoveBlip:
        case DeletePermanentCorona:
            return queue(op, "DELETE");
        case AddExplosion:
        case ExplodeCar:
        case ExplodeCharHead:
            return queue(AddExplosion, "EFFECT");
        case SetCharHealth:
        case SetPlayerHealth:
        case SetObjectHealth:
        case SetCarHealth:
            return queue(SetCharHealth, "HEALTH");
        case SetCharMaxHealth:
        case SetCarMaxHealth:
            return queue(SetCharMaxHealth, "HEALTH");
        case IsCharDead:
        case IsCharStillAlive:
            return death(CreateChar, op == IsCharStillAlive);
        case IsCarDead:
        case IsCarStillAlive:
            return death(CreateCar, op == IsCarStillAlive);
        case IsPlayerDead:
        case IsPlayerStillAlive:
            return death(CreatePlayer, op == IsPlayerStillAlive);
        case LaunchMission:
        case RegisterMissionPassed:
        case RegisterOddjobMissionPassed:
        case MissionHasFinished:
        case RestartCriticalMission:
            return queue(op, "MISSION");
        default:
            return;
        }
    }

    void CDebugFeed::FlushEvents(uint64_t now, bool live, const std::map<u32, std::string>& names)
    {
        using enum scm::eOperation;
        Expire(now);
        for (auto& summary : m_Summaries)
        {
            auto& row = summary.row;
            if (summary.pending && summary.pending->site.id != summary.lastSeen)
            {
                row.time = now;
                summary.lastSeen = summary.pending->site.id;
            }
            if (now - row.time >= HoldMs + FadeMs)
                continue;
            const bool first = !row.event;
            if (summary.pending && (first || now - summary.refreshed >= 500))
            {
                // Publish the text, count and immutable source instruction together.
                // A scrollback page may still point at the previous snapshot.
                row.event = std::make_shared<CScriptDebugger::tEvent>(std::move(*summary.pending));
                summary.pending.reset();
                summary.refreshed = now;
                row.count = summary.count;
                const auto& e = *row.event;
                auto found = names.find(e.site.op);
                const auto& args = e.args;
                row.text = std::string("[") + summary.category + "] " +
                           (found == names.end() ? "UNKNOWN" : found->second);
                if (row.tone == eFeedTone::Success)
                    row.text += "  #" + std::to_string(args.back().after.AsInt());
                else if (row.tone == eFeedTone::Warning)
                    row.text += "  @" + std::to_string(e.site.pc);
                else if (summary.group == RegisterMissionPassed && !args.empty())
                    row.text += "  " + args.front().before.str;
                else if (summary.group == AddExplosion && args.size() >= 4)
                    row.text += "  Type " + std::to_string(args[3].before.AsInt());
                else if (!args.empty())
                {
                    row.text += "  #" + std::to_string(args.front().before.AsInt());
                    if ((summary.group == SetCharHealth || summary.group == SetCharMaxHealth) && args.size() >= 2)
                        row.text += " -> " + std::to_string(args[1].before.AsInt());
                }
            }
            auto update = [&](auto& lines)
            {
                auto it = std::find_if(lines.rbegin(), lines.rend(),
                                       [&](const auto& l) { return l.batch == row.batch; });
                if (it == lines.rend())
                    return false;
                if (it->event != row.event)
                    *it = row;
                else
                    it->time = row.time;
                return true;
            };
            if (!update(m_History) && (first || summary.refreshed == now))
            {
                if (m_History.size() == HistoryCapacity)
                    m_History.pop_front();
                m_History.push_back(row);
            }
            if (live && !update(m_Lines) && (first || m_Lines.size() < m_Rows) &&
                MakeRoom(row.tone != eFeedTone::Warning))
                m_Lines.push_back(row);
        }
        std::erase_if(m_Summaries, [&](const auto& s) { return now - s.row.time >= HoldMs + FadeMs; });
    }

    const CScriptDebugger::tEvent* CDebugFeed::FindEvent(uint64_t id) const
    {
        for (const auto* lines : {&m_History, &m_Snapshot, &m_Lines})
            for (const auto& line : *lines)
                if (line.event && line.event->site.id == id)
                    return line.event.get();
        return nullptr;
    }
} // namespace stories::debug

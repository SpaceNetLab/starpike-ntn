//
// EventBus + TimerWheel implementations. See event_bus.hpp.
//

#include "event_bus.hpp"

#include <algorithm>

namespace ntn::signaling
{

void EventBus::subscribe(Handler h)
{
    m_handlers.push_back(std::move(h));
}

void EventBus::publish(Event e)
{
    m_queue.emplace_back(std::move(e));
}

void EventBus::drain()
{
    if (m_dispatching)
        return; // re-entrancy guard; nested publishes get processed by outer drain loop
    m_dispatching = true;
    while (!m_queue.empty())
    {
        Event e = std::move(m_queue.front());
        m_queue.pop_front();
        for (auto &h : m_handlers)
            h(e);
    }
    m_dispatching = false;
}

TimerWheel::Id TimerWheel::schedule(int64_t fire_at_wall_ms, Cb cb)
{
    Id id = m_nextId++;
    m_heap.push_back(Entry{fire_at_wall_ms, id, std::move(cb), false});
    std::push_heap(m_heap.begin(), m_heap.end(), HeapCmp{});
    return id;
}

void TimerWheel::cancel(Id id)
{
    if (id == kInvalid)
        return;
    for (auto &e : m_heap)
        if (e.id == id)
        {
            e.cancelled = true;
            return;
        }
}

void TimerWheel::tick(int64_t now_wall_ms)
{
    while (!m_heap.empty() && m_heap.front().at <= now_wall_ms)
    {
        std::pop_heap(m_heap.begin(), m_heap.end(), HeapCmp{});
        Entry e = std::move(m_heap.back());
        m_heap.pop_back();
        if (!e.cancelled && e.cb)
            e.cb();
    }
}

} // namespace ntn::signaling

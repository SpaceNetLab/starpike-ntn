//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//
// Small-root heap of (deadline, addr, bytes) for NTN propagation delay.
//

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

#include <utils/network.hpp>
#include <utils/octet_string.hpp>

namespace rls
{

struct DelayedPacket
{
    std::chrono::steady_clock::time_point deadline;
    uint64_t seq;
    InetAddress addr;
    OctetString bytes;
};

// Producer (signaling/control task thread) calls enqueue(); consumer (UDP
// task thread) calls drainDue(); CLI/log paths call size()/maxDrainLagMs().
// Without the mutex, push_back-triggered vector realloc on the producer
// side races against pop_heap/iteration on the consumer side, freeing the
// backing buffer out from under the other thread. ASan caught this as a
// heap-buffer-overflow under iperf-rate enqueue; ping rate (1 pps) hides
// it because the queue almost never grows.
class DelayQueue
{
  public:
    DelayQueue() = default;

    void enqueue(std::chrono::steady_clock::time_point deadline, const InetAddress &addr, OctetString &&bytes)
    {
        std::lock_guard<std::mutex> lk{m_mutex};
        DelayedPacket p{deadline, m_seq++, addr, std::move(bytes)};
        m_items.push_back(std::move(p));
        std::push_heap(m_items.begin(), m_items.end(), Greater{});
    }

    template <typename Sink>
    void drainDue(std::chrono::steady_clock::time_point now, Sink &&sink)
    {
        std::lock_guard<std::mutex> lk{m_mutex};
        while (!m_items.empty() && m_items.front().deadline <= now)
        {
            std::pop_heap(m_items.begin(), m_items.end(), Greater{});
            DelayedPacket p = std::move(m_items.back());
            m_items.pop_back();

            auto lagMs = std::chrono::duration<double, std::milli>(now - p.deadline).count();
            if (lagMs > m_maxDrainLagMs)
                m_maxDrainLagMs = lagMs;

            sink(p.addr, p.bytes);
        }
    }

    [[nodiscard]] size_t size() const
    {
        std::lock_guard<std::mutex> lk{m_mutex};
        return m_items.size();
    }
    [[nodiscard]] bool empty() const
    {
        std::lock_guard<std::mutex> lk{m_mutex};
        return m_items.empty();
    }
    [[nodiscard]] double maxDrainLagMs() const
    {
        std::lock_guard<std::mutex> lk{m_mutex};
        return m_maxDrainLagMs;
    }
    void resetMaxDrainLag()
    {
        std::lock_guard<std::mutex> lk{m_mutex};
        m_maxDrainLagMs = 0.0;
    }

  private:
    struct Greater
    {
        bool operator()(const DelayedPacket &a, const DelayedPacket &b) const
        {
            if (a.deadline == b.deadline)
                return a.seq > b.seq;
            return a.deadline > b.deadline;
        }
    };

    mutable std::mutex m_mutex;
    std::vector<DelayedPacket> m_items;
    uint64_t m_seq{};
    double m_maxDrainLagMs{};
};

} // namespace rls

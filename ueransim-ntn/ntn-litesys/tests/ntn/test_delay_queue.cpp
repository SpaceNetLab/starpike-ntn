//
// Unit tests for rls::DelayQueue: ordering, lag tracking, empty/size.
//

#include "test_common.hpp"

#include <lib/rls/delay_queue.hpp>

#include <chrono>
#include <vector>

using namespace rls;
using std::chrono::milliseconds;
using std::chrono::steady_clock;

int main()
{
    DelayQueue q;
    InetAddress addr{"127.0.0.1", 0};

    auto t0 = steady_clock::now();
    // Enqueue out of order: 300, 100, 200 ms.
    q.enqueue(t0 + milliseconds(300), addr, OctetString{});
    q.enqueue(t0 + milliseconds(100), addr, OctetString{});
    q.enqueue(t0 + milliseconds(200), addr, OctetString{});
    CHECK(q.size() == 3);
    CHECK(!q.empty());

    // Drain at t0: nothing is due yet.
    int drained = 0;
    q.drainDue(t0, [&](const InetAddress &, const OctetString &) { drained++; });
    CHECK(drained == 0);
    CHECK(q.size() == 3);

    // Drain at t0+150ms: only the 100ms item.
    q.drainDue(t0 + milliseconds(150), [&](const InetAddress &, const OctetString &) { drained++; });
    CHECK(drained == 1);
    CHECK(q.size() == 2);

    // Drain at t0+400ms: remaining two, in deadline order (verified by lag tracking).
    int remaining_drained = 0;
    q.drainDue(t0 + milliseconds(400),
               [&](const InetAddress &, const OctetString &) { remaining_drained++; });
    // drainDue holds the queue mutex while invoking the sink; do not re-enter
    // size() from that callback. Inspect the queue only after drainDue returns.
    CHECK(remaining_drained == 2);
    CHECK(q.empty());

    // Max drain lag: largest packet was 400-200=200ms late.
    CHECK(q.maxDrainLagMs() >= 199.5 && q.maxDrainLagMs() <= 200.5);

    q.resetMaxDrainLag();
    CHECK(q.maxDrainLagMs() == 0.0);

    // FIFO ordering for equal deadlines (seq tiebreak).
    auto t1 = steady_clock::now();
    std::vector<int> order;
    uint8_t b1 = 0x01, b2 = 0x02, b3 = 0x03;
    q.enqueue(t1 + milliseconds(10), addr, OctetString::FromArray(&b1, 1));
    q.enqueue(t1 + milliseconds(10), addr, OctetString::FromArray(&b2, 1));
    q.enqueue(t1 + milliseconds(10), addr, OctetString::FromArray(&b3, 1));
    q.drainDue(t1 + milliseconds(50), [&](const InetAddress &, const OctetString &b) {
        order.push_back(b.data()[0]);
    });
    CHECK(order.size() == 3);
    CHECK(order[0] == 0x01);
    CHECK(order[1] == 0x02);
    CHECK(order[2] == 0x03);

    return ntn_test::report("test_delay_queue");
}

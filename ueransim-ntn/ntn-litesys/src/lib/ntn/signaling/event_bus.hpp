//
// Lightweight event bus + min-heap TimerWheel for NTN signaling FSMs.
// Single-threaded; ticked from the RLS task loop.
//

#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <variant>
#include <vector>

namespace ntn::signaling
{

// --- Events --------------------------------------------------------------

struct EvCellSync
{
    int cellId{};
    uint32_t pci{};
    uint32_t arfcn{};
};
struct EvLinkSnapshot
{
    double pseudo_dbm{};
    double prop_delay_ms{};
    double doppler_hz{};
    double applied_ta_ms{};
};
struct EvRaTriggered
{
};
struct EvRaSuccess
{
    int rapid{};
    int attempts{};
};
struct EvRaFailed
{
    int attempts{};
};
struct EvRrcConnected
{
};
struct EvRrcReleased
{
    std::string cause;
};
struct EvNasRegistered
{
};
struct EvNasDeregistered
{
};
struct EvRlfDetected
{
};

// --- PHY/MAC events (Step 1+) ---

struct EvCsiIndication
{
    int cellId{};
    int cqi{};
    double snrDb{};
    double rsrpDbm{};
};
struct EvRsrpReport
{
    int cellId{};
    double rsrpDbm{};
    double rsrqDb{};
};
struct EvRachIndication
{
    int rapid{};
    double taMeasNs{};
    double snrDb{};
    int attempt{};
};
struct EvCrcIndication
{
    int harqPid{};
    bool ack{};
    bool ulNotDl{}; // true=UL, false=DL
    uint32_t pduId{};
};
struct EvHarqFailure
{
    int harqPid{};
    bool ulNotDl{};
};
struct EvMacCeTa
{
    int stepTc{}; // 6-bit, [-31..+31] in units of 16*Tc
    double measErrUs{};
};
struct EvMeasReport
{
    int cellId{};
    int eventId{}; // 3 = A3, 5 = A5
    double rsrpDbm{};
};
struct EvHandoverCommand
{
    int targetCellId{};
};

using Event = std::variant<EvCellSync, EvLinkSnapshot, EvRaTriggered, EvRaSuccess, EvRaFailed, EvRrcConnected,
                           EvRrcReleased, EvNasRegistered, EvNasDeregistered, EvRlfDetected, EvCsiIndication,
                           EvRsrpReport, EvRachIndication, EvCrcIndication, EvHarqFailure, EvMacCeTa, EvMeasReport,
                           EvHandoverCommand>;

// --- Bus -----------------------------------------------------------------

class EventBus
{
  public:
    using Handler = std::function<void(const Event &)>;

    void subscribe(Handler h);
    void publish(Event e);
    void drain(); // deliver queued events to all subscribers

  private:
    std::vector<Handler> m_handlers;
    std::deque<Event> m_queue;
    bool m_dispatching{false};
};

// --- TimerWheel ----------------------------------------------------------
// Simple binary-heap of (fire_at_wall_ms, id, callback).
// Use `cancel(id)` to invalidate a pending timer (lazy delete).

class TimerWheel
{
  public:
    using Cb = std::function<void()>;
    using Id = uint64_t;
    static constexpr Id kInvalid = 0;

    Id schedule(int64_t fire_at_wall_ms, Cb cb);
    void cancel(Id id);
    void tick(int64_t now_wall_ms); // fires all due timers in order

    [[nodiscard]] size_t pending() const { return m_heap.size(); }

  private:
    struct Entry
    {
        int64_t at;
        Id id;
        Cb cb;
        bool cancelled;
    };
    struct HeapCmp
    {
        bool operator()(const Entry &a, const Entry &b) const { return a.at > b.at; }
    };
    std::vector<Entry> m_heap; // min-heap on `at`
    Id m_nextId{1};
};

} // namespace ntn::signaling

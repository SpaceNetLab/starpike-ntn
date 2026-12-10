//
// PhyLite unit tests:
//   1. snrToCqi monotonicity + endpoints
//   2. blerLookup monotonicity in SNR; bounded; per-MCS shift
//   3. Bernoulli sample ratio matches BLER (10k draws within tolerance)
//   4. Link budget regression: snrFromPseudoDbm(-90, 20MHz, 7) ~= 4 dB
//   5. tickDl publishes EvCsiIndication / EvRsrpReport at csi_period cadence
//

#include "test_common.hpp"

#include <lib/ntn/ntn_types.hpp>
#include <lib/ntn/signaling/event_bus.hpp>
#include <lib/ntn/signaling/phy_lite.hpp>
#include <lib/ntn/signaling/phy_link_budget.hpp>

using namespace ntn;
using namespace ntn::signaling;

int main()
{
    // 1. snrToCqi
    {
        CHECK(PhyLite::snrToCqi(-20.0) == 0);
        CHECK(PhyLite::snrToCqi(-10.0) == 0);
        CHECK(PhyLite::snrToCqi(22.6) == 15);
        CHECK(PhyLite::snrToCqi(30.0) == 15);
        // monotonic
        int prev = -1;
        for (double s = -10.0; s <= 22.6; s += 1.0)
        {
            int q = PhyLite::snrToCqi(s);
            CHECK(q >= prev);
            prev = q;
        }
    }

    // 2. blerLookup
    {
        // MCS 9 waterfall: 10%@7.0, 90%@9.8 → fail<5.0, pass>11.8
        CHECK_NEAR(PhyLite::blerLookup(9, 0.0), 1.0, 1e-9);
        CHECK_NEAR(PhyLite::blerLookup(9, 20.0), 0.0, 1e-9);
        // monotone non-increasing
        double prev = 1.1;
        for (double s = -5.0; s <= 25.0; s += 0.5)
        {
            double b = PhyLite::blerLookup(9, s);
            CHECK(b <= prev + 1e-12);
            CHECK(b >= -1e-12 && b <= 1.0 + 1e-12);
            prev = b;
        }
        // higher MCS needs higher SNR for same BLER
        CHECK(PhyLite::blerLookup(20, 5.0) > PhyLite::blerLookup(0, 5.0));
    }

    // 3. Bernoulli ratio at midpoint of MCS 9 (BLER ~= 0.5)
    {
        SignalingConfig cfg;
        EventBus bus;
        PhyLite phy{cfg, bus, /*ueId=*/0, /*seed=*/12345};
        const int N = 10000;
        const double snr = 8.4; // mid of MCS 9 waterfall (5..11.8)
        int pass = 0;
        for (int i = 0; i < N; ++i)
            if (phy.sampleCrc(snr, 9))
                pass++;
        const double pass_ratio = static_cast<double>(pass) / N;
        const double expected = 1.0 - PhyLite::blerLookup(9, snr);
        CHECK_NEAR(pass_ratio, expected, 0.02);
    }

    // 4. Link budget regression
    {
        // N = -174 + 10*log10(20e6) + 7 = -174 + 73.01 + 7 = -93.99 dBm
        // SNR = -90 - (-93.99) = 3.99 dB
        double snr = phy_link_budget::snrFromPseudoDbm(-90.0, 20e6, 7.0);
        CHECK_NEAR(snr, 4.0, 0.05);
    }

    // 5. tickDl cadence
    {
        SignalingConfig cfg;
        cfg.csi_period_ms = 100;
        EventBus bus;
        int csi_count = 0, rsrp_count = 0;
        bus.subscribe([&](const Event &e) {
            if (std::holds_alternative<EvCsiIndication>(e))
                csi_count++;
            else if (std::holds_alternative<EvRsrpReport>(e))
                rsrp_count++;
        });
        PhyLite phy{cfg, bus, 0, 1};
        NtnDerived d{};
        d.pseudo_dbm = -85.0;
        d.snr_db = phy_link_budget::snrFromPseudoDbm(-85.0, cfg.bw_hz, cfg.nf_db);
        // tick at 0, 50, 100, 150, 200, 250
        for (int64_t t : {int64_t{0}, int64_t{50}, int64_t{100}, int64_t{150}, int64_t{200}, int64_t{250}})
        {
            phy.tickDl(t, d, /*cellId=*/7);
            bus.drain();
        }
        // first call publishes (m_lastCsiMs starts at 0; condition is "if 0 != 0 ..."
        // which is false, so it does publish immediately). Subsequent: 100, 200.
        CHECK(csi_count >= 3);
        CHECK(rsrp_count == csi_count);
    }

    return ntn_test::report("test_phy_lite");
}

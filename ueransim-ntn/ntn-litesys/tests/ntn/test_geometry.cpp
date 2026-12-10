//
// Unit tests for ntn_geometry: distance, pseudo_dbm, compute_geometry across modes.
//

#include "test_common.hpp"

#include <lib/ntn/ntn_geometry.hpp>

using namespace ntn;

static NtnSample satSample(double x, double y, double z, double vx = 0, double vy = 0, double vz = 0)
{
    NtnSample s{};
    s.pos = {x, y, z};
    s.vel = {vx, vy, vz};
    return s;
}

int main()
{
    // ---- distance_m ----
    CHECK_NEAR(distance_m({0, 0, 0}, {3, 4, 0}), 5.0, 1e-9);
    CHECK_NEAR(distance_m({1e6, 0, 0}, {1e6, 0, 0}), 0.0, 1e-9);

    // ---- pseudo_dbm: monotonically decreasing, clamped to [-120, -25] ----
    const double near_m = 1.0;
    const double mid_m = 1000e3;     // 1000 km
    const double far_m = 1e10;
    CHECK(pseudo_dbm(near_m) == -25.0);
    CHECK(pseudo_dbm(far_m) == -120.0);
    CHECK(pseudo_dbm(mid_m) > -120.0 && pseudo_dbm(mid_m) < -25.0);
    CHECK(pseudo_dbm(500e3) > pseudo_dbm(2000e3)); // closer => higher dBm

    // ---- compute_geometry: regenerative (gNB = sat, no feeder link) ----
    {
        NtnPosition ue{0, 0, 6377900.0};
        NtnPosition gnb{}; // unused in regen
        NtnSample sat = satSample(0, 0, 6378900.0, 7000.0, 0, 0);
        double fc = 2.0e9;

        auto d = compute_geometry(NtnMode::Regenerative, ue, gnb, sat, fc);
        CHECK_NEAR(d.dist_ue_sat_m, 1000.0, 1e-6);
        CHECK(d.dist_sat_gnb_m == 0.0);
        CHECK(d.feeder_delay_ms == 0.0);
        CHECK_NEAR(d.prop_delay_ms, d.service_delay_ms, 1e-12);
        CHECK(d.f_doppler_sat_gnb_hz == 0.0);
        CHECK_NEAR(d.N_UE_TA_adj_ms, 2 * d.service_delay_ms, 1e-12);
        CHECK(d.N_common_ta_adj_ms == 0.0);
    }

    // ---- compute_geometry: transparent (UE, sat, gNB three-way geometry) ----
    {
        NtnPosition ue{0, 0, 6377900.0};
        NtnPosition gnb{0, 0, 6378137.0};
        NtnSample sat = satSample(0, 0, 6378900.0);
        double fc = 2.0e9;

        auto d = compute_geometry(NtnMode::Transparent, ue, gnb, sat, fc);
        CHECK_NEAR(d.dist_ue_sat_m, 1000.0, 1e-6);
        CHECK_NEAR(d.dist_sat_gnb_m, 763.0, 1e-6);
        CHECK_NEAR(d.prop_delay_ms, d.service_delay_ms + d.feeder_delay_ms, 1e-12);
        CHECK(d.feeder_delay_ms > 0.0);
        CHECK_NEAR(d.N_UE_TA_adj_ms, 2 * d.service_delay_ms, 1e-12);
        CHECK_NEAR(d.N_common_ta_adj_ms, 2 * d.feeder_delay_ms, 1e-12);
        CHECK_NEAR(d.total_ta_ms, d.N_UE_TA_adj_ms + d.N_common_ta_adj_ms, 1e-12);
    }

    // ---- Doppler: sat moving *away* from UE (out along +z) gives negative doppler ----
    {
        NtnPosition ue{0, 0, 6377900.0};
        NtnSample sat = satSample(0, 0, 6378900.0, 0, 0, 7000.0);
        double fc = 2.0e9;

        auto d = compute_geometry(NtnMode::Regenerative, ue, {}, sat, fc);
        CHECK(d.f_doppler_ue_sat_hz < 0.0);
        // Magnitude ≈ fc * v / c ≈ 2e9 * 7000 / 3e8 ≈ 4.67e4 Hz
        CHECK_NEAR(d.f_doppler_ue_sat_hz, -fc * 7000.0 / SPEED_OF_LIGHT_MPS, 1.0);
    }

    // ---- transparent prop_delay > regenerative prop_delay for same sat position ----
    {
        NtnPosition ue{0, 0, 6377900.0};
        NtnPosition gnb{0, 0, 6378137.0};
        NtnSample sat = satSample(0, 0, 6878900.0);
        auto regen = compute_geometry(NtnMode::Regenerative, ue, {}, sat, 2.0e9);
        auto trans = compute_geometry(NtnMode::Transparent, ue, gnb, sat, 2.0e9);
        CHECK(trans.prop_delay_ms > regen.prop_delay_ms);
    }

    return ntn_test::report("test_geometry");
}

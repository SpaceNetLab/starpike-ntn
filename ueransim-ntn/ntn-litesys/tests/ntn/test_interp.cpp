//
// Unit tests for ntn_interp: linear interpolation, pre/post clamp, midpoint fidelity.
//

#include "test_common.hpp"

#include <lib/ntn/ntn_interp.hpp>
#include <lib/ntn/ntn_trace.hpp>

#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace ntn;

static std::string writeCsv(const char *content)
{
    const char *tmpdir = std::getenv("TMPDIR");
    std::string path = std::string{tmpdir && *tmpdir ? tmpdir : "/tmp"} + "/ntn_test_trace_XXXXXX";
    int fd = mkstemp(path.data());
    if (fd < 0)
        std::abort();
    FILE *f = fdopen(fd, "w");
    std::fputs(content, f);
    std::fclose(f);
    return std::string{path};
}

int main()
{
    // Simple 3-row trace: t_ms 0, 1000, 2000; pos goes 0→1000→2000 on x only.
    auto path = writeCsv(
        "time_ms,pos_x,pos_y,pos_z,vel_x,vel_y,vel_z\n"
        "0,0,0,6378000,10,0,0\n"
        "1000,10000,0,6378000,10,0,0\n"
        "2000,20000,0,6378000,10,0,0\n");

    NtnTrace trace;
    trace.loadFromFile(path);
    CHECK(trace.samples().size() == 3);

    // Exact hit on row 0
    {
        auto r = interpolate(trace, 0.0);
        CHECK_NEAR(r.sample.pos.x, 0.0, 1e-9);
        CHECK_NEAR(r.sample.t_ms, 0.0, 1e-9);
    }

    // Midpoint between rows 0 and 1: expect x=5000, frac≈0.5
    {
        auto r = interpolate(trace, 500.0);
        CHECK_NEAR(r.sample.pos.x, 5000.0, 1e-6);
        CHECK_NEAR(r.frac, 0.5, 1e-9);
    }

    // Exact hit on row 1
    {
        auto r = interpolate(trace, 1000.0);
        CHECK_NEAR(r.sample.pos.x, 10000.0, 1e-6);
    }

    // Pre-clamp: t < first → first sample
    {
        auto r = interpolate(trace, -5000.0);
        CHECK_NEAR(r.sample.pos.x, 0.0, 1e-9);
    }

    // Post-clamp: t > last → last sample
    {
        auto r = interpolate(trace, 10000.0);
        CHECK_NEAR(r.sample.pos.x, 20000.0, 1e-9);
    }

    // Velocity stays the constant 10 m/s through the midpoints (since all rows have same vel)
    {
        auto r = interpolate(trace, 750.0);
        CHECK_NEAR(r.sample.vel.vx, 10.0, 1e-9);
    }

    std::remove(path.c_str());
    return ntn_test::report("test_interp");
}

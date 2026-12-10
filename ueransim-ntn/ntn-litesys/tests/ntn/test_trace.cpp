//
// Unit tests for ntn_trace: CSV column detection, time_s vs time_ms, missing col hard-fail.
//

#include "test_common.hpp"

#include <lib/ntn/ntn_trace.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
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
    // time_s variant, promoted internally to ms.
    {
        auto path = writeCsv(
            "time_s,pos_x,pos_y,pos_z,vel_x,vel_y,vel_z\n"
            "0,0,0,6378000,0,0,0\n"
            "1.5,1500,0,6378000,1000,0,0\n"
            "3,3000,0,6378000,1000,0,0\n");
        NtnTrace trace;
        trace.loadFromFile(path);
        CHECK(trace.samples().size() == 3);
        CHECK_NEAR(trace.samples()[1].t_ms, 1500.0, 1e-9);
        std::remove(path.c_str());
    }

    // time_ms variant preserved as-is.
    {
        auto path = writeCsv(
            "time_ms,pos_x,pos_y,pos_z,vel_x,vel_y,vel_z\n"
            "0,0,0,6378000,0,0,0\n"
            "1500,1500,0,6378000,1000,0,0\n");
        NtnTrace trace;
        trace.loadFromFile(path);
        CHECK_NEAR(trace.samples()[1].t_ms, 1500.0, 1e-9);
        std::remove(path.c_str());
    }

    // Missing required column (pos_z) must hard-fail.
    {
        auto path = writeCsv(
            "time_ms,pos_x,pos_y,vel_x,vel_y,vel_z\n"
            "0,0,0,0,0,0\n");
        NtnTrace trace;
        bool threw = false;
        try
        {
            trace.loadFromFile(path);
        }
        catch (const std::exception &)
        {
            threw = true;
        }
        CHECK(threw);
        std::remove(path.c_str());
    }

    // Optional columns surface in samples.
    {
        auto path = writeCsv(
            "time_ms,pos_x,pos_y,pos_z,vel_x,vel_y,vel_z,delay_ms,doppler_hz,distance_km\n"
            "0,0,0,6378000,0,0,0,4.2,100.5,1234.5\n");
        NtnTrace trace;
        trace.loadFromFile(path);
        CHECK(trace.samples()[0].has_delay);
        CHECK(trace.samples()[0].has_doppler);
        CHECK(trace.samples()[0].has_distance);
        CHECK_NEAR(trace.samples()[0].delay_ms_csv, 4.2, 1e-9);
        std::remove(path.c_str());
    }

    // resolveTracePath: relative vs absolute.
    {
        CHECK(resolveTracePath("/tmp/base", "/abs/path.csv") == "/abs/path.csv");
        CHECK(resolveTracePath("/tmp/base", "rel/path.csv") == "/tmp/base/rel/path.csv");
    }

    return ntn_test::report("test_trace");
}

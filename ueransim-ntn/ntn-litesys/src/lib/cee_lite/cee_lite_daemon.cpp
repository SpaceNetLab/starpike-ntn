// Usage: cee_lite_daemon --trace <path> --start-unix-ms <int> [--tick-ms 1] [--end-ms <int>]

#include "cee_lite_common.hpp"

#include "../ntn/ntn_interp.hpp"
#include "../ntn/ntn_trace.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

using namespace ntn;
using namespace ntn::cee_lite;

namespace
{
volatile std::sig_atomic_t g_stop = 0;

void on_signal(int) { g_stop = 1; }

int64_t now_unix_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

ShmBlock *create_shm()
{
    ::shm_unlink(kShmPath); // best-effort
    int fd = ::shm_open(kShmPath, O_CREAT | O_RDWR, 0666);
    if (fd < 0)
    {
        std::perror("shm_open");
        return nullptr;
    }
    if (::ftruncate(fd, sizeof(ShmBlock)) != 0)
    {
        std::perror("ftruncate");
        ::close(fd);
        return nullptr;
    }
    void *p = ::mmap(nullptr, sizeof(ShmBlock), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED)
    {
        std::perror("mmap");
        return nullptr;
    }
    std::memset(p, 0, sizeof(ShmBlock));
    auto *shm = reinterpret_cast<ShmBlock *>(p);
    shm->magic.store(kMagic, std::memory_order_release);
    shm->version.store(kVersion, std::memory_order_release);
    shm->seq.store(0, std::memory_order_release);
    return shm;
}

void publish(ShmBlock *shm, const NtnSample &sample, int64_t trace_start_unix_ms,
             int64_t trace_end_ms)
{
    uint64_t s = shm->seq.load(std::memory_order_relaxed);
    shm->seq.store(s + 1, std::memory_order_release); // odd: writing
    std::atomic_thread_fence(std::memory_order_release);

    shm->trace_start_unix_ms = trace_start_unix_ms;
    shm->trace_end_ms = trace_end_ms;
    shm->sat_t_ms = static_cast<int64_t>(sample.t_ms);
    shm->wall_unix_ms = now_unix_ms();
    shm->sat_pos_x = sample.pos.x;
    shm->sat_pos_y = sample.pos.y;
    shm->sat_pos_z = sample.pos.z;
    shm->sat_vel_x = sample.vel.vx;
    shm->sat_vel_y = sample.vel.vy;
    shm->sat_vel_z = sample.vel.vz;
    shm->delay_ms_csv = sample.delay_ms_csv;
    shm->doppler_hz_csv = sample.doppler_hz_csv;
    shm->distance_km_csv = sample.distance_km_csv;
    shm->has_delay = sample.has_delay ? 1 : 0;
    shm->has_doppler = sample.has_doppler ? 1 : 0;
    shm->has_distance = sample.has_distance ? 1 : 0;

    std::atomic_thread_fence(std::memory_order_release);
    shm->seq.store(s + 2, std::memory_order_release); // even: stable
}

void usage(const char *name)
{
    std::fprintf(stderr,
                 "usage: %s --trace <path> --start-unix-ms <int> "
                 "[--tick-ms 1] [--end-ms <int>]\n",
                 name);
}

} // namespace

int main(int argc, char **argv)
{
    std::string trace_path;
    int64_t trace_start_unix_ms = 0;
    int tick_ms = 1;
    int64_t end_ms_override = 0;

    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        auto next = [&](const char *flag) -> const char * {
            if (i + 1 >= argc)
            {
                std::fprintf(stderr, "missing value for %s\n", flag);
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--trace")
            trace_path = next("--trace");
        else if (a == "--start-unix-ms")
            trace_start_unix_ms = std::atoll(next("--start-unix-ms"));
        else if (a == "--tick-ms")
            tick_ms = std::atoi(next("--tick-ms"));
        else if (a == "--end-ms")
            end_ms_override = std::atoll(next("--end-ms"));
        else if (a == "-h" || a == "--help")
        {
            usage(argv[0]);
            return 0;
        }
        else
        {
            std::fprintf(stderr, "unknown arg: %s\n", a.c_str());
            usage(argv[0]);
            return 2;
        }
    }

    if (trace_path.empty() || trace_start_unix_ms <= 0)
    {
        usage(argv[0]);
        return 2;
    }
    if (tick_ms < 1)
        tick_ms = 1;

    NtnTrace trace;
    try
    {
        trace.loadFromFile(trace_path);
    }
    catch (const std::exception &ex)
    {
        std::fprintf(stderr, "trace load failed: %s\n", ex.what());
        return 1;
    }
    if (trace.empty())
    {
        std::fprintf(stderr, "trace is empty\n");
        return 1;
    }
    const int64_t trace_end_ms = end_ms_override > 0
                                     ? end_ms_override
                                     : static_cast<int64_t>(trace.lastTimeMs());

    ShmBlock *shm = create_shm();
    if (!shm)
        return 1;

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    std::fprintf(stderr,
                 "[cee_lite] daemon up: trace=%s start=%lld end_ms=%lld tick=%dms shm=%s\n",
                 trace_path.c_str(),
                 static_cast<long long>(trace_start_unix_ms),
                 static_cast<long long>(trace_end_ms),
                 tick_ms, kShmPath);

    auto next_wake = std::chrono::steady_clock::now();
    while (!g_stop)
    {
        const int64_t wall = now_unix_ms();
        const double virt_ms =
            static_cast<double>(std::max<int64_t>(0, wall - trace_start_unix_ms));
        InterpResult r = interpolate(trace, virt_ms);
        publish(shm, r.sample, trace_start_unix_ms, trace_end_ms);

        next_wake += std::chrono::milliseconds(tick_ms);
        std::this_thread::sleep_until(next_wake);
    }

    std::fprintf(stderr, "[cee_lite] daemon stopping, unlinking %s\n", kShmPath);
    ::munmap(shm, sizeof(ShmBlock));
    ::shm_unlink(kShmPath);
    return 0;
}

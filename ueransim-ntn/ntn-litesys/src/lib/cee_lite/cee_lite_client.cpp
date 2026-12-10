#include "cee_lite_client.hpp"

#include "cee_lite_common.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ntn::cee_lite
{

namespace
{

struct ClientState
{
    std::once_flag init_flag;
    bool enabled{false};
    ShmBlock *shm{nullptr};
};

ClientState &state()
{
    static ClientState s;
    return s;
}

void initialize()
{
    auto &s = state();
    const char *env = std::getenv("NTN_CEE_LITE");
    if (!env || std::string{env} != "1")
        return;

    int fd = ::shm_open(kShmPath, O_RDONLY, 0);
    if (fd < 0)
        return;

    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size < static_cast<off_t>(sizeof(ShmBlock)))
    {
        ::close(fd);
        return;
    }

    void *p = ::mmap(nullptr, sizeof(ShmBlock), PROT_READ, MAP_SHARED, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED)
        return;

    auto *shm = reinterpret_cast<ShmBlock *>(p);
    if (shm->magic.load(std::memory_order_acquire) != kMagic ||
        shm->version.load(std::memory_order_acquire) != kVersion)
    {
        ::munmap(p, sizeof(ShmBlock));
        return;
    }

    s.shm = shm;
    s.enabled = true;
}

} // namespace

bool isEnabled()
{
    auto &s = state();
    std::call_once(s.init_flag, initialize);
    return s.enabled;
}

bool readNow(InterpResult &out, int64_t &trace_start_unix_ms)
{
    if (!isEnabled())
        return false;

    auto *shm = state().shm;
    uint64_t s1 = shm->seq.load(std::memory_order_acquire);
    if (s1 & 1ULL)
        return false; // writer in progress

    NtnSample sample{};
    int64_t start_ms;
    sample.t_ms = static_cast<double>(shm->sat_t_ms);
    sample.pos.x = shm->sat_pos_x;
    sample.pos.y = shm->sat_pos_y;
    sample.pos.z = shm->sat_pos_z;
    sample.vel.vx = shm->sat_vel_x;
    sample.vel.vy = shm->sat_vel_y;
    sample.vel.vz = shm->sat_vel_z;
    sample.delay_ms_csv = shm->delay_ms_csv;
    sample.doppler_hz_csv = shm->doppler_hz_csv;
    sample.distance_km_csv = shm->distance_km_csv;
    sample.has_delay = shm->has_delay != 0;
    sample.has_doppler = shm->has_doppler != 0;
    sample.has_distance = shm->has_distance != 0;
    start_ms = shm->trace_start_unix_ms;

    std::atomic_thread_fence(std::memory_order_acquire);
    uint64_t s2 = shm->seq.load(std::memory_order_acquire);
    if (s1 != s2)
        return false;

    out.sample = sample;
    out.idx = 0;
    out.frac = 0.0;
    trace_start_unix_ms = start_ms;
    return true;
}

bool readWithRetry(InterpResult &out, int64_t &trace_start_unix_ms, int max_retries)
{
    for (int i = 0; i < max_retries; ++i)
    {
        if (readNow(out, trace_start_unix_ms))
            return true;
    }
    return readNow(out, trace_start_unix_ms);
}

} // namespace ntn::cee_lite

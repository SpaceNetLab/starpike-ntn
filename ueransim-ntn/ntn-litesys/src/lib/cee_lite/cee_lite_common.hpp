#pragma once

#include <atomic>
#include <cstdint>

namespace ntn::cee_lite
{

inline constexpr const char *kShmPath = "/starpike_ntn_cee_lite";
inline constexpr uint32_t kMagic = 0xCEE17ECEU;
inline constexpr uint32_t kVersion = 1;

struct ShmBlock
{
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> version;
    std::atomic<uint64_t> seq; // seqlock: odd = writing, even = stable

    int64_t trace_start_unix_ms;
    int64_t trace_end_ms;
    int64_t sat_t_ms;
    int64_t wall_unix_ms;

    double sat_pos_x, sat_pos_y, sat_pos_z;
    double sat_vel_x, sat_vel_y, sat_vel_z;

    double delay_ms_csv;
    double doppler_hz_csv;
    double distance_km_csv;
    uint8_t has_delay;
    uint8_t has_doppler;
    uint8_t has_distance;
    uint8_t _pad[5];
};

} // namespace ntn::cee_lite

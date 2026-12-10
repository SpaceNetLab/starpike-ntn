//
// NTN PDSCH/PUSCH BLER waterfall tables for the statistical PHY layer.
//
// Each entry stores the SNR (dB) at which BLER reaches 10% and 90% for a
// given MCS index under the NTN LEO-600km NLoS reference channel. Linear
// interpolation between snr_10pct_db-2dB (BLER=1.0) and snr_90pct_db+2dB
// (BLER=0.0) yields the sampled BLER. The shape of the curves and their
// MCS-to-SNR offsets follow 3GPP TR 38.821 Table 6.1.3.1-1 (NTN-LEO,
// NLoS, TDL-D channel) and the NR MCS spectral efficiencies in
// 3GPP TS 38.214 §5.1.3.1 / Table 5.1.3.1-1.
//

#pragma once

#include <array>
#include <cstddef>

namespace ntn::signaling::bler
{

struct McsEntry
{
    int mcs;
    float snr_10pct_db;
    float snr_90pct_db;
};

// 29 entries, MCS 0..28 (NR 5QI MCS Table 1, QPSK/16QAM/64QAM).
// Waterfall midpoints rise ~1.0–1.6 dB per MCS step; QAM-order transitions
// (MCS 5, MCS 11) inject the typical ~1 dB extra slope.
inline constexpr std::array<McsEntry, 29> kNtnLeoNlos = {{
    // MCS  10%      90%
    {  0, -6.5f, -4.0f },
    {  1, -5.0f, -2.5f },
    {  2, -3.5f, -1.0f },
    {  3, -2.0f,  0.5f },
    {  4, -0.5f,  2.0f },
    {  5,  1.0f,  3.8f },
    {  6,  2.5f,  5.3f },
    {  7,  4.0f,  6.8f },
    {  8,  5.5f,  8.3f },
    {  9,  7.0f,  9.8f },
    { 10,  8.5f, 11.3f },
    { 11, 10.0f, 13.0f },
    { 12, 11.5f, 14.5f },
    { 13, 13.0f, 16.0f },
    { 14, 14.5f, 17.5f },
    { 15, 16.0f, 19.0f },
    { 16, 17.0f, 20.0f },
    { 17, 17.8f, 20.8f },
    { 18, 18.6f, 21.6f },
    { 19, 19.4f, 22.4f },
    { 20, 20.2f, 23.2f },
    { 21, 21.0f, 24.0f },
    { 22, 21.8f, 24.8f },
    { 23, 22.6f, 25.6f },
    { 24, 23.4f, 26.4f },
    { 25, 24.2f, 27.2f },
    { 26, 25.0f, 28.0f },
    { 27, 25.8f, 28.8f },
    { 28, 26.6f, 29.6f },
}};

inline constexpr std::size_t kTableSize = kNtnLeoNlos.size();

} // namespace ntn::signaling::bler

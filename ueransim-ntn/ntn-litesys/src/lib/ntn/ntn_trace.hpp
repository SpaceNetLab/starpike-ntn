//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#pragma once

#include "ntn_types.hpp"

#include <string>
#include <vector>

namespace ntn
{

struct NtnTraceColumns
{
    int time_s{-1};
    int time_ms{-1};
    int pos_x{-1};
    int pos_y{-1};
    int pos_z{-1};
    int vel_x{-1};
    int vel_y{-1};
    int vel_z{-1};
    int delay_ms{-1};
    int doppler_hz{-1};
    int distance_km{-1};
};

class NtnTrace
{
  public:
    void loadFromFile(const std::string &path);

    [[nodiscard]] const std::vector<NtnSample> &samples() const { return m_samples; }
    [[nodiscard]] bool empty() const { return m_samples.empty(); }
    [[nodiscard]] double firstTimeMs() const { return m_samples.front().t_ms; }
    [[nodiscard]] double lastTimeMs() const { return m_samples.back().t_ms; }
    [[nodiscard]] const std::string &sourcePath() const { return m_path; }
    [[nodiscard]] const NtnTraceColumns &columns() const { return m_columns; }

  private:
    std::vector<NtnSample> m_samples;
    NtnTraceColumns m_columns;
    std::string m_path;
};

std::string resolveTracePath(const std::string &configDir, const std::string &tracePath);

} // namespace ntn

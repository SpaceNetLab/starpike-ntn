//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#include "ntn_trace.hpp"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ntn
{

static std::vector<std::string> splitCsv(const std::string &line)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : line)
    {
        if (c == ',')
        {
            out.push_back(cur);
            cur.clear();
        }
        else if (c != '\r' && c != '\n')
        {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

static std::string trim(std::string s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

static void mapHeaders(const std::vector<std::string> &headers, NtnTraceColumns &c)
{
    for (int i = 0; i < static_cast<int>(headers.size()); ++i)
    {
        const std::string h = trim(headers[i]);
        if (h == "time_s")
            c.time_s = i;
        else if (h == "time_ms")
            c.time_ms = i;
        else if (h == "pos_x")
            c.pos_x = i;
        else if (h == "pos_y")
            c.pos_y = i;
        else if (h == "pos_z")
            c.pos_z = i;
        else if (h == "vel_x")
            c.vel_x = i;
        else if (h == "vel_y")
            c.vel_y = i;
        else if (h == "vel_z")
            c.vel_z = i;
        else if (h == "delay_ms")
            c.delay_ms = i;
        else if (h == "doppler_hz")
            c.doppler_hz = i;
        else if (h == "distance_km")
            c.distance_km = i;
    }
}

static double parseDouble(const std::string &s, const std::string &ctx, int row)
{
    try
    {
        return std::stod(s);
    }
    catch (const std::exception &)
    {
        std::ostringstream os;
        os << "NTN trace: invalid number in column " << ctx << " at row " << row << ": \"" << s << "\"";
        throw std::runtime_error(os.str());
    }
}

void NtnTrace::loadFromFile(const std::string &path)
{
    m_path = path;
    std::ifstream f(path);
    if (!f.is_open())
        throw std::runtime_error("NTN trace: cannot open file: " + path);

    std::string line;
    if (!std::getline(f, line))
        throw std::runtime_error("NTN trace: empty file: " + path);

    auto headers = splitCsv(line);
    mapHeaders(headers, m_columns);

    const bool hasTimeS = m_columns.time_s >= 0;
    const bool hasTimeMs = m_columns.time_ms >= 0;
    if (hasTimeS == hasTimeMs)
        throw std::runtime_error("NTN trace: exactly one of time_s / time_ms must be present in header: " + path);

    const int needed[] = {m_columns.pos_x, m_columns.pos_y, m_columns.pos_z,
                          m_columns.vel_x, m_columns.vel_y, m_columns.vel_z};
    for (int idx : needed)
        if (idx < 0)
            throw std::runtime_error("NTN trace: missing one of pos_x/pos_y/pos_z/vel_x/vel_y/vel_z in: " + path);

    int row = 1;
    double lastT = -1.0;
    while (std::getline(f, line))
    {
        ++row;
        if (trim(line).empty())
            continue;
        auto cols = splitCsv(line);
        if (static_cast<int>(cols.size()) < static_cast<int>(headers.size()))
            throw std::runtime_error("NTN trace: row " + std::to_string(row) + " has too few columns in: " + path);

        NtnSample s{};
        if (hasTimeS)
            s.t_ms = parseDouble(cols[m_columns.time_s], "time_s", row) * 1000.0;
        else
            s.t_ms = parseDouble(cols[m_columns.time_ms], "time_ms", row);

        if (std::isnan(s.t_ms) || std::isinf(s.t_ms))
            throw std::runtime_error("NTN trace: non-finite time at row " + std::to_string(row));
        if (lastT >= 0.0 && s.t_ms < lastT)
            throw std::runtime_error("NTN trace: non-monotonic time at row " + std::to_string(row) + " in: " + path);
        lastT = s.t_ms;

        s.pos.x = parseDouble(cols[m_columns.pos_x], "pos_x", row);
        s.pos.y = parseDouble(cols[m_columns.pos_y], "pos_y", row);
        s.pos.z = parseDouble(cols[m_columns.pos_z], "pos_z", row);
        s.vel.vx = parseDouble(cols[m_columns.vel_x], "vel_x", row);
        s.vel.vy = parseDouble(cols[m_columns.vel_y], "vel_y", row);
        s.vel.vz = parseDouble(cols[m_columns.vel_z], "vel_z", row);

        if (m_columns.delay_ms >= 0)
        {
            s.delay_ms_csv = parseDouble(cols[m_columns.delay_ms], "delay_ms", row);
            s.has_delay = true;
        }
        if (m_columns.doppler_hz >= 0)
        {
            s.doppler_hz_csv = parseDouble(cols[m_columns.doppler_hz], "doppler_hz", row);
            s.has_doppler = true;
        }
        if (m_columns.distance_km >= 0)
        {
            s.distance_km_csv = parseDouble(cols[m_columns.distance_km], "distance_km", row);
            s.has_distance = true;
        }

        m_samples.push_back(s);
    }

    if (m_samples.empty())
        throw std::runtime_error("NTN trace: no data rows in: " + path);
}

std::string resolveTracePath(const std::string &configDir, const std::string &tracePath)
{
    if (tracePath.empty())
        return tracePath;
    if (tracePath[0] == '/')
        return tracePath;
    if (configDir.empty())
        return tracePath;
    if (configDir.back() == '/')
        return configDir + tracePath;
    return configDir + "/" + tracePath;
}

} // namespace ntn

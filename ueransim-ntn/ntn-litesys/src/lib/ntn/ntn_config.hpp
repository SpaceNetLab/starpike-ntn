//
// Trace-based LEO NTN extension for UERANSIM (ntn-litesys).
//

#pragma once

#include "ntn_types.hpp"

#include <string>

namespace YAML
{
class Node;
}

namespace ntn
{

NtnConfig parseNtnConfig(const YAML::Node &root, const std::string &configFilePath);

std::string configFileDir(const std::string &configFilePath);

} // namespace ntn

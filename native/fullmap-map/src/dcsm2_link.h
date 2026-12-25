// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FULLMAP_DCSM2_LINK_H
#define FULLMAP_DCSM2_LINK_H

#include <sstream>
#include <string>

namespace woc {

enum class Dcsm2Link { Unknown, Starting, Ready, Lost };

// Called for a validated, fresh renderer status snapshot.
inline Dcsm2Link dcsm2_link_from_status(const std::string &text)
{
    const std::string prefix = "\ndcsm: Dcsm2 ";
    const size_t pos = text.find(prefix);
    if (pos == std::string::npos)
        return Dcsm2Link::Unknown;
    const size_t start = pos + prefix.size();
    const std::string row = text.substr(start, text.find('\n', start) - start);
    const std::string up = "available for ", down = "not available for ";
    const bool available = row.compare(0, up.size(), up) == 0;
    if (!available && row.compare(0, down.size(), down) != 0)
        return Dcsm2Link::Unknown;
    std::istringstream data(row.substr(available ? up.size() : down.size()));
    long long seconds = 0;
    std::string unit;
    if (!(data >> seconds >> unit) || seconds < 0 || unit != "s;")
        return Dcsm2Link::Unknown;
    if (!available)
        return Dcsm2Link::Lost;
    return seconds >= 2 ? Dcsm2Link::Ready : Dcsm2Link::Starting;
}

} // namespace woc
#endif

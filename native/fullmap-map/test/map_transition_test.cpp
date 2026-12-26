// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cassert>
#include <string>
#include <vector>

#include "log.h"
#include "map_transition.h"

int main()
{
    uint64_t log_seq = 0;
    woc::MapTransition trace("test-version", "test-boot");
    trace.request("classic", "panel-extended", 120, 0, 0, 70000);
    woc::MapPresentation map;
    trace.observe(map, "starting", 70010);
    trace.observe_renderer("", 70010);
    map.connected = true;
    map.layer = 1;
    map.target = "panel";
    map.extended = true;
    map.layer_state = "waiting";
    map.target_reason = "map slot busy";
    map.rendering = "checking";
    map.retry_in_ms = "1500";
    trace.observe(map, "starting", 70020);
    trace.observe_renderer("upload: ok\ndcsm: Dcsm2 available for 4 s", 70020);
    map.frame_submitted = true;
    trace.observe(map, "starting", 70030);
    map.layer_state = "shown";
    map.rendering = "verified";
    for (int i = 0; i < 300; i++)
        trace.observe(map, "showing", 70040 + i);
    trace.observe_renderer("upload: ok\ndcsm: Dcsm2 not available for 0 s", 71000);
    trace.observe_renderer("upload: ok\ndcsm: Dcsm2 available for 0 s", 72000);
    trace.observe(map, "showing", 90000);
    assert(!trace.active());

    std::vector<std::string> lines;
    cld::log_lines_since(&log_seq, &lines);
    auto count = [&](const std::string &part) {
        return std::count_if(lines.begin(), lines.end(), [&](const std::string &line) {
            return line.find(part) != std::string::npos;
        });
    };
    assert(lines.size() == 10);
    const std::string prefix = "map transition: {\"transition\":";
    const std::string id = lines.front().substr(0, lines.front().find(',', prefix.size()) + 1);
    assert(count(id) == 10 && count("\"boot_id\":\"test-boot\",\"version\":\"test-version\"") == 10);
    assert(count("\"event\":\"first_frame_submitted\"") == 1);
    assert(count("\"target_reason\":\"map slot busy\",\"target_rendering\":\"checking\",\"target_retry_in_ms\":\"1500\"") == 1);
    assert(count("\"target_rendering\":\"verified\"") == 1);
    assert(count("\"monotonic_ms\":70030,\"elapsed_ms\":30") == 1);
    assert(count("\"availability\":\"unknown\"") == 1);
    assert(count("\"availability\":\"available\"") == 2);
    assert(count("\"availability\":\"unavailable\"") == 1);
    assert(count("\"reason\":\"window_elapsed\",\"frame_submitted\":true,\"layer_shown\":true") == 1);

    trace.request("panel-extended", "classic", 100, 0, 0, 91000);
    trace.request("classic", "invalid", 100, 0, 0, 91000);
    trace.reject(91000);
    assert(!trace.active());
    lines.clear();
    cld::log_lines_since(&log_seq, &lines);
    assert(lines.size() == 4 && count("\"reason\":\"superseded\"") == 1 && count("\"reason\":\"rejected\"") == 1);
    assert(count("-91000-2\"") == 2 && count("-91000-3\"") == 2);

    trace.request("classic", "panel-safe", 100, 0, 0, 92000);
    trace.defer(92000);
    assert(!trace.active());
    lines.clear();
    cld::log_lines_since(&log_seq, &lines);
    assert(lines.size() == 2 && count("\"reason\":\"deferred_until_restart\"") == 1);
}

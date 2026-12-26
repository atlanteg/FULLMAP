// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_transition.h"

#include <unistd.h>
#include <tuple>
#include <utility>

#include "control.h"
#include "log.h"

namespace woc {

namespace {
const int64_t kWindowMs = 20000;
const unsigned kMaxStateChanges = 16;

auto presentation_state(const MapPresentation &map)
{
    return std::tie(map.layer, map.connected, map.extended, map.target, map.target_state, map.holder, map.layer_state,
                    map.target_reason, map.rendering, map.renderer_quarantine);
}
}

MapTransition::MapTransition(std::string version, std::string boot_id)
    : version_(std::move(version)), boot_id_(std::move(boot_id)) {}

void MapTransition::event(const char *kind, int64_t now, const std::string &fields) const
{
    const std::string line = "{\"transition\":" + json_escape(id_) + ",\"event\":" + json_escape(kind) +
        ",\"boot_id\":" + json_escape(boot_id_) + ",\"version\":" + json_escape(version_) +
        ",\"monotonic_ms\":" + std::to_string(now) + ",\"elapsed_ms\":" + std::to_string(now - started_) +
        fields + "}";
    log_info("map transition: %s", line.c_str());
}

void MapTransition::finish(const char *reason, int64_t now)
{
    event("end", now, ",\"reason\":" + json_escape(reason) +
          ",\"frame_submitted\":" + (first_frame_ ? "true" : "false") +
          ",\"layer_shown\":" + (layer_shown_ ? "true" : "false"));
    id_.clear();
}

void MapTransition::request(const std::string &from, const std::string &mode, unsigned zoom, int x, int y, int64_t now)
{
    if (active())
        finish("superseded", now);
    id_ = std::to_string(getpid()) + "-" + std::to_string(now) + "-" + std::to_string(++sequence_);
    started_ = now;
    link_.clear();
    first_frame_ = layer_shown_ = false;
    state_changes_ = 0;
    event("request", now, ",\"from\":" + json_escape(from) + ",\"mode\":" + json_escape(mode) +
          ",\"zoom_pct\":" + std::to_string(zoom) + ",\"x\":" + std::to_string(x) +
          ",\"y\":" + std::to_string(y));
}

void MapTransition::reject(int64_t now)
{
    finish("rejected", now);
}

void MapTransition::defer(int64_t now)
{
    finish("deferred_until_restart", now);
}

void MapTransition::observe(const MapPresentation &map, const std::string &state, int64_t now)
{
    if (now - started_ >= kWindowMs) {
        finish("window_elapsed", now);
        return;
    }
    layer_shown_ |= map.layer_state == "shown";
    if (state_changes_ < kMaxStateChanges &&
        (state_changes_ == 0 || state != state_ || presentation_state(map) != presentation_state(previous_))) {
        state_ = state;
        previous_ = map;
        state_changes_++;
        event("presentation", now, ",\"map_state\":" + json_escape(state) + ",\"target\":" + json_escape(map.target) +
              ",\"target_state\":" + json_escape(map.target_state.substr(0, 64)) +
              ",\"target_reason\":" + json_escape(map.target_reason.substr(0, 160)) +
              ",\"target_rendering\":" + json_escape(map.rendering.substr(0, 32)) +
              ",\"target_retry_in_ms\":" + json_escape(map.retry_in_ms.substr(0, 16)) +
              ",\"renderer_quarantine\":" + json_escape(map.renderer_quarantine.substr(0, 160)) +
              ",\"holder\":" + json_escape(map.holder.substr(0, 64)) +
              ",\"layer\":" + std::to_string(map.layer) + ",\"layer_state\":" + json_escape(map.layer_state.substr(0, 64)) +
              ",\"renderer_connected\":" + (map.connected ? "true" : "false") +
              ",\"extension_selected\":" + (map.extended ? "true" : "false"));
    }
    if (map.frame_submitted && !first_frame_) {
        first_frame_ = true;
        event("first_frame_submitted", now, ",\"layer\":" + std::to_string(map.layer) +
              ",\"target\":" + json_escape(map.target));
    }
}

void MapTransition::observe_renderer(const std::string &report, int64_t now)
{
    const char *link = "unknown";
    if (report.find("\ndcsm: Dcsm2 available for ") != std::string::npos)
        link = "available";
    else if (report.find("\ndcsm: Dcsm2 not available ") != std::string::npos)
        link = "unavailable";
    if (link_ != link) {
        link_ = link;
        event("dcsm", now, ",\"availability\":" + json_escape(link_));
    }
}

}  // namespace woc

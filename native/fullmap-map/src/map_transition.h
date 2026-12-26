// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FULLMAP_MAP_TRANSITION_H
#define FULLMAP_MAP_TRANSITION_H

#include <cstdint>
#include <string>

namespace woc {

struct MapPresentation {
    uint32_t layer = 0;
    bool connected = false;
    bool extended = false;
    bool frame_submitted = false;
    std::string target, target_state, holder, layer_state;
    std::string target_reason, rendering, retry_in_ms, renderer_quarantine;
};

class MapTransition {
public:
    MapTransition(std::string version, std::string boot_id);
    void request(const std::string &from, const std::string &mode, unsigned zoom, int x, int y, int64_t now);
    void reject(int64_t now);
    void defer(int64_t now);
    bool active() const { return !id_.empty(); }
    void observe(const MapPresentation &map, const std::string &state, int64_t now);
    void observe_renderer(const std::string &report, int64_t now);

private:
    void event(const char *kind, int64_t now, const std::string &fields = {}) const;
    void finish(const char *reason, int64_t now);

    std::string version_, boot_id_, id_, state_, link_;
    MapPresentation previous_;
    int64_t started_ = 0;
    unsigned sequence_ = 0, state_changes_ = 0;
    bool first_frame_ = false, layer_shown_ = false;
};

}  // namespace woc

#endif

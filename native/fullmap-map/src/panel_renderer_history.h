// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FULLMAP_PANEL_RENDERER_HISTORY_H
#define FULLMAP_PANEL_RENDERER_HISTORY_H

#include <array>
#include <cstdint>
#include <string>

#include "dcsm2_link.h"

namespace woc {

struct MapPresentation;
enum class Id7PanelRenderer { Default, Compatibility, AuraMap };

class PanelRendererHistory {
public:
    PanelRendererHistory(std::string path, const std::string &version, Id7PanelRenderer active);
    const char *result(Id7PanelRenderer renderer) const;
    void observe(int64_t now, uint32_t panel_layer, const MapPresentation &map,
                 Dcsm2Link link, int64_t last_frame);
    void guarded_link_loss(int64_t now, uint32_t panel_layer);

private:
    enum class Result : char { Untested = '-', Worked = 'W', LinkLost = 'L' };
    void record(Result result);
    void reset(uint32_t layer);

    std::string path_, header_;
    Id7PanelRenderer active_;
    std::array<Result, 3> results_{{Result::Untested, Result::Untested, Result::Untested}};
    uint32_t layer_ = 0;
    int64_t stable_since_ = -1, first_frame_ = -1, last_verified_ = -1;
};

}  // namespace woc

#endif

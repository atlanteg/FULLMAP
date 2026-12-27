// SPDX-License-Identifier: GPL-3.0-or-later
#include "panel_renderer_history.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#include "keyframe_ask.h"
#include "log.h"
#include "map_transition.h"

namespace woc {
namespace {

constexpr int64_t kStableMs = 30000;
constexpr int64_t kObservationGapMs = 2500;
// A stationary map on some phones only sends a frame about every ten seconds.
constexpr int64_t kFrameAgeMs = 15000;

}  // namespace

PanelRendererHistory::PanelRendererHistory(std::string path, const std::string &version, Id7PanelRenderer active)
    : path_(std::move(path)), header_("1 " + version + "\n"), active_(active)
{
    if (path_.empty())
        return;
    const int fd = open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return;
    char data[256];
    struct stat st {};
    const auto expected = header_.size() + results_.size() + 1;
    const auto n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == (off_t)expected
        ? read(fd, data, sizeof data) : -1;
    close(fd);
    if (n != (ssize_t)expected ||
        std::string(data, header_.size()) != header_ || data[n - 1] != '\n')
        return;
    auto parsed = results_;
    for (size_t i = 0; i < parsed.size(); ++i) {
        const auto result = static_cast<Result>(data[header_.size() + i]);
        if (result != Result::Untested && result != Result::Worked && result != Result::LinkLost)
            return;
        parsed[i] = result;
    }
    results_ = parsed;
}

const char *PanelRendererHistory::result(Id7PanelRenderer renderer) const
{
    switch (results_[static_cast<size_t>(renderer)]) {
    case Result::Worked: return "worked";
    case Result::LinkLost: return "link-lost";
    case Result::Untested: return "untested";
    }
    return "untested";
}

void PanelRendererHistory::reset(uint32_t layer)
{
    layer_ = layer;
    stable_since_ = first_frame_ = last_verified_ = -1;
}

void PanelRendererHistory::observe(int64_t now, uint32_t panel_layer, const MapPresentation &map,
                                   Dcsm2Link link, int64_t last_frame)
{
    if (panel_layer != layer_ || (last_verified_ >= 0 && now - last_verified_ > kObservationGapMs))
        reset(panel_layer);
    if (!panel_layer || link != Dcsm2Link::Ready || !map.connected || map.layer != panel_layer ||
        map.target != "panel" || map.layer_state != "shown" || !map.frame_submitted ||
        map.rendering != "verified" || last_frame < 0 || now - last_frame > kFrameAgeMs) {
        stable_since_ = first_frame_ = -1;
        return;
    }
    last_verified_ = now;
    if (stable_since_ < 0) {
        stable_since_ = now;
        first_frame_ = last_frame;
    }
    if (now - stable_since_ >= kStableMs && last_frame > first_frame_)
        record(Result::Worked);
}

void PanelRendererHistory::guarded_link_loss(int64_t now, uint32_t panel_layer)
{
    if (panel_layer && panel_layer == layer_ && last_verified_ >= 0 &&
        now - last_verified_ <= kObservationGapMs)
        record(Result::LinkLost);
    reset(0);
}

void PanelRendererHistory::record(Result result)
{
    auto &saved = results_[static_cast<size_t>(active_)];
    if (saved == result)
        return;
    saved = result;
    if (path_.empty())
        return;
    std::string data = header_;
    for (const auto entry : results_)
        data += static_cast<char>(entry);
    data += '\n';
    std::string err;
    if (!write_request(path_, data, &err))
        log_warn("fullscreen renderer history: could not save result: %s", err.c_str());
}

}  // namespace woc

// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WOC_FULLSCREEN_RETRY_H
#define WOC_FULLSCREEN_RETRY_H

#include "dcsm2_link.h"
#include "map_transition.h"

namespace woc {

class FullscreenRetry {
public:
    enum class Action { None, Start, Relock, Confirm };

    FullscreenRetry(const std::string &lock_path, const std::string &boot_id, bool selected);
    bool locked() const { return locked_; }
    bool trying() const { return phase_ == Phase::Trying; }
    bool waiting() const { return phase_ == Phase::Waiting; }
    bool can_arm(bool selected) const;
    bool arm(bool selected, std::string *err);
    bool record_lock(std::string *err);
    const char *status() const;
    const char *outcome() const;
    Action observe(int64_t now, Dcsm2Link link, bool selected, bool live, const MapPresentation &map,
                   bool renderer_held = false);

private:
    enum class Phase { Idle, Armed, Waiting, Trying };
    enum class Outcome { None, Confirmed, Failed };
    const std::string lock_path_, request_path_, boot_id_;
    bool locked_ = false;
    Phase phase_ = Phase::Idle;
    Outcome outcome_ = Outcome::None;
    int64_t started_at_ = 0, shown_since_ = -1;
    uint32_t layer_ = 0;
    bool connected_ = false;
};

} // namespace woc
#endif

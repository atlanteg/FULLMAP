// SPDX-License-Identifier: GPL-3.0-or-later
#include "fullscreen_retry.h"
#include "keyframe_ask.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace woc {
namespace {

const std::string kLockRecord = "dcsm2-link-reset\n";
constexpr int64_t kTryMs = 90000;
constexpr int64_t kStableMs = 30000;

bool valid_boot(const std::string &id)
{
    if (id.size() != 36)
        return false;
    for (size_t i = 0; i < id.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-')
                return false;
        } else if ((id[i] < '0' || id[i] > '9') && (id[i] < 'a' || id[i] > 'f')) {
            return false;
        }
    }
    return true;
}

std::string read_record(const std::string &path)
{
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return {};
    char bytes[80];
    const ssize_t n = read(fd, bytes, sizeof bytes);
    close(fd);
    return n > 0 && n < static_cast<ssize_t>(sizeof bytes) ? std::string(bytes, n) : std::string();
}

bool sync_path(const std::string &path, int flags, std::string *err)
{
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | flags);
    if (fd >= 0) {
        const int rc = fsync(fd);
        const int saved = errno;
        close(fd);
        if (rc == 0)
            return true;
        errno = saved;
    }
    *err = path + ": " + std::strerror(errno);
    return false;
}

bool sync_parent(const std::string &path, std::string *err)
{
    const auto slash = path.find_last_of('/');
    return sync_path(slash == std::string::npos ? "." : slash == 0 ? "/" : path.substr(0, slash),
                     O_DIRECTORY, err);
}

bool remove_record(const std::string &path, std::string *err)
{
    if (unlink(path.c_str()) != 0) {
        *err = path + ": " + std::strerror(errno);
        return false;
    }
    return sync_parent(path, err);
}

} // namespace

FullscreenRetry::FullscreenRetry(const std::string &lock_path, const std::string &boot_id, bool selected)
    : lock_path_(lock_path), request_path_(lock_path + ".retry"), boot_id_(boot_id),
      locked_(read_record(lock_path_) == kLockRecord)
{
    const std::string record = read_record(request_path_);
    if (!valid_boot(boot_id_) || (record.size() != 37 && record.size() != 74) ||
        record[36] != '\n' || record.back() != '\n')
        return;
    const std::string previous_boot = record.substr(0, 36);
    if (!valid_boot(previous_boot))
        return;
    if (record.size() == 37 && locked_ && previous_boot == boot_id_) {
        phase_ = Phase::Armed;
        return;
    }
    std::string err;
    // Bind the grant to this boot, so a daemon restart can still wait for the
    // shared renderer but another boot cannot replay the trial.
    if (record.size() == 74) {
        if (locked_ && selected && previous_boot != boot_id_ && record.compare(37, 36, boot_id_) == 0)
            phase_ = Phase::Waiting;
        else
            remove_record(request_path_, &err);
        return;
    }
    if (!locked_ || !selected) {
        remove_record(request_path_, &err);
        return;
    }
    if (write_request(request_path_, record + boot_id_ + '\n', &err) &&
        sync_path(request_path_, 0, &err) && sync_parent(request_path_, &err))
        phase_ = Phase::Waiting;
}

bool FullscreenRetry::can_arm(bool selected) const
{
    return locked_ && phase_ == Phase::Idle && selected && valid_boot(boot_id_);
}

bool FullscreenRetry::arm(bool selected, std::string *err)
{
    if (phase_ == Phase::Armed)
        return true;
    if (!can_arm(selected)) {
        *err = "fullscreen is not eligible for a retry";
        return false;
    }
    if (!write_request(request_path_, boot_id_ + '\n', err))
        return false;
    if (!sync_path(request_path_, 0, err) || !sync_parent(request_path_, err)) {
        std::string ignored;
        remove_record(request_path_, &ignored);
        return false;
    }
    phase_ = Phase::Armed;
    outcome_ = Outcome::None;
    return true;
}

bool FullscreenRetry::record_lock(std::string *err)
{
    locked_ = true;
    phase_ = Phase::Idle;
    outcome_ = Outcome::None;
    return write_request(lock_path_, kLockRecord, err) && sync_path(lock_path_, 0, err) &&
           sync_parent(lock_path_, err);
}

const char *FullscreenRetry::status() const
{
    switch (phase_) {
    case Phase::Armed: return "armed";
    case Phase::Waiting: return "waiting";
    case Phase::Trying: return "trying";
    case Phase::Idle: return locked_ ? "locked" : "off";
    }
    return "off";
}

const char *FullscreenRetry::outcome() const
{
    switch (outcome_) {
    case Outcome::Confirmed: return "confirmed";
    case Outcome::Failed: return "failed";
    case Outcome::None: return "";
    }
    return "";
}

FullscreenRetry::Action FullscreenRetry::observe(int64_t now, Dcsm2Link link, bool selected, bool live,
                                                const MapPresentation &map, bool renderer_held)
{
    if (phase_ == Phase::Waiting && selected && live && link == Dcsm2Link::Ready && !renderer_held) {
        std::string err;
        // Consume durably before the first display request, also across daemon restarts.
        if (!remove_record(request_path_, &err)) {
            phase_ = Phase::Idle;
            outcome_ = Outcome::Failed;
            return Action::Relock;
        }
        phase_ = Phase::Trying;
        started_at_ = now;
        shown_since_ = -1;
        layer_ = 0;
        connected_ = false;
        return Action::Start;
    }
    if (phase_ != Phase::Trying)
        return Action::None;
    if (!selected || !live || link == Dcsm2Link::Lost || link == Dcsm2Link::Starting ||
        (connected_ && !map.connected) || (layer_ && map.layer != layer_)) {
        phase_ = Phase::Idle;
        outcome_ = Outcome::Failed;
        return Action::Relock;
    }
    // The common renderer can block us between a clear status snapshot and our hello.
    // While it has never admitted this connection, its wait uses no time from our attempt.
    if (renderer_held && !connected_ && !map.connected) {
        started_at_ = now;
        return Action::None;
    }
    if (now - started_at_ >= kTryMs) {
        phase_ = Phase::Idle;
        outcome_ = Outcome::Failed;
        return Action::Relock;
    }
    if (map.target == "panel" && map.layer)
        layer_ = map.layer;
    connected_ |= map.connected;
    // Old renderers omit the field. Some displays cannot report subscriptions.
    const bool scene_ready = map.rendering.empty() || map.rendering == "verified" || map.rendering == "unobservable";
    if (renderer_held || link != Dcsm2Link::Ready || !layer_ || map.layer_state != "shown" ||
        !map.frame_submitted || !scene_ready) {
        shown_since_ = -1;
        return Action::None;
    }
    if (shown_since_ < 0)
        shown_since_ = now;
    if (now - shown_since_ < kStableMs)
        return Action::None;
    phase_ = Phase::Idle;
    std::string err;
    if (!remove_record(lock_path_, &err)) {
        record_lock(&err);
        outcome_ = Outcome::Failed;
        return Action::Relock;
    }
    locked_ = false;
    outcome_ = Outcome::Confirmed;
    return Action::Confirm;
}

} // namespace woc

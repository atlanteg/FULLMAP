// SPDX-License-Identifier: GPL-3.0-or-later
/* Read-only cooperation with Turn View through the shared renderer's
 * diagnostic file. Do NOT connect to Turn View's control socket: even a
 * read-only client inhibits its camera-app auto-start. Its ID7 settings
 * deliberately save enabled=false, so those are not runtime state either.
 *
 * The renderer atomically publishes status_path once a second (its
 * service.cpp / README, "settings"). A visible or waiting Turn View layer
 * on map/panel makes FULLMAP release only its cluster feed. Waiting counts
 * because our panel may be what prevents that layer becoming shown. The
 * HUD and the user's cluster choice are independent. Read errors keep the
 * last known decision; two different clear snapshots restore that choice.
 */
#ifndef FULLMAP_TURNVIEW_YIELD_H
#define FULLMAP_TURNVIEW_YIELD_H
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctime>
#include <sstream>
#include <string>
#include "dcsm2_link.h"

namespace woc {
class TurnViewYield {
public:
    explicit TurnViewYield(bool cluster, const std::string &file = "/run/cluster-render/status.txt")
        : requested_(cluster), file_(file) {}
    void set_cluster(bool on) { requested_ = on; }
    bool cluster_requested() const { return requested_; }
    bool cluster_enabled() const { return requested_ && !paused_; }
    bool paused() const { return paused_; }
    Dcsm2Link dcsm2_link() const { return dcsm2_link_; }
    const std::string &renderer_quarantine() const { return renderer_quarantine_; }
    bool renderer_recovering() const { return renderer_recovering_; }

    // A complete renderer snapshot, not a search for a substring in logs.
    static bool parse(const std::string &text, bool *active)
    {
        if (text.empty() || text.size() > 1048576 || text.back() != '\n') return false;
        bool upload = false, map = false, panel = false, hit = false;
        std::istringstream lines(text); std::string line;
        while (std::getline(lines, line)) {
            if (line.compare(0, 12, "upload: cap ") == 0) upload = true;
            if (line.compare(0, 12, "target map: ") == 0) map = true;
            if (line.compare(0, 14, "target panel: ") == 0) panel = true;
            if (line.compare(0, 6, "layer ") != 0) continue;
            std::istringstream row(line); std::string label, id, kind, of, app, on, target;
            if (!(row >> label >> id >> kind >> of >> app >> on >> target)) return false;
            if (of != "of" || on != "on" || target.empty() || target.back() != ',') return false;
            if (app != "iteriodev-turnview" && app != "turnview") continue;
            target.pop_back();
            if (target != "map" && target != "panel") continue; // never HUD or CID
            const size_t sep = line.find(": ", line.find(" on "));
            if (sep == std::string::npos) return false;
            const std::string state = line.substr(sep + 2, line.find(' ', sep + 2) - (sep + 2));
            if (state == "shown" || state == "waiting" || state == "suspended") hit = true;
            else if (state != "hidden" && state != "stalled" && state != "error") return false;
        }
        if (!upload || !map || !panel) return false;
        *active = hit; return true;
    }
    // Public pure-state entry point for the host regression tests.
    void observe(const std::string &text, const std::string &revision, long long now)
    {
        bool active = false;
        if (!parse(text, &active)) { unavailable(); return; }
        if (revision == revision_) return;
        revision_ = revision;
        dcsm2_link_ = dcsm2_link_from_status(text);
        // A retry waits behind the renderer's own protection even before it opens a map connection.
        const std::string quarantine = "\nloss guard: fullmap-map quarantined until the next ignition cycle: ";
        const size_t guard = text.find(quarantine);
        if (guard != std::string::npos) {
            const size_t reason = guard + quarantine.size();
            renderer_quarantine_ = text.substr(reason, text.find('\n', reason) - reason);
        } else {
            renderer_quarantine_.clear();
        }
        renderer_recovering_ =
            text.find("\nloss guard: the apps let back one at a time") != std::string::npos;
        if (active) { paused_ = true; clear_count_ = 0; return; }
        if (!paused_) return;
        if (!clear_count_) clear_since_ = now;
        ++clear_count_;
        if (clear_count_ >= 2 && now - clear_since_ >= 750) { paused_ = false; clear_count_ = 0; }
    }
    void unavailable()
    {
        clear_count_ = 0; // never interpret missing Turn View data as "off"
        dcsm2_link_ = Dcsm2Link::Unknown;
    }
    void poll(long long now)
    {
        if (last_poll_ >= 0 && now - last_poll_ < 250) return;
        last_poll_ = now;
        const int fd = open(file_.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd < 0) { unavailable(); return; }
        struct stat st;
        if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 1048576 ||
            (st.st_uid != 0 && st.st_uid != 5000 && st.st_uid != getuid()) || (st.st_mode & 0022) ||
            std::time(nullptr) - st.st_mtime > 5 || st.st_mtime - std::time(nullptr) > 2) {
            close(fd); unavailable(); return;
        }
        std::string text((size_t)st.st_size, '\0'); size_t n = 0;
        while (n < text.size()) {
            const ssize_t got = read(fd, &text[n], text.size() - n);
            if (got <= 0) break;
            n += (size_t)got;
        }
        close(fd);
        if (n != text.size()) { unavailable(); return; }
#ifdef __APPLE__
        const long ns = st.st_mtimespec.tv_nsec;
#else
        const long ns = st.st_mtim.tv_nsec;
#endif
        const std::string rev = std::to_string((unsigned long long)st.st_ino) + ":" +
            std::to_string((long long)st.st_mtime) + ":" + std::to_string(ns) + ":" + std::to_string(st.st_size);
        observe(text, rev, now);
    }
private:
    bool requested_, paused_ = false;
    std::string file_, revision_;
    std::string renderer_quarantine_;
    bool renderer_recovering_ = false;
    Dcsm2Link dcsm2_link_ = Dcsm2Link::Unknown;
    unsigned clear_count_ = 0;
    long long clear_since_ = 0, last_poll_ = -1;
};
} // namespace woc
#endif

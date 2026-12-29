// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
/* fullmap-map: decode the captured CarPlay 2nd-screen H.264 (the Waze/Maps
 * cluster map) and hand it to the shared cluster renderer (cluster-render),
 * which draws it in a cluster slot. The service runs from boot, so it decodes
 * from the stream's first keyframe; the map goes up with the first non-blank
 * picture and comes down when the stream ends, freezes or stays blank
 * (map_feed.h, freeze_watch.h). The control socket
 * reports its status and log to the Waze app.
 *
 *   fullmap-map [-c FILE] [-s key=value]...     serve the control socket
 *   fullmap-map [-c FILE] run sail|map|panel
 *                                                   map that target from now on,
 *                                                   and follow the status from a shell
 *                                                   (sail = map, the native central-map slot)
 *   fullmap-map [-c FILE] bench-pack I420_FILE  time the packed-motion packing
 *
 * The H.264 reaches this tool through the sink the carplay patch points at
 * (patch/carplay_patch.js --sink/--capture), after the patch advertises the 2nd
 * display and makes CarPlay self-start the stream (PATCH.md Edits 1 and 3). It
 * receives on the media bus (avb_stream, the AVB capture mode), a local UDP
 * socket (udp_port) and the FIFO. README.md. */
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include "resolution_compat.h"
#include <poll.h>
#include <pthread.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

#include "alt_screen.h"
#include "bc_overlay.h"
#include "config.h"
#include "control.h"
#include "fullview.h"
#include "guide_setting.h"
#include "fullmap_locale.h"
#include "head_unit.h"
#include "keyframe_ask.h"
#include "layout_state.h"
#include "log.h"
#include "block_pack.h"
#include "map_feed.h"
#include "map_feeds.h"
#include "fullscreen_retry.h"
#include "turnview_yield.h"
#include "map_geometry.h"
#include "map_state.h"
#include "map_transition.h"
#include "refused.h"
#include "video_producer.h"
#include "yuv_atlas.h"

using namespace cld;
using namespace woc;
using crk::atlas_height;
using crk::block_bytes;
using crk::pack_blocks;
using crk::texture_size_error;

/* component.json's version, given by the target build. */
#ifndef WOC_VERSION
#define WOC_VERSION ""
#endif

namespace {

/* Accepted and ignored, so a local_conf that sets them still starts the
 * service: the map is drawn by the shared renderer, whose own configuration
 * owns the slots, scene ids and the upload budget. */
const char *const kIgnoredKeys[] = {"tex_format",         "upload",          "dirty_tiles",
                                    "max_frame_textures", "resource_linger_ms", "resource_fetch_log",
                                    "texture_replay",     "texture_replay_frames", "mutable_r8",
                                    "upload_kb_per_s",    "upload_burst_ms"};

/* A whole number in range, for the control socket and FullView settings. */
bool whole_number(const std::string &text, long lo, long hi, long *out)
{
    if (text.empty())
        return false;
    char *end = nullptr;
    const long v = std::strtol(text.c_str(), &end, 10);
    if (!end || *end || v < lo || v > hi)
        return false;
    *out = v;
    return true;
}

volatile sig_atomic_t g_stop;
void on_signal(int) { g_stop = 1; }

const char *id7_panel_renderer_name(Id7PanelRenderer renderer)
{
    switch (renderer) {
    case Id7PanelRenderer::Default: return "default";
    case Id7PanelRenderer::Compatibility: return "compatibility";
    case Id7PanelRenderer::AuraMap: return "auramap";
    }
    return "default";
}

std::string panel_history_version()
{
    char target[128];
    const auto n = readlink("/var/opt/cluster-render/current", target, sizeof target);
    if (n <= 0 || n == sizeof target)
        return WOC_VERSION;
    const std::string version(target, n);
    return version.find_first_of("\r\n") == std::string::npos ? WOC_VERSION " " + version : WOC_VERSION;
}

std::string status_line(const FeedStatus &s, bool phone_layout, bool phone_turn_card, bool turnview_paused,
                        bool overspeed_alert, const FullscreenRetry &retry, bool retry_allowed,
                        const char *cluster_phase, Dcsm2Link link, bool live, bool renderer_recovering,
                        bool id7_supported, Id7PanelRenderer id7_active, Id7PanelRenderer id7_requested,
                        const PanelRendererHistory &panel_history, bool aura_shifted_edge)
{
    const std::string panel_results = id7_supported
        ? std::string("{\"default\":") + json_escape(panel_history.result(Id7PanelRenderer::Default)) +
          ",\"compatibility\":" + json_escape(panel_history.result(Id7PanelRenderer::Compatibility)) +
          ",\"auramap\":" + json_escape(panel_history.result(Id7PanelRenderer::AuraMap)) + "}"
        : "{}";
    const char *link_state = "unknown";
    switch (link) {
    case Dcsm2Link::Unknown: break;
    case Dcsm2Link::Starting: link_state = "starting"; break;
    case Dcsm2Link::Ready: link_state = "ready"; break;
    case Dcsm2Link::Lost: link_state = "lost"; break;
    }
    return "{\"ev\":\"status\",\"state\":" + json_escape(s.state) + ",\"target\":" + json_escape(s.target) +
           ",\"page\":" + json_escape(s.page) + ",\"reason\":" + json_escape(s.reason) +
           ",\"cluster_phase\":" + json_escape(cluster_phase) +
           ",\"dcsm2_link\":" + json_escape(link_state) +
           ",\"renderer_recovering\":" + (renderer_recovering ? "1" : "0") +
           ",\"renderer_quarantine\":" + json_escape(s.presentation.renderer_quarantine.substr(0, 512)) +
           ",\"target_state\":" + json_escape(s.presentation.target_state.substr(0, 64)) +
           ",\"target_reason\":" + json_escape(s.presentation.target_reason.substr(0, 256)) +
           ",\"target_rendering\":" + json_escape(s.presentation.rendering.substr(0, 32)) +
           ",\"target_retry_in_ms\":" + json_escape(s.presentation.retry_in_ms.substr(0, 16)) +
           ",\"phone_stream_active\":" + (live ? "1" : "0") +
           ",\"upload_cap_kb_per_s\":" + std::to_string(s.upload_cap_kb) +
           ",\"upload_reason\":" + json_escape(s.upload_reason) +
           ",\"fullmap_language\":" + json_escape(fullmap_mode()) +
           ",\"fullmap_effective_language\":" + json_escape(fullmap_language()) +
           ",\"overspeed_alert\":" + (overspeed_alert ? "1" : "0") +
           ",\"fullscreen_retry\":" + json_escape(retry.status()) +
           ",\"fullscreen_retry_allowed\":" + (retry_allowed ? "1" : "0") +
           ",\"fullscreen_retry_outcome\":" + json_escape(retry.outcome()) +
           ",\"hide_bmw_guidance\":" + (s.guide_hold ? "1" : "0") +
           ",\"guide_disabled\":" + (s.guide_disabled ? "1" : "0") +
           ",\"phone_layout\":" + (phone_layout ? "1" : "0") +
           ",\"phone_turn_card\":" + (phone_turn_card ? "1" : "0") +
           ",\"turn_card_size_pct\":" + std::to_string(s.turn_card_size_pct) +
           ",\"cluster\":" + (s.cluster ? "1" : "0") +
           ",\"turnview_paused\":" + (turnview_paused ? "1" : "0") + ",\"hud\":" + (s.hud ? "1" : "0") + ",\"hud_state\":" + json_escape(s.hud_state) +
           ",\"hud_waiting_for_display\":" + (s.hud_waiting_for_display ? "1" : "0") +
           ",\"hud_width_pct\":" + std::to_string(s.hud_width_pct) +
           ",\"hud_zoom_pct\":" + std::to_string(s.hud_zoom_pct) +
           ",\"hud_standard_width_pct\":" + std::to_string(s.hud_standard_width_pct) +
           ",\"hud_x\":" + std::to_string(s.hud_offset_x) + ",\"hud_y\":" + std::to_string(s.hud_offset_y) +
           /* The app's Full view section reads these and nothing else: it
            * greys the two mode buttons out unless fullview_mode is a string
            * (waze_cluster_control.js canChangeFullview), and shows the
            * car/compat line from fullview_car. Only the y offset used to be
            * published here, so the whole section sat disabled on the unit. */
           ",\"fullview_mode\":" + json_escape(s.fullview_mode) +
           ",\"fullview_active_mode\":" + json_escape(s.fullview_active_mode) +
           ",\"fullview_pending\":" + (s.fullview_pending ? "1" : "0") +
           ",\"fullview_soft_edge\":" + (s.fullview_soft_edge ? "1" : "0") +
           ",\"fullview_map_extension\":" +
                (s.fullview_map_extension && !(id7_supported && id7_active == Id7PanelRenderer::AuraMap) ? "1" : "0") +
           ",\"id7_panel_renderer\":" + json_escape(id7_supported ? id7_panel_renderer_name(id7_active) : "") +
           ",\"id7_panel_renderer_requested\":" + json_escape(id7_supported ? id7_panel_renderer_name(id7_requested) : "") +
           ",\"aura_shifted_edge\":" + (id7_supported ? (aura_shifted_edge ? "1" : "0") : "-1") +
           ",\"id7_panel_renderer_results\":" + panel_results +
           ",\"speed_limit_shade\":" + (s.speed_limit_shade ? "1" : "0") +
           ",\"fullview_car\":" + json_escape(s.fullview_car) +
           ",\"fullview_compatibility\":" + json_escape(s.fullview_compatibility) +
           ",\"fullview_warning\":" + json_escape(s.fullview_warning) +
           ",\"fullview_scale_pct\":" + std::to_string(s.fullview_scale_pct) +
           ",\"fullview_panel_scale_pct\":" + std::to_string(s.fullview_panel_scale_pct) +
           ",\"fullview_offset_x\":" + std::to_string(s.fullview_offset_x) +
           ",\"fullview_offset_y\":" + std::to_string(s.fullview_offset_y) +
           ",\"hud_keep_shown\":" + (s.hud_keep_shown ? "1" : "0") +
           ",\"hud_test\":" + (s.hud_test ? "1" : "0") +
           /* only while hosted: otherwise the line is as it always was */
           (s.hosted ? ",\"hosted\":1" : "") + "}";
}

/* A file's modification time (CLOCK_REALTIME ns) as monotonic ms. */
int64_t monotonic_ms_of(int64_t mtime_ns)
{
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    const int64_t real_ms = (int64_t)rt.tv_sec * 1000 + rt.tv_nsec / 1000000;
    return now_ms() - (real_ms - mtime_ns / 1000000);
}

class Layouts {
public:
    Layouts(uint32_t map_w, uint32_t map_h, const std::string &group) : state_(map_w, map_h)
    {
        std::string err;
        if (!make_layout_dir(kLayoutDir, group, &err))
            log_warn("layouts: %s", err.c_str());
        fd_ = bind_view_socket(kViewSocket, group, &err);
        if (fd_ < 0)
            log_warn("layouts: the view notices' socket: %s; carplay declares no layouts", err.c_str());
    }
    ~Layouts()
    {
        if (fd_ >= 0) {
            close(fd_);
            unlink(kViewSocket);
        }
    }
    int fd() const { return fd_; }
    bool offers_phone() const { return state_.offers(kPhoneLayout); }

    void read_notices()
    {
        char buf[128];
        ssize_t n;
        while ((n = recv(fd_, buf, sizeof buf, 0)) > 0) {
            ViewNotice v;
            if (n < 5 || memcmp(buf, "view ", 5) != 0)
                continue;
            if (!parse_notice(buf, (size_t)n, &v)) {
                log_warn("layouts: a view notice that is not \"view <w> <h> <x> <y> <ms>\": ignored");
                continue;
            }
            const char *why = state_.notice(v);
            log_info("layouts: view notice %ux%u+%u+%u at %lld ms%s%s", v.w, v.h, v.x, v.y, (long long)v.ms,
                     why ? ": ignored, " : "", why ? why : "");
        }
    }

    void tick(int64_t now, const std::string &wanted, VideoProducer *producer)
    {
        if (now - read_ms_ >= kReadMs) {
            read_ms_ = now;
            std::string text;
            const FileStamp ss = stamp_file(kSessionFile, &text);
            if (ss != session_) {
                session_ = ss;
                LayoutSession s;
                const char *why = ss.exists ? parse_session(text, &s) : nullptr;
                if (why)
                    log_warn("layouts: %s: %s; no layouts", kSessionFile, why);
                if (!why && ss.exists && !runs_as(s.pid, "carplay")) {
                    log_warn("layouts: %s: its writer (process %ld) is not a running carplay; no layouts", kSessionFile,
                             s.pid);
                    s = LayoutSession();
                }
                writer_ = s.pid;
                state_.set_session(s, ss.exists ? std::min(monotonic_ms_of(ss.mtime_ns), now) : -1);
                log_info("%s", state_.describe().c_str());
            } else if (writer_ && !runs_as(writer_, "carplay")) {
                log_info("layouts: carplay (process %ld) that wrote %s has ended; no layouts", writer_, kSessionFile);
                writer_ = 0;
                state_.set_session(LayoutSession(), -1);
            }
            const FileStamp cs = stamp_file(kCatalogueFile, &text);
            if (cs != catalogue_) {
                catalogue_ = cs;
                std::vector<CatalogueLayout> c;
                const char *why = cs.exists ? parse_catalogue(text, &c) : nullptr;
                if (why)
                    log_warn("layouts: %s: %s; the built-in layouts only", kCatalogueFile, why);
                state_.set_catalogue(c);
            }
        }
        state_.set_desired(wanted.empty() ? kMapLayout : wanted);
        std::string text, err;
        if (state_.request(now, &text)) {
            if (write_request(kLayoutRequest, text, &err))
                log_info("layouts: asked carplay for %s", text.substr(0, text.size() - 1).c_str());
            else
                log_warn("layouts: the select request could not be written: %s", err.c_str());
        }
        const LayoutServe &s = state_.serve();
        if (s.n != served_) {
            served_ = s.n;
            producer->set_layout(s);
            log_info("%s", state_.describe().c_str());
        }
    }

private:
    static const int64_t kReadMs = 250;
    LayoutState state_;
    int fd_ = -1;
    int64_t read_ms_ = -kReadMs;
    FileStamp session_, catalogue_;
    long writer_ = 0;
    uint64_t served_ = 0;
};

class Server : public Control::Handler {
public:
    Server(MapFeeds *feeds, GuideSetting *guide, PodLayout *layout, bool *phone_turn_card,
           const std::string &phone_card_path, TurnViewYield *turnview, const std::string &overspeed_path,
           MapTransition *transition, FullscreenRetry *retry)
        : feeds_(feeds), guide_(guide), layout_(layout), phone_turn_card_(phone_turn_card),
          phone_card_path_(phone_card_path), turnview_(turnview), overspeed_path_(overspeed_path),
          transition_(transition), retry_(retry) {}
    void set_control(Control *c) { control_ = c; }

    void apply_map_settings(const Config &saved, bool fullview_profile_loaded)
    {
        const bool cluster = saved.num("cluster") == 1, hud = saved.num("hud") == 1;
        const auto apply_cluster = [&]() {
            if (cluster != turnview_->cluster_requested()) {
                turnview_->set_cluster(cluster);
                feeds_->set_cluster(turnview_->cluster_enabled());
            }
        };
        const auto &fv = feeds_->fullview();
        const auto &current = fv.settings();
        const std::string &mode = saved.str("fullview_mode");
        const std::string chosen = (fullview_profile_loaded || mode == "classic") ? mode : "off";
        if (chosen != fv.mode_name() || saved.num("fullview_scale_pct") != current.scale_pct ||
            saved.num("fullview_panel_scale_pct") != current.panel_scale_pct ||
            saved.num("fullview_offset_x") != current.offset_x || saved.num("fullview_offset_y") != current.offset_y) {
            on_command({{"cmd", "fullview"}, {"mode", chosen}, {"scale_pct", saved.str("fullview_scale_pct")},
                        {"panel_scale_pct", saved.str("fullview_panel_scale_pct")},
                        {"offset_x", saved.str("fullview_offset_x")}, {"offset_y", saved.str("fullview_offset_y")}});
        }
        on_command({{"cmd", "hud"}, {"hud_width_pct", saved.str("hud_width_pct")},
                    {"hud_x", saved.str("hud_offset_x")}, {"hud_y", saved.str("hud_offset_y")},
                    {"hud_keep_shown", saved.str("hud_keep_shown")}});
        if (cluster)
            apply_cluster();
        feeds_->set_hud(hud);
        if (!cluster)
            apply_cluster();
    }

    /* start picks the cluster target the map goes to (`run`); cluster and
     * hud turn the map on each off or on ("on"), hud also sizes and places
     * the HUD's; the map itself
     * comes and goes with the stream. guide is the app's switch for BMW's
     * turn box (guide_setting.h). */
    void on_command(const std::map<std::string, std::string> &msg) override
    {
        const std::string &cmd = msg.at("cmd");
        auto it = msg.find("target");
        auto hide = msg.find("hide");
        auto pct = msg.find("hud_width_pct");
        auto hx = msg.find("hud_x"), hy = msg.find("hud_y"), on = msg.find("on");
        auto hks = msg.find("hud_keep_shown");
        auto htest = msg.find("hud_test");
        auto kmh = msg.find("kmh"), stest = msg.find("test");
        auto limit = msg.find("limit");
        if (cmd == "start" && it != msg.end()) {
            log_info("start %s", it->second.c_str());
            if (!feeds_->set_target(it->second))
                log_warn("start: the cluster renderer has no cluster target %s", it->second.c_str());
        } else if (cmd == "fullmap-language") {
            const auto mode = msg.find("mode"), hmi = msg.find("hmi");
            if (!fullmap_set_language(mode == msg.end() ? "" : mode->second, hmi == msg.end() ? "" : hmi->second))
                log_warn("FULLMAP: language was not saved");
        } else if (cmd == "overspeed-alert" && on != msg.end() && (on->second == "0" || on->second == "1")) {
            const bool enabled = on->second == "1";
            std::string err;
            if (enabled != feeds_->overspeed_alert()) {
                if (!write_request(overspeed_path_, enabled ? "1\n" : "0\n", &err))
                    log_warn("overspeed alert: cannot save the preference: %s", err.c_str());
                else
                    feeds_->set_overspeed_alert(enabled);
            }
            last_.clear(); // Send the real state even when the write failed.
        } else if (cmd == "fullscreen-retry") {
            const bool panel_selected = turnview_->cluster_requested() && feeds_->fullview().target_name() == "panel";
            std::string why;
            const bool armed = retry_->arm(panel_selected, &why);
            if (armed)
                log_info("fullscreen guard: one retry scheduled for the next MGU boot");
            else
                log_warn("fullscreen guard: retry was not scheduled: %s", why.c_str());
            control_->send(armed ? "{\"ev\":\"fullscreen-retry-reply\",\"ok\":true}"
                                 : "{\"ev\":\"fullscreen-retry-reply\",\"ok\":false}");
        } else if (cmd == "guide" && hide != msg.end() && guide_->set(hide->second)) {
            log_info("guide: BMW's turn box %s while the map shows", guide_->hide() ? "hidden" : "shown");
            feeds_->set_guide_hold(guide_->hide());
        } else if (cmd == "cluster" && on != msg.end() && (on->second == "0" || on->second == "1")) {
            turnview_->set_cluster(on->second == "1");
            feeds_->set_cluster(turnview_->cluster_enabled());
        } else if (cmd == "hud" && (on != msg.end() || pct != msg.end() || hx != msg.end() || hy != msg.end() ||
                                    hks != msg.end() || htest != msg.end())) {
            if (on != msg.end()) {
                if (on->second == "0" || on->second == "1")
                    feeds_->set_hud(on->second == "1");
                else
                    log_warn("hud: on must be 0 or 1, not %s", on->second.c_str());
            }
            if (pct != msg.end()) {
                const long v = std::strtol(pct->second.c_str(), nullptr, 10);
                if (v == 0 || (v >= 20 && v <= 100)) {
                    log_info("hud: map %ld%% wide", v);
                    feeds_->set_hud_width((unsigned)v);
                } else {
                    log_warn("hud: width %s out of range (0, or 20-100)", pct->second.c_str());
                }
            }
            /* and where it is: moved from the centre, in HUD pixels (-800..800 each; held inside the HUD) */
            if (hx != msg.end() || hy != msg.end()) {
                const long x = hx != msg.end() ? std::strtol(hx->second.c_str(), nullptr, 10) : feeds_->hud_offset_x();
                const long y = hy != msg.end() ? std::strtol(hy->second.c_str(), nullptr, 10) : feeds_->hud_offset_y();
                if (x >= -800 && x <= 800 && y >= -800 && y <= 800) {
                    log_info("hud: map moved %+ld,%+ld from the centre", x, y);
                    feeds_->set_hud_offset((int)x, (int)y);
                } else {
                    log_warn("hud: offset %ld,%ld out of range (-800..800)", x, y);
                }
            }
            /* and whether it stays shown over BMW's pop-ups */
            if (hks != msg.end()) {
                if (hks->second == "0" || hks->second == "1")
                    feeds_->set_hud_keep_shown(hks->second == "1");
                else
                    log_warn("hud: hud_keep_shown must be 0 or 1, not %s", hks->second.c_str());
            }
            /* and a test picture there instead of the map */
            if (htest != msg.end()) {
                if (htest->second == "0" || htest->second == "1")
                    feeds_->set_hud_test(htest->second == "1");
                else
                    log_warn("hud: hud_test must be 0 or 1, not %s", htest->second.c_str());
            }
        } else if (cmd == "speed" && (kmh != msg.end() || stest != msg.end())) {
            /* The app reads Vehicle2.statusCarSpeed2 over SOME/IP and pushes
             * whole km/h here. 65535 is that signal's invalid reading, and
             * anything outside a road-speed range is unknown: the pod then
             * shows two dashes rather than a stale or invented number.
             * "test" pins a value on the bench, and is also how to drive the
             * pod without a phone: {"cmd":"speed","test":"68"}, -1 to clear. */
            if (kmh != msg.end()) {
                const int64_t now = now_ms();
                int reading = -1;
                int64_t at = 0;
                if (speed_read_primary(&reading, now, kPrimarySpeedPath, &at)) {
                    SpeedStore::instance().set(reading, at, kPrimarySpeedStaleMs);
                } else {
                    const long v = std::strtol(kmh->second.c_str(), nullptr, 10);
                    auto stamp = msg.find("speed_at_ms");
                    if (stamp == msg.end()) {
                        at = now;
                    } else {
                        char *end = nullptr;
                        at = std::strtoll(stamp->second.c_str(), &end, 10);
                        if (*end != '\0' || at <= 0 || at > now)
                            at = 0;
                    }
                    SpeedStore::instance().set((v < 0 || v > 300) ? -1 : (int)v, at);
                }
            }
            if (stest != msg.end()) {
                const long v = std::strtol(stest->second.c_str(), nullptr, 10);
                SpeedStore::instance().set_test((v < 0 || v > 300) ? -1 : (int)v);
            }
        } else if (cmd == "limit" && limit != msg.end()) {
            /* The road's speed limit for the overspeed rim, when whoever is
             * driving knows it and the navigation does not publish one:
             * {"cmd":"limit","limit":"60"}, 0 to clear. It is a setting, not
             * a reading, so it stands until it is changed; the feed's own
             * value (guidance limit_kmh) is the fallback it overrides. */
            const long v = std::strtol(limit->second.c_str(), nullptr, 10);
            SpeedStore::instance().set_limit((v < 0 || v > 250) ? 0 : (int)v);
            log_info("alert: speed limit %ld km/h", (long)SpeedStore::instance().limit());
        } else if (cmd == "fullview" &&
                   (msg.count("mode") || msg.count("scale_pct") || msg.count("panel_scale_pct") || msg.count("offset_x") ||
                    msg.count("offset_y") || msg.count("keep_aspect") || msg.count("transparent"))) {
            FullViewEngine fv = feeds_->fullview();
            std::string err;
            bool ok = true;
            auto mode = msg.find("mode");
            auto scale = msg.find("scale_pct");
            auto panel_scale = msg.find("panel_scale_pct");
            auto fx = msg.find("offset_x"), fy = msg.find("offset_y");
            auto keep = msg.find("keep_aspect"), transparent = msg.find("transparent");
            if (mode != msg.end())
                ok = fv.set_mode(mode->second, &err) && ok;
            if (ok && scale != msg.end()) {
                long v = 0;
                ok = whole_number(scale->second, 50, 300, &v);
                err = ok ? "" : "scale_pct must be a whole number from 50 to 300";
                if (ok)
                    ok = fv.set_scale_pct((unsigned)v, &err);
            }
            if (ok && panel_scale != msg.end()) {
                long v = 0;
                ok = whole_number(panel_scale->second, 100, 160, &v) && fv.set_panel_scale_pct((unsigned)v, &err);
                if (!ok)
                    err = "panel_scale_pct must be 100, 120, 140 or 160";
            }
            if (ok && (fx != msg.end() || fy != msg.end())) {
                const long x = fx != msg.end() ? std::strtol(fx->second.c_str(), nullptr, 10)
                                               : fv.settings().offset_x;
                const long y = fy != msg.end() ? std::strtol(fy->second.c_str(), nullptr, 10)
                                               : fv.settings().offset_y;
                ok = fv.set_offset((int)x, (int)y, &err);
            }
            if (ok && keep != msg.end() &&
                (keep->second == "0" || keep->second == "1"))
                fv.set_keep_aspect(keep->second == "1");
            else if (keep != msg.end()) {
                ok = false;
                err = "keep_aspect must be 0 or 1";
            }
            if (ok && transparent != msg.end() &&
                (transparent->second == "0" || transparent->second == "1"))
                fv.set_transparent(transparent->second == "1");
            else if (transparent != msg.end()) {
                ok = false;
                err = "transparent must be 0 or 1";
            }
            const auto &old = feeds_->fullview();
            const bool trace = !ok || fv.status_text() != old.status_text();
            if (trace) {
                const auto &settings = fv.settings();
                const unsigned zoom = fv.resolved_mode() == FullViewMode::Classic ? settings.scale_pct : settings.panel_scale_pct;
                transition_->request(old.mode_name(), ok ? fv.mode_name() : "invalid", zoom,
                                     settings.offset_x, settings.offset_y, now_ms());
            }
            if (ok)
                ok = feeds_->set_fullview(fv, &err);
            if (trace) {
                if (!ok)
                    transition_->reject(now_ms());
                else if (feeds_->fullview_pending())
                    transition_->defer(now_ms());
            }
            if (!ok)
                log_warn("fullview: %s", err.c_str());
        } else if (cmd == "layout") {
            /* {"cmd":"layout","preset":"camera"} picks the places a dash
             * variant needs; speed_pod_dx and the other five move one card
             * on top of it; card_speed/card_turn/card_trip take a card off
             * the glass or put it back. All may come in one message. The
             * same keys work in the layout file, which is read again when it
             * changes. */
            bool changed = false;
            auto preset = msg.find("layout_preset");
            if (preset == msg.end())
                preset = msg.find("preset");
            if (preset != msg.end()) {
                if (layout_->select(preset->second))
                    changed = true;
                else
                    log_warn("layout: '%s' is not a preset (none, m, camera, both)", preset->second.c_str());
            }
            struct {
                const char *key;
                int *dst;
            } keys[] = {
                {"speed_pod_dx", &layout_->adjust.speed_dx}, {"speed_pod_dy", &layout_->adjust.speed_dy},
                {"turn_pod_dx", &layout_->adjust.turn_dx},   {"turn_pod_dy", &layout_->adjust.turn_dy},
                {"trip_pod_dx", &layout_->adjust.trip_dx},   {"trip_pod_dy", &layout_->adjust.trip_dy},
            };
            for (const auto &k : keys) {
                auto v = msg.find(k.key);
                if (v == msg.end())
                    continue;
                long n = 0;
                if (whole_number(v->second, -4096, 4096, &n)) {
                    *k.dst = (int)n;
                    changed = true;
                } else {
                    log_warn("layout: %s must be a whole number from -4096 to 4096", k.key);
                }
            }
            struct {
                const char *key;
                bool *dst;
            } flags[] = {
                {"card_speed", &layout_->cards.speed},
                {"card_turn", &layout_->cards.turn},
                {"card_trip", &layout_->cards.trip},
                {"card_bc", &layout_->cards.bc},
            };
            for (const auto &k : flags) {
                auto v = msg.find(k.key);
                if (v == msg.end())
                    continue;
                long n = 0;
                if (whole_number(v->second, 0, 1, &n)) {
                    *k.dst = (n == 1);
                    changed = true;
                } else {
                    log_warn("layout: %s must be 0 or 1", k.key);
                }
            }
            if (changed) {
                const PodShift s = layout_->shift(false);
                const PodShift ms = layout_->shift(true);
                feeds_->set_pod_shift(s, ms);
                feeds_->set_pod_switch(layout_->cards);
                log_info("layout: preset %s, cards at speed %+d,%+d turn %+d,%+d trip %+d,%+d; on %d%d%d%d",
                         layout_->preset.c_str(), s.speed_dx, s.speed_dy, s.turn_dx, s.turn_dy, s.trip_dx,
                         s.trip_dy, layout_->cards.speed ? 1 : 0, layout_->cards.turn ? 1 : 0,
                         layout_->cards.trip ? 1 : 0, layout_->cards.bc ? 1 : 0);
            }
        } else if (cmd == "bc") {
            BcData bc = BcStore::instance().get();
            auto p = msg.find("page");
            if (p != msg.end())
                bc.page = bc_page_parse(p->second);
            auto gi = [&](const char *k, int *dst) {
                auto it_v = msg.find(k);
                if (it_v != msg.end())
                    *dst = (int)std::strtol(it_v->second.c_str(), nullptr, 10);
            };
            gi("trip_km_x10", &bc.trip_km_x10);
            gi("drive_min", &bc.drive_min);
            gi("fuel_x10", &bc.fuel_x10);
            gi("elec_x10", &bc.elec_x10);
            gi("range_km", &bc.range_km);
            gi("ev_range_km", &bc.ev_range_km);
            gi("pos_s", &bc.pos_s);
            gi("dur_s", &bc.dur_s);
            auto pl = msg.find("playing");
            if (pl != msg.end())
                bc.playing = (pl->second == "1" || pl->second == "true");
            auto ti = msg.find("title");
            if (ti != msg.end())
                bc.title = ti->second;
            auto ar = msg.find("artist");
            if (ar != msg.end())
                bc.artist = ar->second;
            for (int idx = 0; idx < 4; idx++) {
                char k[24];
                std::snprintf(k, sizeof k, "tpms_p%d", idx);
                gi(k, &bc.press_kpa[idx]);
                std::snprintf(k, sizeof k, "tpms_target%d", idx);
                gi(k, &bc.target_kpa[idx]);
                std::snprintf(k, sizeof k, "tpms_t%d", idx);
                gi(k, &bc.temp_c[idx]);
                std::snprintf(k, sizeof k, "tpms_w%d", idx);
                auto wv = msg.find(k);
                if (wv != msg.end())
                    bc.warn[idx] = (wv->second == "1" || wv->second == "true");
            }
            BcStore::instance().set(bc);
        } else if (cmd == "turn_card") {
            auto m = msg.find("mode");
            if (m != msg.end() && (m->second == "phone" || m->second == "self")) {
                const bool want_phone = (m->second == "phone");
                *phone_turn_card_ = want_phone;
                feeds_->set_phone_cards(want_phone);
                if (!phone_card_path_.empty()) {
                    std::string err;
                    write_request(phone_card_path_, want_phone ? "phone\n" : "self\n", &err);
                }
                log_info("turn_card: %s", want_phone ? "phone (CarPlay)" : "self");
            } else {
                log_warn("turn_card: mode must be phone or self");
            }
        } else {
            log_warn("control: unknown or malformed command %s", cmd.c_str());
        }
    }
    void on_owner_connected() override
    {
        log_seq_ = 0;
        last_.clear();
    }
    /* The map does not depend on the app: it stays while CarPlay is on the
     * CID and the app's page is hidden. */
    void on_owner_gone() override {}

    void report(const std::string &status)
    {
        if (control_->owner_fd() < 0)
            return;
        if (status != last_) {
            last_ = status;
            control_->send(status);
        }
        std::vector<std::string> lines;
        log_lines_since(&log_seq_, &lines);
        for (const std::string &l : lines)
            control_->send("{\"ev\":\"log\",\"line\":" + json_escape(l) + "}");
    }

private:
    MapFeeds *feeds_;
    GuideSetting *guide_;
    /* Where the cards sit: the running layout, shared with the layout file's
     * watcher in serve(), so a command and the file never disagree. */
    PodLayout *layout_;
    bool *phone_turn_card_;
    std::string phone_card_path_;
    TurnViewYield *turnview_;
    std::string overspeed_path_;
    MapTransition *transition_;
    FullscreenRetry *retry_;
    Control *control_ = nullptr;
    uint64_t log_seq_ = 0;
    std::string last_;
};

/* A whole file into *out. False when it cannot be opened or read: the
 * caller keeps what it had. */
static bool read_whole_file(const std::string &path, std::string *out)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buf[4096];
    size_t n;
    out->clear();
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out->append(buf, n);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}

/* Settings are replaced atomically and can change twice in the same second. */
class SettingsFile {
public:
    bool changed(const std::string &path, bool detect_removal = false)
    {
        if (path.empty())
            return false;
        struct stat next;
        if (stat(path.c_str(), &next) != 0) {
            if (detect_removal && errno == ENOENT && stamp_.st_ino != 0) {
                stamp_ = {};
                return true;
            }
            return false;
        }
        if (next.st_ino == stamp_.st_ino && next.st_mtime == stamp_.st_mtime &&
            next.st_mtim.tv_nsec == stamp_.st_mtim.tv_nsec)
            return false;
        stamp_ = next;
        return true;
    }
private:
    struct stat stamp_{};
};

static void apply_driver_display(const std::string &path, GuideSetting *guide, bool *overspeed, bool *limit_shade)
{
    Config saved;
    saved.define("language_mode", "");
    saved.define("overspeed_glow", "");
    saved.define("hide_guidance", "");
    saved.define("speed_limit_shade", "");
    std::string err;
    if (!saved.load(path, &err)) {
        log_warn("driver display settings: %s", err.c_str());
        return;
    }
    fullmap_apply_language_mode(saved.str("language_mode"));
    const auto &glow = saved.str("overspeed_glow");
    if (glow == "0" || glow == "1")
        *overspeed = glow == "1";
    const auto &hide = saved.str("hide_guidance");
    if (hide == "0" || hide == "1")
        guide->apply(hide == "1");
    const auto &shade = saved.str("speed_limit_shade");
    if (shade == "0" || shade == "1")
        *limit_shade = shade == "1";
}

static void read_panel_renderer(const std::string &path, Id7PanelRenderer *renderer)
{
    *renderer = Id7PanelRenderer::Default;
    Config saved;
    saved.define("id7_panel_renderer", "default");
    std::string err;
    if (!saved.load(path, &err)) {
        if (access(path.c_str(), F_OK) == 0 || errno != ENOENT)
            log_warn("ID7 panel renderer settings: %s", err.c_str());
        return;
    }
    const auto &name = saved.str("id7_panel_renderer");
    if (name == "compatibility")
        *renderer = Id7PanelRenderer::Compatibility;
    else if (name == "auramap")
        *renderer = Id7PanelRenderer::AuraMap;
    else if (name != "default")
        log_warn("ID7 panel renderer settings: invalid id7_panel_renderer");
}

int serve(Config cfg)
{
    if (cfg.has("log_file"))
        log_to_file(cfg.str("log_file"), log_file_cap(cfg.num("log_file_kb")), "fullmap-map", WOC_VERSION);
    const Config defaults = cfg;
    SettingsFile map_file, display_file, layout_file, panel_renderer_file;
    map_file.changed(cfg.str("map_state_file"));
    load_map_state(&cfg, cfg.str("map_state_file"));

    FullViewEngine fullview;
    bool fullview_profile_loaded = false;
    {
        std::string err;
        /* No profile means the stock map, and that has to beat the mode
         * map.state.conf remembers from the app: load_map_state above runs
         * first, so a remembered panel-safe otherwise re-enabled the engine
         * on the built-in defaults -- a plain rectangle -- after the profile
         * was removed or failed to read. "none" is the explicit stock switch
         * fullview-profile.sh remove writes; clearing the key cannot express
         * it any more, because the shipped default (ID7) would take over. */
        const std::string profile_name = cfg.str("fullview_profile");
        const bool stock_only = profile_name.empty() || profile_name == "none";
        const std::string profile_path =
            stock_only ? std::string() : resolve_profile_path(cfg.str("fullview_dir"), profile_name);
        const bool loaded = fullview.load_profile(profile_path, &err);
        fullview_profile_loaded = loaded && !stock_only;
        if (!loaded) {
            /* A bad profile must not take the map down with it: the engine
             * stays off and the stock map shows. */
            log_error("fullview: %s", err.c_str());
        }
        const std::string mode = cfg.str("fullview_mode");
        if (!fullview.set_mode(fullview_profile_loaded || mode == "classic" ? mode : "off", &err)) {
            log_warn("fullview disabled: %s", err.c_str());
        } else {
            long v = 0;
            if (!whole_number(cfg.str("fullview_scale_pct"), 50, 300, &v)) {
                log_warn("fullview_scale_pct %s: using 100", cfg.str("fullview_scale_pct").c_str());
            } else {
                fullview.set_scale_pct((unsigned)v, &err);
            }
            if (!whole_number(cfg.str("fullview_panel_scale_pct"), 100, 160, &v) ||
                !fullview.set_panel_scale_pct((unsigned)v, &err))
                log_warn("fullview_panel_scale_pct %s: using 100", cfg.str("fullview_panel_scale_pct").c_str());
            const long x = whole_number(cfg.str("fullview_offset_x"), -1000, 1000, &v) ? v : 0;
            const long y = whole_number(cfg.str("fullview_offset_y"), -1000, 1000, &v) ? v : 0;
            if (!fullview.set_offset((int)x, (int)y, &err))
                log_warn("fullview: %s", err.c_str());
            /* keep_aspect and transparent before this line came from the
             * global keys unconditionally, with defaults of 1: the profile's
             * own keep_aspect was read and then immediately overwritten, so a
             * car whose profile says keep_aspect = 0 still drew the map at the
             * phone's 1088:480, 87 px narrower each side, and the panel's
             * geometry looked wrong on the cluster. The profile decides; the
             * global key only when it is actually set. */
            if (!cfg.str("fullview_keep_aspect").empty())
                fullview.set_keep_aspect(cfg.num("fullview_keep_aspect") == 1);
            if (!cfg.str("fullview_transparent").empty())
                fullview.set_transparent(cfg.num("fullview_transparent") == 1);
        }
        if (fullview.enabled())
            log_info("fullview: %s", fullview.status_text().c_str());
    }

    VideoConfig vc;
    vc.fifo_path = cfg.str("fifo_path");
    vc.carplay_group = cfg.str("carplay_group");
    vc.udp_port = (uint16_t)cfg.num("udp_port");
    vc.avb_stream = cfg.str("avb_stream");
    vc.drm_device = cfg.str("drm_device");
    if (!cfg.size("tex_size", &vc.tex_width, &vc.tex_height)) {
        log_error("tex_size must be WxH");
        return 1;
    }
    if (const char *e = texture_size_error(vc.tex_width, vc.tex_height)) {
        log_error("tex_size %ux%u: %s", vc.tex_width, vc.tex_height, e);
        return 1;
    }
    if (const char *why = parse_source_crop(cfg.str("src_crop"), &vc.src_crop))
        log_warn("src_crop = %s is ignored: %s; the whole picture is the map", cfg.str("src_crop").c_str(), why);
    if (!vc.src_crop.enabled() && fullview.enabled() && fullview.profile().crop.enabled())
        vc.src_crop = fullview.profile().crop;
    /* centre mode's slice, matching the frame to the map canvas's shape */
    if (!vc.src_crop.enabled() && fullview.enabled()) {
        SourceCrop auto_c;
        if (fullview.auto_crop(vc.tex_width, vc.tex_height, &auto_c))
            vc.src_crop = auto_c;
    }
    /* crop_output: the profile means its crop to BE the map picture, so the
     * decoder converts those rows at their own size instead of stretching
     * them back over tex_size, and the atlas, the upload and the layer carry
     * the visible band alone. Only the profile's own rect can say that -- a
     * src_crop set in this conf (which then wins over the profile, above) or
     * centre mode's auto slice keep the shipped slice-and-stretch. */
    if (fullview.enabled() && fullview.profile().crop_output) {
        const SourceCrop &pc = fullview.profile().crop;
        if (vc.src_crop.enabled() && vc.src_crop.seq_w == pc.seq_w && vc.src_crop.seq_h == pc.seq_h &&
            vc.src_crop.x == pc.x && vc.src_crop.y == pc.y && vc.src_crop.w == pc.w && vc.src_crop.h == pc.h)
            vc.crop_is_picture = vc.src_crop.applies(vc.tex_width, vc.tex_height);
        if (!vc.crop_is_picture) {
            /* Name the crop that won, and where it came from: this warning is
             * what 2.0.70 met on the car -- a leftover src_crop in this conf
             * beats the profile's (see fullmap-map.conf), and without its
             * numbers in the message the band looked "off" with nothing to
             * point at. */
            char in_use[64];
            if (vc.src_crop.enabled())
                snprintf(in_use, sizeof in_use, "%ux%u:%u,%u,%ux%u", vc.src_crop.seq_w, vc.src_crop.seq_h,
                         vc.src_crop.x, vc.src_crop.y, vc.src_crop.w, vc.src_crop.h);
            else
                snprintf(in_use, sizeof in_use, "none");
            log_warn("fullview: crop_output is set but the crop in use is %s, not the profile's %ux%u:%u,%u,%ux%u; "
                     "the map stays the whole %ux%u frame", in_use, pc.seq_w, pc.seq_h, pc.x, pc.y, pc.w, pc.h,
                     vc.tex_width, vc.tex_height);
        }
    }
    for (const char *key : kIgnoredKeys)
        if (cfg.has(key))
            log_warn("%s = %s is ignored: the upload budget is the cluster renderer's "
                     "(upload_kb_per_s in /var/opt/cluster-render/cluster-render.local.conf)", key, cfg.str(key).c_str());
    struct Range { const char *key; long lo, hi; } ranges[] = {
        {"dirty_threshold", 0, 64}, {"dirty_settle_ms", 0, 3600000}, {"tex_level_bits", 0, 3},
        {"target_fps", 0, 60},      {"picture_fps", 0, 60},          {"pan_blocks", 0, 1},
        {"map_updates", 0, 1},
        {"stall_ms", 1000, 600000},
        {"cluster", 0, 1},          {"hud", 0, 1},                   {"hud_fps", 1, 30},
        {"hud_width_pct", 0, 100},  {"hud_offset_x", -800, 800},     {"hud_offset_y", -800, 800},
        {"hud_scale_down", 0, 1},   {"hud_round_corners", 0, 1},     {"hud_black_background", 0, 1},
        {"hud_keep_shown", 0, 1},   {"hud_test", 0, 1},
        {"freeze_ms", 0, 600000},   {"freeze_min_fps", 1, 60},       {"alt_screen_port", 0, 65535},
        {"idle_ms", 1000, 600000},  {"blank_ms", 1000, 600000},
        {"alt_screen_uid", 0, 4294967294L}, {"gpu_copy", 0, 1},   {"always_packed", 0, 1}};
    for (const Range &r : ranges)
        if (cfg.num(r.key) < r.lo || cfg.num(r.key) > r.hi) {
            log_error("%s must be from %ld to %ld", r.key, r.lo, r.hi);
            return 1;
        }
    vc.tex_level_bits = (uint32_t)cfg.num("tex_level_bits");
    vc.gpu_copy = cfg.num("gpu_copy") == 1;
    vc.stall_ms = (int)cfg.num("stall_ms");
    vc.picture_fps = (unsigned)cfg.num("picture_fps");
    if (vc.picture_fps) {
        /* At least as many pictures as the cluster, the HUD (the app turns it
         * on at run time) and the freeze watch take. */
        const struct { const char *key; unsigned fps; } floors[] = {
            {"target_fps", (unsigned)cfg.num("target_fps")},
            {"hud_fps", (unsigned)cfg.num("hud_fps")},
            {"freeze_min_fps", cfg.num("freeze_ms") ? (unsigned)cfg.num("freeze_min_fps") : 0u}};
        for (const auto &f : floors)
            if (vc.picture_fps < f.fps) {
                log_warn("picture_fps %u is below %s %u: %u instead", vc.picture_fps, f.key, f.fps, f.fps);
                vc.picture_fps = f.fps;
            }
        log_info("waze: pictures at most %u a second (picture_fps); the frames between are decoded without one", vc.picture_fps);
    }
    vc.freeze.ms = (unsigned)cfg.num("freeze_ms");
    vc.freeze.min_fps = (unsigned)cfg.num("freeze_min_fps");
    vc.freeze.blank_ms = (unsigned)cfg.num("blank_ms");

    FeedConfig fc;
    fc.socket = cfg.str("render_socket");
    fc.target = cfg.str("target");
    fc.fullview = fullview;
    if (const char *why = parse_map_rect(cfg.str("map_rect"), &fc.rect))
        log_warn("map_rect = %s is ignored: %s; the map area instead", cfg.str("map_rect").c_str(), why);
    fc.hud_width_pct = (unsigned)cfg.num("hud_width_pct");
    if (fc.hud_width_pct && fc.hud_width_pct < 20) {
        log_warn("hud_width_pct %u: 0 or 20-100; the default box instead", fc.hud_width_pct);
        fc.hud_width_pct = 0;
    }
    fc.hud_offset_x = (int)cfg.num("hud_offset_x");
    fc.hud_offset_y = (int)cfg.num("hud_offset_y");
    fc.hud_keep_shown = cfg.num("hud_keep_shown") != 0;
    fc.scale_down = cfg.num("hud_scale_down") != 0;
    fc.hud_round_corners = cfg.num("hud_round_corners") != 0;
    fc.hud_black_background = cfg.num("hud_black_background") != 0;
    fc.scaled_level_bits = vc.tex_level_bits;
    /* The atlas is the decode output: the whole advertised frame, or -- when
     * the profile's crop is the picture -- those rows alone. Every source
     * rect the feed derives (the quad, a pod's cover window, a road band's
     * rows) is read off this size, and the layer is made at it. */
    fc.video.w = vc.output_width();
    fc.video.h = vc.output_height();
    if (vc.crop_is_picture)
        log_info("waze: the map picture is the crop %ux%u at %u,%u of the %ux%u frame: %u of %u rows go up",
                 vc.src_crop.w, vc.src_crop.h, vc.src_crop.x, vc.src_crop.y, vc.tex_width, vc.tex_height,
                 vc.src_crop.h, vc.tex_height);
    fc.video.fps = (unsigned)cfg.num("target_fps");
    fc.video.level_bits = 0;   /* rounded in the decoder's packing (video_producer.h) */
    fc.video.dirty_threshold = (unsigned)cfg.num("dirty_threshold");
    fc.video.settle_ms = (unsigned)cfg.num("dirty_settle_ms");
    fc.video.pan_blocks = cfg.num("pan_blocks") == 1 && vc.output_height() % 4 == 0;
    fc.video.map_updates = cfg.num("map_updates") == 1;
    /* Opt-in, and only where the renderer takes it and the size fits its
     * grid: MapFeed::make_layer decides, per layer, and logs why not. */
    fc.always_packed = cfg.num("always_packed") == 1;
    if (fc.always_packed)
        log_info("always_packed: every update of the cluster map as packed 4x4 blocks");
    /* The layer's visibility follows the stream (set_stream); the renderer's
     * stall takes it down if the stream's connection outlives its frames. */
    fc.video.stall_ms = (unsigned)cfg.num("idle_ms");

    sigset_t sigs;
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &sigs, nullptr);
    int sig_fd = signalfd(-1, &sigs, SFD_CLOEXEC);
    if (sig_fd < 0) { log_error("signalfd: %s", strerror(errno)); return 1; }

    fullmap_load_language();
    GuideSetting guide(cfg.str("hide_bmw_guidance"), cfg.str("state_file"));
    const std::string overspeed_path = "/var/opt/fullmap-map/state/overspeed-alert";
    std::string overspeed_saved;
    fc.overspeed_alert = read_whole_file(overspeed_path, &overspeed_saved) && overspeed_saved == "1\n";
    if (display_file.changed(cfg.str("driver_display_file"))) {
        bool limit_shade = fc.fullview.settings().speed_limit_shade;
        apply_driver_display(cfg.str("driver_display_file"), &guide, &fc.overspeed_alert, &limit_shade);
        fc.fullview.set_speed_limit_shade(limit_shade);
    }
    const bool id7_supported = fc.fullview.profile().car_code == "ID7" && fc.fullview.profile().shape.arch == 400;
    const auto &panel_renderer_path = cfg.str("panel_renderer_file");
    Id7PanelRenderer id7_requested = Id7PanelRenderer::Default;
    if (id7_supported && panel_renderer_file.changed(panel_renderer_path, true))
        read_panel_renderer(panel_renderer_path, &id7_requested);
    fc.id7_panel_renderer = id7_requested;
    if (id7_supported) {
        std::string text, layout_error;
        PodLayout saved_layout;
        if (read_whole_file(cfg.str("layout_file"), &text) && apply_pod_layout_text(text, &saved_layout, &layout_error))
            fc.aura_shifted_edge = saved_layout.aura_shifted_edge;
    }
    fc.guide_hold = guide.hide();

    /* Lives at function scope: its address is stored in vc.res_compat /
     * fc.res_compat and dereferenced by the producer and feed for the whole
     * run, so it must outlive them (not a block-local). */
    woc::ResolutionCompat res_compat;
    {
        std::string old_ios_compat = cfg.str("old_ios_compat");
        if (old_ios_compat != "auto" && old_ios_compat != "off") {
            log_error("old_ios_compat '%s': must be auto or off", old_ios_compat.c_str());
            return 1;
        }
        res_compat.set_declared(vc.tex_width, vc.tex_height);
        vc.res_compat = &res_compat;
        fc.res_compat = &res_compat;
        fc.old_ios_compat = old_ios_compat;
    }

    std::string err;
    VideoProducer producer(vc);
    TurnViewYield turnview(cfg.num("cluster") == 1);
    turnview.poll(now_ms());
    const std::string panel_state = cfg.str("state_file").empty()
        ? "/var/opt/fullmap-map/state/fullmap-map.state.conf" : cfg.str("state_file");
    const std::string panel_lock = panel_state + ".panel_lock";
    PanelRendererHistory panel_history(id7_supported ? panel_state + ".panel-results" : std::string(),
                                       id7_supported ? panel_history_version() : std::string(), fc.id7_panel_renderer);
    std::string boot_id;
    std::ifstream("/proc/sys/kernel/random/boot_id") >> boot_id;
    FullscreenRetry retry(panel_lock, boot_id, cfg.num("cluster") == 1 && fc.fullview.target_name() == "panel");
    if (retry.locked())
        log_warn("fullscreen guard: using saved lock after loss of the Dcsm2 link");
    MapFeeds feed(fc, turnview.cluster_enabled(), cfg.num("hud") == 1, (unsigned)cfg.num("hud_fps"),
                  retry.locked() ? PanelAccess::Locked : PanelAccess::Waiting);
    if (cfg.num("hud_test") == 1)
        feed.set_hud_test(true);
    /* The cards' places, as the profile has them: the layout file and the
     * app's commands move them from here. */
    PodLayout layout = fc.fullview.profile().layout;
    feed.set_pod_shift(layout.shift(false), layout.shift(true));
    feed.set_pod_switch(layout.cards);
    feed.set_turn_card_size(layout.turn_card_size_pct);
    feed.set_hud_zoom(layout.hud_zoom_pct);
    const std::string phone_card_path = cfg.str("state_file").empty() ? std::string() : cfg.str("state_file") + ".phone_card";
    bool phone_turn_card = true;
    {
        std::string saved;
        if (!phone_card_path.empty() && read_whole_file(phone_card_path, &saved) && saved.find("self") != std::string::npos)
            phone_turn_card = false;
    }
    feed.set_phone_cards(phone_turn_card);
    Layouts layouts(vc.output_width(), vc.output_height(), cfg.str("carplay_group"));
    MapTransition transition(WOC_VERSION, boot_id);
    Server server(&feed, &guide, &layout, &phone_turn_card, phone_card_path, &turnview, overspeed_path, &transition, &retry);
    Control control(&server);
    server.set_control(&control);
    if (!control.listen(cfg.str("socket_path"), (unsigned)std::strtoul(cfg.str("socket_mode").c_str(), nullptr, 8),
                        cfg.str("socket_group"), &err)) {
        log_error("%s", err.c_str());
        return 1;
    }

    std::vector<uint8_t> frame;
    StatusLog status_log;
    const std::string no_renderer_report;
    int64_t last_status_write = 0;
    uint32_t errs_logged = 0;
    int64_t errs_logged_ms = -60000;
    const AltScreen alt((uint16_t)cfg.num("alt_screen_port"), (uint32_t)cfg.num("alt_screen_uid"));
    StreamLiveness liveness(vc.stall_ms);
    KeyframeAsk keyframe_ask;
    uint64_t keyframe_seq = 0;
    bool keyframe_said = false;
    if (!make_request_folder(kKeyframeRequest, &err))
        log_warn("waze: keyframe requests: %s", err.c_str());
    std::string last_detail;
    AltScreen::State alt_state = AltScreen::Unknown;
    int64_t alt_read_ms = 0;
    int64_t speed_read_ms = 0;
    int64_t slow_read_ms = 0;   /* limit / guidance / rim: once a second */
    int64_t settings_read_ms = 0;
    time_t bc_mtime = 0;
    long bc_mtime_ns = -1;
    ino_t bc_ino = 0;
    for (;;) {
        std::vector<pollfd> p = {{sig_fd, POLLIN, 0}, {control.listen_fd(), POLLIN, 0}, {control.owner_fd(), POLLIN, 0},
                                 {producer.ready_fd(), POLLIN, 0}};
        const size_t layout_idx = p.size();
        if (layouts.fd() >= 0)
            p.push_back({layouts.fd(), POLLIN, 0});
        feed.poll_fds(&p);   /* one per target's renderer connection */
        /* A decoded frame wakes it (the producer's ready fd), and so does the
         * renderer's socket, and the HUD's next frame when one is due; four
         * times a second otherwise, so the client retries its connection, a
         * source that is down is retried and the status files stay current. */
        const int64_t hud_wake = feed.wake_in_ms(now_ms());
        int n = poll(p.data(), p.size(), hud_wake >= 0 && hud_wake < 250 ? (int)hud_wake : 250);
        if (n < 0 && errno != EINTR)
            break;
        if (p[0].revents & POLLIN)
            break;
        if (control.owner_fd() >= 0 && (p[2].revents & (POLLIN | POLLHUP | POLLERR)))
            control.on_owner_readable();
        if (p[1].revents & POLLIN)
            control.on_listen_readable();
        if (layouts.fd() >= 0 && (p[layout_idx].revents & POLLIN))
            layouts.read_notices();
        const int64_t now = now_ms();
        const bool was_turnview_paused = turnview.paused();
        const bool was_cluster_enabled = turnview.cluster_enabled();
        turnview.poll(now);
        if (turnview.cluster_enabled() != was_cluster_enabled)
            feed.set_cluster(turnview.cluster_enabled());
        if (was_turnview_paused != turnview.paused())
            log_info("Turn View: cluster presentation %s; HUD and user choice preserved",
                     turnview.paused() ? "yielded" : "restored");
        const bool phone_layout = layouts.offers_phone();
        const bool active_phone_card = phone_layout && phone_turn_card;
        feed.set_phone_cards(active_phone_card);
        layouts.tick(now, active_phone_card ? kPhoneLayout : kMapLayout, &producer);
        /* The standalone reader supplies the speed even when the app's
         * page and control socket are closed. The app is a fallback when
         * the standalone reader has no fresh sample. */
        if (now - speed_read_ms >= 200) {
            speed_read_ms = now;
            int kmh = -1;
            int64_t at = 0;
            if (speed_read_primary(&kmh, now, kPrimarySpeedPath, &at)) {
                SpeedStore::instance().set(kmh, at, kPrimarySpeedStaleMs);
            } else if (speed_read_shared(&kmh, nullptr, &at)) {
                const int64_t sample_at = monotonic_ms_of(at);
                if (sample_at <= now_ms())
                    SpeedStore::instance().set(kmh, sample_at);
            }
            struct stat bc_st;
            if (stat(kBcSharedPath, &bc_st) == 0 &&
                (bc_st.st_mtime != bc_mtime || bc_st.st_mtim.tv_nsec != bc_mtime_ns || bc_st.st_ino != bc_ino)) {
                bc_mtime = bc_st.st_mtime;
                bc_mtime_ns = bc_st.st_mtim.tv_nsec;
                bc_ino = bc_st.st_ino;
                BcData bc;
                if (bc_read_shared(&bc))
                    BcStore::instance().set(bc);
            }
        }
        /* Limit, route data and the rim update change slowly and cost more
         * to parse; once a second is plenty. */
        if (now - slow_read_ms >= 1000) {
            slow_read_ms = now;
            /* Whoever knows the road's limit writes it to /dev/shm (the app,
             * a script, a road-data feed). It is a setting, so it stays put
             * until it is rewritten or removed, and 0 means unknown again. */
            int lim = 0;
            if (limit_read_shared(&lim))
                SpeedStore::instance().set_limit(lim);
            GuidanceData gd;
            if (guidance_read_shared(&gd)) {
                GuidanceStore::instance().set(gd, now);
                /* A provider that publishes the road's limit makes the
                 * overspeed rim work with nothing set by hand. The limit is
                 * kept even when the reading goes stale (a sign does not
                 * expire), and dropped when the route ends: a limit left over
                 * from the last route would flash at motorway speed. */
                if (gd.limit_kmh > 0)
                    SpeedStore::instance().set_feed_limit(gd.limit_kmh);
                else if (!gd.nav_active)
                    SpeedStore::instance().set_feed_limit(0);
            }
            BcData bc;
            if (bc_read_shared(&bc))
                BcStore::instance().set(bc);
            /* The rim's strength/rate were frozen at layer creation. Refresh
             * them from the live speed/limit without rebuilding the layer. */
            if (MapFeed *m = feed.cluster())
                m->refresh_alert(now);
        }
        /* Where the cards sit. The file is looked at once a second and read
         * when it changed; a bad line keeps the last good places rather than
         * leaving the cards nowhere. A card moved costs one frame, not a
         * restart, which is the whole point of the file. */
        if (now - settings_read_ms >= 1000) {
            settings_read_ms = now;
            const auto &map_path = cfg.str("map_state_file");
            if (map_file.changed(map_path)) {
                Config saved = defaults;
                load_map_state(&saved, map_path);
                server.apply_map_settings(saved, fullview_profile_loaded);
            }
            const auto &display_path = cfg.str("driver_display_file");
            if (display_file.changed(display_path)) {
                bool overspeed = feed.overspeed_alert();
                bool limit_shade = feed.fullview().settings().speed_limit_shade;
                const bool hide = guide.hide();
                apply_driver_display(display_path, &guide, &overspeed, &limit_shade);
                feed.set_speed_limit_shade(limit_shade);
                if (overspeed != feed.overspeed_alert())
                    feed.set_overspeed_alert(overspeed);
                if (hide != guide.hide())
                    feed.set_guide_hold(guide.hide());
            }
            // The saved renderer is reported now, but only a new process uses it.
            if (id7_supported && panel_renderer_file.changed(panel_renderer_path, true))
                read_panel_renderer(panel_renderer_path, &id7_requested);
            const std::string &lpath = cfg.str("layout_file");
            if (layout_file.changed(lpath)) {
                std::string text, lerr;
                if (!read_whole_file(lpath, &text)) {
                    log_warn("layout: %s cannot be read; kept the last good places", lpath.c_str());
                } else {
                    PodLayout next = layout;
                    next.turn_card_size_pct = 100;
                    next.hud_zoom_pct = 100;
                    next.aura_shifted_edge = false;
                    if (apply_pod_layout_text(text, &next, &lerr)) {
                        layout = next;
                        const PodShift s = layout.shift(false);
                        const PodShift ms = layout.shift(true);
                        feed.set_pod_shift(s, ms);
                        feed.set_pod_switch(layout.cards);
                        feed.set_turn_card_size(layout.turn_card_size_pct);
                        feed.set_hud_zoom(layout.hud_zoom_pct);
                        log_info("layout: %s: preset %s, cards at speed %+d,%+d turn %+d,%+d trip %+d,%+d; "
                                 "on %d%d%d",
                                 lpath.c_str(), layout.preset.c_str(), s.speed_dx, s.speed_dy, s.turn_dx,
                                 s.turn_dy, s.trip_dx, s.trip_dy, layout.cards.speed ? 1 : 0,
                                 layout.cards.turn ? 1 : 0, layout.cards.trip ? 1 : 0);
                    } else {
                        log_warn("layout: %s: %s; kept the last good places", lpath.c_str(), lerr.c_str());
                    }
                }
            }
        }
        uint64_t id = 0;
        bool same = false;
        uint32_t frame_w = 0, frame_h = 0;
        if (producer.take(&frame, &id, &same, &frame_w, &frame_h)) {
            if (same) {
                feed.repeat(id, now);
            } else {
                if (frame_w && frame_h)
                    feed.set_frame_size(frame_w, frame_h);
                feed.offer(&frame, id, now);
            }
        }
        if (now - alt_read_ms >= 1000) {
            const AltScreen::State s = cfg.num("alt_screen_port") ? alt.read() : AltScreen::Unknown;
            if (s != alt_state)
                log_info("CarPlay's alternate-screen connection: %s",
                         s == AltScreen::Connected ? "connected" : s == AltScreen::Absent ? "absent" : "not readable");
            alt_state = s;
            alt_read_ms = now;
        }
        const bool live = liveness.live(alt_state, producer.last_frame_ms(), now);
        const bool panel_selected = turnview.cluster_requested() && feed.fullview().target_name() == "panel";
        const auto link = turnview.dcsm2_link();
        const bool renderer_recovering = turnview.renderer_recovering();
        const auto observed_panel_layer = [&] {
            return id7_supported && live && turnview.cluster_enabled() && feed.cluster()
                ? feed.cluster()->id7_panel_layer() : 0;
        };
        const uint32_t lost_panel_layer = link == Dcsm2Link::Lost || link == Dcsm2Link::Starting
            ? observed_panel_layer() : 0;
        bool guard_released_panel = false;
        if (retry.locked()) {
            const auto map = feed.cluster() ? feed.cluster()->presentation() : MapPresentation{};
            const bool renderer_held = renderer_recovering || !turnview.renderer_quarantine().empty() ||
                !feed.renderer_quarantine().empty();
            const auto result = retry.observe(now, link, panel_selected && turnview.cluster_enabled(), live, map,
                                              renderer_held);
            if (result == FullscreenRetry::Action::Start) {
                feed.allow_panel_retry();
                log_info("fullscreen guard: starting the scheduled retry");
            } else if (result == FullscreenRetry::Action::Relock) {
                feed.lock_panel();
                guard_released_panel = true;
                log_warn("fullscreen guard: retry ended before confirmation; fullscreen locked");
            } else if (result == FullscreenRetry::Action::Confirm) {
                log_info("fullscreen guard: retry confirmed after stable fullscreen presentation");
            }
        }
        if (!retry.trying() && feed.update_panel_access(link, live)) {
            guard_released_panel = true;
            log_warn("fullscreen guard: Dcsm2 link reset with a live panel; released FULLMAP display layers");
            std::string why;
            if (!retry.record_lock(&why))
                log_warn("fullscreen guard: could not save the lock: %s", why.c_str());
        }
        if (guard_released_panel && lost_panel_layer)
            panel_history.guarded_link_loss(now, lost_panel_layer);
        producer.set_live(live, now);
        producer.set_pictures(feed.wants_frames());
        const Picture picture = producer.picture(now);
        const bool frozen = producer.frozen(now);
        feed.set_stream(live, frozen, picture);
        feed.poll(now);
        producer.retry_sources(now);
        FeedStatus fs = feed.status(producer.decode_status(), producer.stream_reason());
        fs.cluster = turnview.cluster_requested();
        fs.presentation.renderer_quarantine = feed.renderer_quarantine();
        if (fs.presentation.renderer_quarantine.empty())
            fs.presentation.renderer_quarantine = turnview.renderer_quarantine();
        if (id7_supported) {
            const uint32_t eligible_layer = !renderer_recovering && fs.presentation.renderer_quarantine.empty() &&
                picture == Picture::Shown && !frozen ? observed_panel_layer() : 0;
            panel_history.observe(now, eligible_layer, fs.presentation, link, producer.last_frame_ms());
        }
        const char *cluster_phase = "";
        if (fs.cluster && !fs.presentation.renderer_quarantine.empty()) {
            cluster_phase = "renderer-quarantined";
            fs.state = "quarantined";
            fs.reason = fs.presentation.renderer_quarantine;
        } else if (turnview.paused() && fs.cluster) {
            cluster_phase = "turn-view";
            fs.state = "idle";
            fs.reason = fullmap_text("Turn View на приборке — FULLMAP приостановлен", "Turn View on cluster; FULLMAP paused");
        } else if (fs.cluster && renderer_recovering && fs.state != "showing" &&
                   (retry.waiting() || retry.trying() || !fs.presentation.connected)) {
            cluster_phase = "renderer-recovering";
            fs.state = "starting";
            fs.reason = "waiting for the cluster renderer's recovery";
        } else if (feed.panel_access() == PanelAccess::Locked) {
            cluster_phase = "fullscreen-locked";
            fs.state = "idle";
            fs.reason = "fullscreen protection is active";
        } else if (feed.panel_access() == PanelAccess::Waiting) {
            cluster_phase = "cluster-starting";
            fs.state = "idle";
            fs.reason = "waiting for Dcsm2";
        } else if (fs.cluster && fs.waiting_for_display) {
            cluster_phase = "awaiting-display";
        } else if (fs.state == "idle" && live && picture != Picture::Shown) {
            cluster_phase = "awaiting-frame";
        }
        if (fs.hud && !fs.presentation.renderer_quarantine.empty()) {
            fs.hud_state = "quarantined";
            fs.hud_waiting_for_display = false;
        }
        const std::string status = status_line(fs, phone_layout, phone_turn_card, turnview.paused(),
                                               feed.overspeed_alert(), retry, retry.can_arm(panel_selected),
                                               cluster_phase, link, live, renderer_recovering,
                                               id7_supported, fc.id7_panel_renderer, id7_requested, panel_history,
                                               fc.aura_shifted_edge);
        /* The frame rate changes the status every second; the log keeps
         * to its state, reason and target, so the app's last lines are not
         * all status. */
        if (status_log.due(fs, now))
            log_info("status %s", status.c_str());
        if (transition.active()) {
            transition.observe(fs.presentation, fs.state, now_ms());
        }
        server.report(status);
        if (now - last_status_write > 1000) {
            if (transition.active())
                transition.observe_renderer(feed.cluster() ? feed.cluster()->report() : no_renderer_report, now_ms());
            FrameTally::Minute m;
            StreamHealth::Minute sm;
            Backlog::Minute bm;
            FrameTiming::Minute tm;
            uint64_t overflows = 0;
            if (producer.minute(now, &m, &sm, &bm, &tm, &overflows)) {
                const unsigned paced = (unsigned)producer.take_paced();
                char paced_text[48] = "";
                if (vc.picture_fps)
                    std::snprintf(paced_text, sizeof paced_text, ", %u without one for picture_fps", paced);
                log_info("waze: %u frames decoded in the last minute, %u without a picture to catch up%s, %u changed, "
                         "%u corrupted; the last picture is %s; %u losses (%u packets), %llu dropped by the receive "
                         "queue; packets waited %.1f ms on average, %lld ms at most",
                         m.frames + bm.skipped + paced, bm.skipped, paced_text, m.changed, sm.corrupted,
                         m.blank ? "blank" : "not blank",
                         sm.losses, sm.lost, (unsigned long long)overflows, bm.wait_us.mean() / 1000.0,
                         (long long)(bm.wait_us.max / 1000));
                log_info("waze: %s", FrameTiming::describe(tm).c_str());
            }
            producer.track_keyframe_wait(now);
            std::string ask_line;
            const bool wants_map = feed.wants_frames() && fs.presentation.renderer_quarantine.empty();
            const KeyframeAsk::Ask ask = keyframe_ask.sample(
                now, producer.stream_lost() || producer.keyframe_stall_ms(now) >= StreamHealth::kLostMs,
                alt_state == AltScreen::Connected, producer.last_frame_ms(), &ask_line, wants_map);
            if (!ask_line.empty())
                log_info("%s", ask_line.c_str());
            if (!keyframe_ask.asks())
                keyframe_said = false;
            if (ask != KeyframeAsk::None &&
                !write_request(kKeyframeRequest, KeyframeAsk::request_text(ask, ++keyframe_seq), &err) && !keyframe_said) {
                log_warn("waze: the keyframe request could not be written: %s", err.c_str());
                keyframe_said = true;
            }
            const std::string detail = producer.stream_detail();
            if (producer.stream_lost() && detail != last_detail)
                log_warn("waze: stream lost: %s", detail.c_str());
            last_detail = detail;
            /* New decode errors, at most once a minute. */
            std::string last_err;
            const uint32_t errs = producer.decode_errors(&last_err);
            if (errs != errs_logged && now - errs_logged_ms >= 60000) {
                log_warn("waze: %u decode errors so far, the last: %s", errs, last_err.c_str());
                errs_logged = errs;
                errs_logged_ms = now;
            }
            write_sibling_file(cfg.str("fifo_path"), "status.json", status);
            /* The framing probe and the renderer's own status (targets, the
             * map layer's writes, the upload cap), for the diagnostics. */
            write_sibling_file(cfg.str("fifo_path"), "probe.txt",
                               producer.probe_report() + "stream: " + (detail.empty() ? "whole" : detail) +
                                   (keyframe_ask.asks() ? "; " + std::to_string(keyframe_ask.asks()) + " keyframe requests" : std::string()) +
                                   "\n" + feed.report());
            feed.request_report();
            last_status_write = now;
        }
    }
    log_info("stopped");
    return 0;
}

int run(const Config &cfg, const char *target)
{
    struct sigaction sa;
    std::memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", cfg.str("socket_path").c_str());
    if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        std::fprintf(stderr, "fullmap-map: %s: %s\n", addr.sun_path, strerror(errno));
        return 1;
    }
    std::string start = "{\"cmd\":\"start\",\"target\":" + json_escape(target) + "}\n";
    if (write(fd, start.data(), start.size()) != (ssize_t)start.size())
        return 1;
    char buf[1024];
    while (!g_stop) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0)
            break;
        fwrite(buf, 1, (size_t)n, stdout);
        fflush(stdout);
    }
    close(fd);
    return 0;
}

bool load_local(Config *cfg, std::string *err)
{
    std::string path = cfg->str("local_conf");
    return path.empty() || access(path.c_str(), F_OK) != 0 || cfg->load(path, err);
}

void usage()
{
    std::fprintf(stderr,
                 "usage: fullmap-map [-c FILE] [-s key=value]... [run sail|map|panel | bench-pack I420_FILE]\n");
}

/* Times pan_blocks' packing (4:2:0 to RGB and the block fit) of each
 * tex_size I420 frame in the file on 1 to 4 threads, ten rounds each. */
int bench_pack(const Config &cfg, const char *path)
{
    uint32_t w = 0, h = 0;
    if (!cfg.size("tex_size", &w, &h) || texture_size_error(w, h) || h % 4) {
        std::fprintf(stderr, "bench-pack: tex_size must be a valid map size with a height that is a multiple of 4\n");
        return 2;
    }
    FILE *f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "bench-pack: %s: %s\n", path, strerror(errno)); return 2; }
    const size_t frame = (size_t)w * h * 3 / 2;
    std::vector<uint8_t> i420(frame);
    std::vector<std::vector<uint8_t>> atlases;
    while (atlases.size() < 64 && std::fread(i420.data(), 1, frame, f) == frame) {
        std::vector<uint8_t> a((size_t)w * atlas_height(h));
        std::memcpy(a.data(), i420.data(), (size_t)w * h);
        const uint8_t *u = i420.data() + (size_t)w * h, *v = u + (size_t)w / 2 * (h / 2);
        for (uint32_t y = 0; y < h / 2; y++) {
            std::memcpy(&a[(size_t)(h + y) * w], u + (size_t)y * (w / 2), w / 2);
            std::memcpy(&a[(size_t)(h + y) * w + w / 2], v + (size_t)y * (w / 2), w / 2);
        }
        atlases.push_back(std::move(a));
    }
    std::fclose(f);
    if (atlases.empty()) { std::fprintf(stderr, "bench-pack: no whole %ux%u frame in %s\n", w, h, path); return 2; }
    std::vector<uint8_t> out(block_bytes(w, h));
    std::printf("bench-pack: %zu frames of %ux%u, %zu B packed each\n", atlases.size(), w, h, out.size());
    for (unsigned threads = 1; threads <= 4; threads++) {
        double sum = 0, worst = 0;
        int n = 0;
        for (int round = 0; round < 10; round++)
            for (const std::vector<uint8_t> &a : atlases) {
                const auto t0 = std::chrono::steady_clock::now();
                pack_blocks(a.data(), w, h, out.data(), threads);
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                sum += ms;
                worst = std::max(worst, ms);
                n++;
            }
        std::printf("bench-pack: %u thread%s: %.2f ms mean, %.2f ms max\n", threads, threads > 1 ? "s" : "",
                    sum / n, worst);
    }
    return 0;
}

}  // namespace

/* The keys beyond the shared Config's own that this tool reads. Registered
 * before any conf is loaded, so Config accepts them. */
void define_keys(Config *cfg)
{
    cfg->define("fifo_path", "/run/fullmap-map/alt.h264");
    cfg->define("carplay_group", "video");
    cfg->define("udp_port", "20557");
    cfg->define("avb_stream", "media_transport.avb_streaming.15");
    cfg->define("drm_device", "/dev/dri/renderD128");
    cfg->define("tex_size", "1632x720");
    cfg->define("carplay_res", "");  // Consumed by patchd.
    cfg->define("src_crop", "");
    cfg->define("map_rect", "");
    /* The three upload values below are the ones measured with always_packed
     * on (fullmap-map.conf carries the numbers): the threshold only ever
     * existed to save the exact write's 1721 KiB a frame, which packing makes
     * irrelevant, and a settle of 1000 gathers the writes into one batch a
     * second. Keep them in step with the .conf. */
    cfg->define("dirty_threshold", "8");
    cfg->define("dirty_settle_ms", "300");
    cfg->define("stall_ms", "6000");
    cfg->define("idle_ms", "60000");
    cfg->define("freeze_ms", "10000");
    cfg->define("freeze_min_fps", "3");
    cfg->define("blank_ms", "10000");
    cfg->define("alt_screen_port", "6031");
    cfg->define("alt_screen_uid", "13002");
    cfg->define("target_fps", "30");
    cfg->define("picture_fps", "30");
    cfg->define("pan_blocks", "1");
    cfg->define("always_packed", "0");
    cfg->define("map_updates", "1");
    cfg->define("tex_level_bits", "2");
    cfg->define("gpu_copy", "1");
    cfg->define("target", "map");
    cfg->define("old_ios_compat", "auto");
    cfg->define("fullview_profile", "");
    cfg->define("fullview_dir", "/var/opt/fullmap-map/vehicles");
    cfg->define("fullview_mode", "off");
    cfg->define("fullview_scale_pct", "100");
    cfg->define("fullview_panel_scale_pct", "100");
    cfg->define("fullview_offset_x", "0");
    cfg->define("fullview_offset_y", "0");
    cfg->define("fullview_keep_aspect", "");  /* empty: the profile decides, see serve() */
    cfg->define("fullview_transparent", "");  /* empty: the profile decides, see serve() */
    cfg->define("hide_bmw_guidance", "1");
    cfg->define("state_file", "/var/opt/fullmap-map/state/fullmap-map.state.conf");
    cfg->define("map_state_file", "/var/opt/fullmap-map/map.state.conf");
    cfg->define("driver_display_file", "/var/opt/fullmap-map/driver-display.conf");
    cfg->define("panel_renderer_file", "/var/opt/fullmap-map/panel-renderer.conf");
    /* Where the cards sit on this bezel: `preset = camera` and the six
     * dx,dy keys, read again within a second of a change, so a place is
     * settled on the car without a restart. Empty: the profile alone. */
    cfg->define("layout_file", "/var/opt/fullmap-map/layout.conf");
    cfg->define("cluster", "1");
    cfg->define("hud", "0");
    cfg->define("hud_fps", "10");
    cfg->define("hud_width_pct", "0");
    cfg->define("hud_offset_x", "0");
    cfg->define("hud_offset_y", "0");
    cfg->define("hud_keep_shown", "0");
    cfg->define("hud_test", "0");
    cfg->define("hud_scale_down", "1");
    cfg->define("hud_round_corners", "1");
    cfg->define("hud_black_background", "1");
    cfg->define("render_socket", "/dev/shm/cluster-render/render.sock");
    cfg->define("log_file", "/var/opt/fullmap-map/log/fullmap-map.log");
    cfg->define("log_file_kb", "512");
    for (const char *key : kIgnoredKeys)
        cfg->define(key, "");
}

int main(int argc, char **argv)
{
    cld::log_name = "fullmap-map";
    Config cfg;
    define_keys(&cfg);
    std::string err;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        bool has_arg = i + 1 < argc;
        if (!std::strcmp(argv[i], "-c") && has_arg) {
            if (!cfg.load(argv[++i], &err) || !load_local(&cfg, &err)) { std::fprintf(stderr, "fullmap-map: %s\n", err.c_str()); return 2; }
        } else if (!std::strcmp(argv[i], "-s") && has_arg) {
            if (!cfg.set_pair(argv[++i], &err)) { std::fprintf(stderr, "fullmap-map: %s\n", err.c_str()); return 2; }
        } else {
            usage();
            return 2;
        }
    }
    log_verbose = (int)cfg.num("verbose");
    signal(SIGPIPE, SIG_IGN);

    if (i == argc) {
        /* Before any source, decoder or renderer connection. */
        const std::string why = head_unit_refused();
        return why.empty() ? serve(cfg) : serve_refused(cfg, why);
    }
    if (i + 2 == argc && !std::strcmp(argv[i], "run"))
        return run(cfg, argv[i + 1]);
    if (i + 2 == argc && !std::strcmp(argv[i], "bench-pack"))
        return bench_pack(cfg, argv[i + 1]);
    usage();
    return 2;
}

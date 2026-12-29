// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
/* Host test of the map feed (map_feed.h) against the shared cluster renderer
 * (fullmap-render, the CR tree) on fake display backends, over its socket:
 * - the map is a contending content layer on the map target, covering the
 *   1088x480 slot; before a frame the app sees idle, with the first frames
 *   the slot is asked for (starting) and the map shown with the frames as
 *   they were decoded;
 * - the stock map taking the slot shows as starting with that reason; the
 *   contending map asks again, parks behind it, takes it over and is shown,
 *   the stock map parked behind it;
 * - a control start moves it to the whole panel, centred at 416,120, and an
 *   unknown target is refused;
 * - frames stopping: idle after stall_ms, the slot released;
 * - the renderer restarting: starting while it is gone, an error once it
 *   stays gone 15 s, then the map again with the next frames;
 * - a lowered shared upload cap shows on the status line, with its reason in
 *   the status, and leaves the line once it is back at the ceiling;
 * - frames offered faster than they can be written are newest-wins;
 * - the stream not live: the layer hidden, idle, the slot released and the
 *   stock map back; live again: shown with the frames; frozen: hidden, the
 *   status says so; no longer frozen: shown again;
 * - before the stream is live the layer is made hidden;
 * - the stream's pictures through the change sampler and freeze watch, as
 *   the service runs them: a stream blank from its start (the car's burst,
 *   then a pause) never asks for the slot, the stock map stays and the app
 *   is told it waits for the phone's map; the first non-blank frame, with no frame
 *   after it, takes the slot over and shows that frame; blank spells
 *   shorter than blank_ms between pictures keep the map up without asking
 *   for the slot again; a picture blank for blank_ms gives the slot back to
 *   the stock map, and the next picture takes it again; a stream blank at
 *   full rate from its start is frozen, the stock map showing; live
 *   through a recent frame (no connection to read), a static map's frame
 *   every 10 s takes the slot over each time it makes the stream live;
 *   a frame of the ended stream decoded after it ended, seconds before the
 *   next stream is live, does not take the slot for it, while one decoded
 *   just before it is live does; the stream ending is logged once, whatever
 *   frames still come;
 * - the status is logged when its state, reason or target changes, not for
 *   the frame rate, the page or the upload cap;
 * - BMW's turn box (the layer's guide_hold): hidden by default, the hold of
 *   its slot following the map; the switch off releases it and the box
 *   shows, the map still showing; on again, held; off from the start,
 *   never held; the status never says the hold is disabled;
 * - only what the renderer needs goes: a picture repeated (as the producer
 *   hands over a picture the same as the last) keeps a static map showing
 *   past stall_ms; nothing reaches the renderer while the layer is hidden,
 *   and shown again it draws the newest picture first; after the renderer
 *   restarts, and on another target, repeats alone bring the picture;
 * - MapFeeds: the HUD off, on beside the cluster (scaled, at most hud_fps),
 *   beside the cluster's map on panel, its size and place, kept shown over
 *   BMW's pop-ups or giving way to them, alone, neither; a still map's repeats keep
 *   both layers, or the HUD alone, shown past stall_ms with no frame whole
 *   and none scaled, and moving again the HUD scales at most hud_fps while
 *   the cluster keeps its rate; a feed made beside the other starts from its
 *   picture;
 * - Off (neither), from the cluster alone and from both: the map's and the
 *   HUD's slots and the turn box's hold released, the stock map and box
 *   shown again, nothing asked of the renderer while off; the cluster, or
 *   both, again: the next frame shown, the hold back;
 * - hosted by another app's scene (hosting): the map in its scene at the
 *   host's rect with the host's part of the picture, its own slot released;
 *   hidden by the host, no layer and nothing sent; shown again; the host
 *   gone, back on its own target. */
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <fstream>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

/* fullmap-render's service and fakes, from its tree (-I$(CR)) */
#include "src/service.h"
#include "src/video_layer.h"
#include "block_pack.h"
#include "test/fake_graph.h"
#include "test/fake_port.h"
#include "../src/map_feed.h"
#include "src/log.h"
#include "../src/map_feeds.h"
#include "../src/atlas_scale.h"
#include "../src/fullmap_locale.h"
#include "../src/turnview_yield.h"

using namespace woc;

static int failures;

static bool video_like(const crs::Layer *l)
{ return std::string(l->kind()) == "video" || std::string(l->kind()) == "effect"; }

// Stock-compatible FULLMAP videos are effects sampling packed byte assets.
static bool has_atlas(crs::FakeGraph *g, const std::vector<uint8_t> &raw)
{
    if (!g) return false;
    for (const auto &kv : g->shown.buffers) {
        const auto &b = kv.second;
        if (b.f == crs::TexFormat::R8 && b.px == raw) return true;
        const unsigned w = b.w * 2, h = b.h * 4;
        if (b.f != crs::TexFormat::RGBA8 || !w || !h || raw.size() != (size_t)w * h * 3 / 2) continue;
        std::vector<uint8_t> packed(crk::block_bytes(w, h));
        crk::pack_blocks(raw.data(), w, h, packed.data(), 1);
        if (packed == b.px) return true;
    }
    return false;
}

static std::vector<float> shown_uniform(crs::FakeGraph *g, const crs::Layer *layer, const std::string &name)
{
    if (!g || !layer) return {};
    for (const auto &kv : g->shown.quads) {
        const auto &q = kv.second;
        if (q.r.x != layer->params.rect.x || q.r.y != layer->params.rect.y ||
            q.r.w != layer->params.rect.w || q.r.h != layer->params.rect.h) continue;
        auto i = q.uniforms.find(name);
        if (i != q.uniforms.end()) return i->second;
    }
    return {};
}

static bool has_uniform(crs::FakeGraph *g, const crs::Layer *layer, const std::string &name,
                        const std::vector<float> &want)
{
    return shown_uniform(g, layer, name) == want;
}

static const std::vector<uint8_t> *shown_pixels(crs::FakeGraph *g, const crs::Layer *layer)
{
    if (!g || !layer) return nullptr;
    for (const auto &kv : g->shown.quads) {
        const auto &q = kv.second;
        if (!q.visible || q.r.x != layer->params.rect.x || q.r.y != layer->params.rect.y ||
            q.r.w != layer->params.rect.w || q.r.h != layer->params.rect.h) continue;
        auto image = q.textures.find("u_image");
        if (image == q.textures.end()) continue;
        auto b = g->shown.buffers.find(image->second);
        if (b != g->shown.buffers.end() && !b->second.px.empty()) return &b->second.px;
    }
    return nullptr;
}

static bool has_picture(crs::FakeGraph *g, const crs::Layer *layer)
{
    return shown_pixels(g, layer) != nullptr;
}

static void ok(const char *name, bool cond)
{
    std::printf("%-4s %s\n", cond ? "ok" : "FAIL", name);
    if (!cond) failures++;
}

static int rigs;
static const uint64_t kBox = 0x01000310, kGuide = 0x010004f1;

struct Rig {
    std::string path = "/tmp/woc-feed-test-" + std::to_string(getpid()) + "-" + std::to_string(++rigs) + ".sock";
    crs::FakeGpu gpu;
    crs::FakePort port;
    crs::ServiceConfig sc;
    std::unique_ptr<crs::Service> svc;
    std::unique_ptr<MapFeed> feed;
    int64_t now = 200000;
    std::vector<uint8_t> spare;   /* the buffer handed to the feed, as the producer's */
    /* watched: the frames' pictures drive the stream state, as in the
     * service's loop; otherwise the stream is live with a picture */
    bool watched;
    /* watched and > 0: live while a frame came within this long, as the
     * service decides without the stream's connection; 0: live while live
     * is set, as the stream's connection says */
    int64_t live_stall_ms = 0;
    bool live = true;
    /* frames the same as the last offered go as repeats, as the producer
     * hands them over */
    bool repeats = false;
    std::vector<uint8_t> offered;
    int64_t last_frame_ms = -1;
    FreezeWatch watch{FreezeConfig()};
    ChangeSampler sampler{1088, 480};
    cr::Client *other = nullptr;   /* another app of the renderer, polled with the feed */

    /* w: watched (above); hold: with the guide hold of the turn box's slot
     * following the map, as fullmap-render.conf ships it; guide_hold: the
     * feed's setting; hud: the HUD target too. */
    explicit Rig(bool w = false, unsigned stall_ms = 6000, bool hold = false, bool guide_hold = true, bool hud = false,
                unsigned video_places = 5)
        : watched(w)
    {
        crs::TargetSpec m, p, g, u;
        m.name = "map"; m.slot = 0x100; m.scene_id = 0x010004f0; m.width = 1088; m.height = 480; m.linger_ms = 1500;
        m.take_over_stock = true;   /* as fullmap-render.conf ships it */
        p.name = "panel"; p.slot = 0x203; p.scene_id = 0x010004f8; p.width = 1920; p.height = 720; p.linger_ms = 3000;
        g.name = "guide_0x105"; g.slot = 0x105; g.scene_id = kGuide; g.width = g.height = 16; g.linger_ms = 0;
        g.take_over_stock = true; g.follows = "map"; g.take_over_contents = {kBox};
        u.name = "hud"; u.slot = 0x323; u.scene_id = 0x01000400; u.width = 800; u.height = 480; u.linger_ms = 3000;
        u.yield_slots = {0x322};   /* as fullmap-render.conf ships it */
        u.yield_ms = 1500;
        sc.targets = {m, p};
        if (hud)
            sc.targets.push_back(u);
        if (hold)
            sc.targets.push_back(g);
        sc.socket_path = path;
        sc.backend = "fake";
        /* These cases were written against the five places a 2.0.51 display
         * held. The shipped limit is six now (the arrival card above the HUD
         * arrow), so pin the old number here: what is under test is who gets
         * a place when they run out, not how many the car has. */
        sc.limits.videos = video_places;
        start();
        FeedConfig fc;
        fc.socket = path;
        fc.video.level_bits = 0;
        fc.video.stall_ms = stall_ms;
        fc.guide_hold = guide_hold;
        feed.reset(new MapFeed(fc));
        watch.live(true, now);
        feed->set_stream(true, false, watched ? watch.picture(now) : Picture::Shown);
    }
    void start()
    {
        svc.reset(new crs::Service(&gpu, &port, sc));
        port.m = &svc->slots();
        port.pending.clear();
        std::string err;
        if (!svc->start(&err))
            std::printf("start: %s\n", err.c_str());
    }
    /* Simulated time; each step runs the socket exchange until idle. A
     * bounded first poll can give an explicitly awaited socket event time
     * to become ready without advancing the simulated clock. */
    void pump(int64_t ms, const std::vector<uint8_t> *frame = nullptr, int64_t frame_every = 65,
              int first_poll_wait_ms = 0)
    {
        for (int64_t t = 0; t < ms; t += 5) {
            now += 5;
            if (frame && t % frame_every == 0) {
                if (repeats && offered == *frame) {
                    feed->repeat((uint64_t)now, now);
                } else {
                    spare.assign(frame->begin(), frame->end());
                    feed->offer(&spare, (uint64_t)now, now);
                    offered = *frame;
                }
                if (watched) {
                    const bool changed = sampler.changed(frame->data());
                    watch.frame(now, changed, sampler.blank());
                    last_frame_ms = now;
                }
            }
            if (watched) {
                const bool on = live_stall_ms ? last_frame_ms >= 0 && now - last_frame_ms <= live_stall_ms : live;
                watch.live(on, now);
                feed->set_stream(on, watch.frozen(now), watch.picture(now));
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                size_t first = 0;
                if (svc)
                    first = svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), round == 0 ? first_poll_wait_ms : 0);
                if (svc) {
                    port.tick(now);
                    svc->after_poll(fds, first, now);
                }
                const bool pending = feed->wants_write() || (other && other->wants_write());
                feed->poll(now);
                if (other)
                    other->poll(now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    }
    FeedStatus st() { return feed->status("decode"); }
    /* The map status of content in the turn box's slot; -1: not mapped. */
    int in_box_slot(uint64_t content) const
    {
        const crs::SlotInfo *s = port.row(0x105, content);
        return s ? (int)s->map_status : -1;
    }
    const crs::Layer *map_layer()
    {
        for (const crs::Layer *l : svc->compositor().layers())
            return l;
        return nullptr;
    }
    /* The map layer's frames the renderer has counted: written, unchanged,
     * within the threshold, superseded. */
    unsigned long long received()
    {
        unsigned long long n[4] = {};
        if (const crs::Layer *l = map_layer())
            std::sscanf(l->stats().c_str(), "%llu sent, %llu unchanged, %llu within threshold, %llu superseded", &n[0],
                        &n[1], &n[2], &n[3]);
        return n[0] + n[1] + n[2] + n[3];
    }
    /* Whether the target's scene draws the map, and with this atlas. */
    bool drawing(const char *target, const std::vector<uint8_t> &f, bool *with)
    {
        crs::FakeGraph *g = gpu.graph(target);
        *with = false;
        if (!g || g->drawn().empty())
            return false;
        *with = has_atlas(g, f);
        return true;
    }
};

static std::vector<uint8_t> atlas(int seed)
{
    std::vector<uint8_t> f(1088 * 720);
    for (size_t i = 0; i < f.size(); i++)
        f[i] = (uint8_t)(i < 1088 * 480 ? (i / 5 + seed * 17) & 0xff : 128);
    return f;
}

/* The app's switch for BMW's turn box: on by default, the hold following
 * the map and the box taken over; off, the hold released and the box
 * shown, the map still showing; on again, held. */
static void guide_hold()
{
    const std::vector<uint8_t> f = atlas(7);
    Rig h(false, 6000, true);
    h.port.stock_map(0x105, kBox);
    h.pump(1500, &f);
    ok("turn box: hidden by default, the hold shown in its slot with the box parked behind it",
       h.st().state == "showing" && h.st().guide_hold && h.in_box_slot(kGuide) == 1 && h.in_box_slot(kBox) == 3);
    h.feed->set_guide_hold(false);
    h.pump(500, &f);
    const size_t taken = h.port.taken_over.size();
    ok("turn box: the switch off releases the hold, the box shown, the map still showing, the status says so",
       h.in_box_slot(kGuide) == -1 && h.in_box_slot(kBox) == 1 && h.st().state == "showing" && !h.st().guide_hold);
    h.pump(5000, &f);
    ok("turn box: off, no take-over and no hold", h.port.taken_over.size() == taken && h.in_box_slot(kGuide) == -1);
    h.feed->set_guide_hold(true);
    h.pump(500, &f);
    ok("turn box: on again, held, the box taken over",
       h.in_box_slot(kGuide) == 1 && h.in_box_slot(kBox) == 3 && h.port.taken_over.back() == kBox);

    Rig off(false, 6000, true, false);
    off.port.stock_map(0x105, kBox);
    off.pump(3000, &f);
    ok("turn box: set off before the map is made, never held",
       off.st().state == "showing" && off.in_box_slot(kGuide) == -1 && off.in_box_slot(kBox) == 1);
    ok("turn box: the hold not disabled, the status says so", !h.st().guide_disabled);

}

/* The HUD's worker is still scaling a frame: the feed then asks to be woken
 * in kScaleWaitMs however much later it is asked, while a frame due in
 * kScaleWaitMs asks for a millisecond less a millisecond later. */
static bool hud_scaling(const MapFeeds &feeds, int64_t now)
{
    return feeds.wake_in_ms(now) == MapFeed::kScaleWaitMs && feeds.wake_in_ms(now + 1) == MapFeed::kScaleWaitMs;
}

/* The app's Off (MapFeeds on neither), as the app sends it: from the cluster
 * alone the cluster off; from both each off. Off releases the map's slot and
 * the turn box's hold, so the stock map and box show again, and the HUD's
 * slot; nothing is asked of the renderer while off. A display chosen again
 * shows the next frame, the hold back with it. */
static void show_off()
{
    const std::vector<uint8_t> f1 = atlas(11), f2 = atlas(12), f3 = atlas(13);
    const uint64_t kStock = 0x01000101, kMap = 0x010004f0, kHud = 0x01000400;
    Rig b(false, 6000, true, true, true);
    b.feed.reset();
    b.start();
    b.port.stock_map(0x100, kStock);
    b.port.stock_map(0x105, kBox);
    FeedConfig fc;
    fc.socket = b.path;
    fc.video.level_bits = 0;
    fc.guide_hold = true;
    MapFeeds feeds(fc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    std::vector<uint8_t> spare;
    bool asked = false;
    const auto pump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0 && feeds.wants_frames()) {   /* the service offers only then */
                spare.assign(frame->begin(), frame->end());
                spare[(size_t)(t / 65) % 1088] ^= 0x80;
                feeds.offer(&spare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = (feeds.cluster() && feeds.cluster()->wants_write()) || (feeds.hud_feed() && feeds.hud_feed()->wants_write());
                const bool scaling = hud_scaling(feeds, b.now);
                if (scaling)
                    usleep(1000);
                feeds.poll(b.now);
                for (int i = 0; i < 4; i++)
                    asked = asked || b.svc->slots().requested(i);
                if (round > 0 && n <= 0 && !pending && !scaling)
                    break;
            }
        }
    };
    const auto status_of = [&](uint64_t slot, uint64_t content) -> int {
        const crs::SlotInfo *r = b.port.row(slot, content);
        return r ? (int)r->map_status : -1;
    };
    const auto layers = [&]() { return b.svc->compositor().layers().size(); };
    const auto shown = [&](const char *target, const std::vector<uint8_t> &like) {
        crs::FakeGraph *g = b.gpu.graph(target);
        bool on = false;
        if (g)
            for (const auto &kv : g->shown.buffers)
                on = on || (kv.second.f == crs::TexFormat::R8 && kv.second.px.size() == like.size() &&
                            std::equal(kv.second.px.begin() + 1088, kv.second.px.end(), like.begin() + 1088));
        return on;
    };
    const auto map_up = [&]() {
        return status_of(0x100, kMap) == 1 && status_of(0x100, kStock) == 3 && status_of(0x105, kGuide) == 1 &&
               status_of(0x105, kBox) == 3;
    };
    const auto stock_back = [&]() {
        return status_of(0x100, kMap) == -1 && status_of(0x100, kStock) == 1 && status_of(0x105, kGuide) == -1 &&
               status_of(0x105, kBox) == 1 && status_of(0x323, kHud) == -1;
    };

    pump(2000, &f1);
    ok("Off: the cluster's map up first, the stock map and box parked behind it and the hold",
       map_up() && shown("map", f1) && feeds.status("decode").state == "showing");

    /* Off from the cluster alone: the app sends the cluster off */
    feeds.set_cluster(false);
    pump(5000, &f2);
    FeedStatus st = feeds.status("decode");
    ok("Off from the cluster: no feed or layer, nothing wanted, the map's slot and the hold released, the stock map and box back",
       !feeds.cluster() && !feeds.hud_feed() && layers() == 0 && !feeds.wants_frames() && stock_back() && st.state == "off" &&
           st.hud_state == "off" && !st.cluster && !st.hud);
    const int requests = b.port.requests;
    asked = false;
    pump(10000, &f2);
    ok("Off: nothing asked of the renderer for 10 s, no layer, the stock map and box still shown",
       b.port.requests == requests && !asked && layers() == 0 && stock_back());

    /* Cluster again: the next frame, the hold back */
    feeds.set_cluster(true);
    pump(2000, &f3);
    ok("Off then Cluster: the map with the next frame, the stock map and box parked again, the hold back",
       map_up() && shown("map", f3) && feeds.status("decode").state == "showing");

    /* Off from both: the app sends the cluster off, then the HUD off */
    feeds.set_hud(true);
    pump(2000, &f1);
    ok("Off: both up first, the HUD's scene in its slot", map_up() && status_of(0x323, kHud) == 1 &&
                                                         feeds.status("decode").hud_state == "showing");
    feeds.set_cluster(false);
    feeds.set_hud(false);
    pump(5000, &f2);
    st = feeds.status("decode");
    ok("Off from both: no feed or layer, the map's and the HUD's slots and the hold released, the stock map and box back",
       !feeds.cluster() && !feeds.hud_feed() && layers() == 0 && !feeds.wants_frames() && stock_back() && st.state == "off" &&
           st.hud_state == "off");
    feeds.set_hud(true);
    feeds.set_cluster(true);
    pump(2000, &f3);
    ok("Off then both: both back with the next frame", map_up() && status_of(0x323, kHud) == 1 && shown("map", f3) &&
                                                         feeds.status("decode").hud_state == "showing");
}

/* Only what the renderer needs goes over its socket. */
static void only_what_is_needed()
{
    const std::vector<uint8_t> f1 = atlas(1), f2 = atlas(2);
    Rig r(false, 6000);
    r.repeats = true;
    r.pump(1500, &f1);
    bool drawn = false;
    r.drawing("map", f1, &drawn);
    ok("repeats: the first frame whole, shown", r.st().state == "showing" && drawn);
    const unsigned long long first = r.received();
    bool steady = true;
    for (int s = 0; s < 10; s++) {
        r.pump(1000, &f1);
        steady = steady && r.st().state == "showing";
    }
    ok("repeats: a static map's repeated picture keeps it showing past stall_ms, each repeat counted",
       steady && r.map_layer()->params.visible && r.received() >= first + 150);
    int fps = 0;
    std::sscanf(r.st().page.c_str(), "Waze map \xe2\x80\x94 %d frames/s", &fps);
    ok("repeats: the frame rate counts them, a frame each 65 ms", fps == 15 || fps == 16);

    r.feed->set_stream(false, false, Picture::Shown);
    r.pump(100, &f1);
    const unsigned long long hidden = r.received();
    r.pump(3000, &f2);
    ok("hidden: nothing reaches the renderer, frames or repeats", r.received() == hidden && r.st().state == "idle");
    r.feed->set_stream(true, false, Picture::Shown);
    bool first_drawn = false, newest_first = false;
    for (int step = 0; step < 300 && !first_drawn; step++) {
        r.pump(5);
        first_drawn = r.drawing("map", f2, &newest_first);
    }
    ok("shown again: the newest picture is what it draws first", first_drawn && newest_first);
    r.pump(1500, &f2);
    ok("shown again: showing", r.st().state == "showing");

    r.svc.reset();
    r.pump(100, &f2);
    r.start();
    r.pump(3000, &f2);
    r.drawing("map", f2, &drawn);
    ok("the renderer restarted: repeats alone bring the picture back", r.st().state == "showing" && drawn);

    ok("another target", r.feed->set_target("panel"));
    r.pump(1500, &f2);
    r.drawing("panel", f2, &drawn);
    ok("another target: repeats alone bring the picture", r.st().state == "showing" && r.st().target == "panel" && drawn);
}

/* The w x h part at x, y of a 1088x480 atlas, as an atlas of its own. */
static std::vector<uint8_t> crop_of(const std::vector<uint8_t> &f, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    std::vector<uint8_t> c((size_t)w * (h + h / 2));
    for (uint32_t r = 0; r < h; r++)
        std::copy_n(&f[(size_t)(y + r) * 1088 + x], w, &c[(size_t)r * w]);
    for (uint32_t r = 0; r < h / 2; r++)
        for (uint32_t p = 0; p < 2; p++)
            std::copy_n(&f[(size_t)(480 + y / 2 + r) * 1088 + p * 544 + x / 2], w / 2, &c[(size_t)(h + r) * w + p * w / 2]);
    return c;
}

/* A scene with layers on the panel hosting the map (fullmap-render
 * PROTOCOL.md "host"): the map's layer moves into it, at the host's rect,
 * its frames the host's part of the picture, the map's own slot released;
 * hidden by the host, no layer at all and nothing sent, idle with the
 * reason; shown again, the newest picture's part; the host gone, the map on
 * its own target again. */
static void hosting()
{
    char tmpl[] = "/tmp/woc-hosting-XXXXXX";
    const std::string root = mkdtemp(tmpl) ? tmpl : "/nonexistent";
    const std::string file = root + "/design.scene";
    std::ofstream(file) << "scene 0x010004f8\nnode plate -\npass main\n";
    chmod(file.c_str(), 0644);
    const std::vector<uint8_t> f = atlas(3), f2 = atlas(4);
    Rig r;
    r.sc.targets[1].scene_files = true;
    r.sc.scene_files.root = root;
    r.sc.scene_files.owner = getuid();
    r.start();
    r.pump(2000, &f);
    ok("hosting: the map shown on its own target", r.st().state == "showing" && r.st().target == "map" && !r.st().hosted);

    cr::Client design("design", r.path);
    r.other = &design;
    cr::SceneOptions so;
    so.target = "panel";
    so.file = file;
    so.sha256 = {crs::sha256_file(file)};
    so.layers = true;
    const uint32_t sc = design.scene(so);
    r.pump(500, &f);
    cr::Host h;
    h.target = "map";
    h.x = 700; h.y = 160; h.w = 560; h.h = 400;
    h.src_x = 264; h.src_y = 40; h.src_w = 560; h.src_h = 400;
    design.host(sc, h);
    r.pump(2500, &f);
    bool with = false;
    const int map_i = r.svc->slots().index("map");
    ok("hosted: the map in the panel's scene over the file, its frames the host's 560x400 part, the map's slot released",
       r.st().state == "showing" && r.st().target == "panel" && r.st().hosted && r.drawing("panel", crop_of(f, 264, 40, 560, 400), &with) &&
           with && r.gpu.graph("panel")->over_file && r.svc->compositor().layers().size() == 1 &&
           r.svc->slots().status(map_i).state == crs::TargetState::Idle);

    h.shown = false;
    design.host(sc, h);
    r.pump(1000, &f2);
    ok("hidden by the host: no layer, nothing sent, idle with the reason",
       r.svc->compositor().layers().empty() && r.st().state == "idle" && r.st().reason == MapFeed::kHostHidden &&
           r.svc->slots().status(map_i).state == crs::TargetState::Idle);
    h.shown = true;
    const bool requested = design.host(sc, h);
    const auto newest = crop_of(f2, 264, 40, 560, 400);
    std::vector<uint8_t> packed(crk::block_bytes(560, 400));
    crk::pack_blocks(newest.data(), 560, 400, packed.data(), 1);
    const int panel_i = r.svc->slots().index("panel");
    bool first_seen = false, newest_first = false;
    /* The host message and the renderer's reply travel over the socket.
     * Observe the first visible map rather than just the final snapshot. */
    for (int step = 0; step < 300 && (!first_seen || r.st().state != "showing"); ++step) {
        r.pump(5, nullptr, 65, 1);
        const crs::Layer *layer = r.map_layer();
        if (first_seen || !layer || layer->target() != panel_i || !layer->on_display()) continue;
        const auto *pixels = shown_pixels(r.gpu.graph("panel"), layer);
        if (!pixels) continue;
        first_seen = true;
        newest_first = *pixels == newest || *pixels == packed;
    }
    ok("shown again: the newest picture's part first",
       requested && newest_first && r.st().hosted && r.st().state == "showing");

    design.drop(sc);
    r.pump(2000, &f2);
    ok("the host gone: the map on its own target again",
       r.st().state == "showing" && r.st().target == "map" && !r.st().hosted && r.drawing("map", f2, &with) && with);

    /* A map smaller than the host's src (map_rect: half size, centred):
     * the host stretches src over its rect, so the map lands as that much
     * of the rect, at its place in src, not over the whole rect. */
    FeedConfig fc;
    fc.socket = r.path;
    fc.video.level_bits = 0;
    fc.rect = MapRect{272, 120, 544, 240};
    r.feed.reset(new MapFeed(fc));
    r.feed->set_stream(true, false, Picture::Shown);
    const uint32_t sc2 = design.scene(so);
    r.pump(500, &f);
    cr::Host whole;
    whole.target = "map";
    whole.x = 700; whole.y = 160; whole.w = 544; whole.h = 240;   /* the map target, half size, no src: all of it */
    design.host(sc2, whole);
    r.pump(2500, &f);
    const crs::Layer *placed = r.map_layer();
    ok("a map smaller than the host's src: the half-size map at its place in the rect (836,220 272x120), "
       "its frame scaled to that",
       r.st().hosted && placed && placed->params.rect.x == 836 && placed->params.rect.y == 220 &&
           placed->params.rect.w == 272 && placed->params.rect.h == 120 &&
           r.drawing("panel", f, &with));
    design.drop(sc2);
    r.pump(500, &f);
    r.other = nullptr;
    const int removed = std::system(("rm -rf " + root).c_str());
    (void)removed;
}

/* The road bands: strips of the phone's frame, each with its own rows, place
 * and frame rate, drawn on the black bezel beside the panel map's quad. The
 * map's cover crop cuts rows off both ends of the frame -- the road name and
 * the arrival time at the bottom, the street the car is on at the top -- and a
 * strip is how those rows come back. A strip shares the map's decode and costs
 * only its own cut-down atlas, so the renderer takes five video places in all:
 * the panel map, the same map on the HUD and three strips. Which of them are
 * there depends on who else holds a place -- and a strip's refusal must never
 * be read as the map's. */
static void road_band()
{
    Rig b(false, 6000, false, true, true);
    b.feed.reset();
    b.sc.targets[2].share = true;
    b.start();
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    /* The three strips, each a place of its own: the frame's bottom rows on
     * the bezel below the quad, its top rows above, and a narrow readout of
     * the middle at the side. A profile of the bands' own: the shipped ones
     * differ only in the silhouette around the map, and that would need their
     * mask files. */
    struct Strip {
        int x, y;
        uint32_t w, h, src_y, src_h;
    };
    const Strip strip[kMaxRoadBands] = {
        {400, 615, 1120, 82, 400, 80},
        {400, 20, 1120, 52, 0, 52},
        {60, 660, 300, 40, 200, 40},
    };
    const std::string conf = "/tmp/woc-band-" + std::to_string(getpid()) + ".conf";
    std::ofstream out(conf);
    out << "car_code = BANDTEST\ncompatibility = verified\n";
    for (unsigned i = 0; i < kMaxRoadBands; i++) {
        /* The profile's keys are band, band2, band3: the slot numbers the log
         * lines use, so a strip's own rows can be read back from its own key. */
        const std::string key = "band" + (i ? std::to_string(i + 1) : std::string());
        const Strip &s = strip[i];
        out << key << " = 1\n" << key << "_src_y = " << s.src_y << "\n" << key << "_src_h = " << s.src_h << "\n"
            << key << "_rect = " << s.x << "," << s.y << "," << s.w << "," << s.h << "\n"
            << key << "_fps = " << (5 - 2 * i) << "\n";
    }
    out.close();
    std::string err;
    FullViewEngine fv;
    const bool loaded = fv.load_profile(conf, &err) && fv.set_mode("auto", &err);
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    const auto start_map = [&](const FullViewEngine &mode, bool hud = false) {
        bfc.fullview = mode;
        feeds = MapFeeds(bfc, true, hud, 10);
        feeds.set_stream(true, false, Picture::Shown);
    };
    std::vector<uint8_t> bspare;
    std::unique_ptr<MapFeed> extra;
    const auto bpump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                bspare.assign(frame->begin(), frame->end());
                /* A moving map: each frame differs from the last, so a feed
                 * made at restart gets a whole one and not a repeat of
                 * a picture it has never seen. The row it differs in is one
                 * no strip copies (0..51, 200..239, 400..479 are theirs), so
                 * every strip's picture stays the frame's own rows. */
                bspare[(size_t)((b.now / 65) % 130 + 60) * 1088] ^= 0x80;
                feeds.offer(&bspare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                bool pending = (feeds.cluster() && feeds.cluster()->wants_write()) ||
                               (feeds.hud_feed() && feeds.hud_feed()->wants_write());
                if (extra)
                    pending = pending || extra->wants_write();
                const int64_t w = feeds.wake_in_ms(b.now);
                if (w > 0 && w <= MapFeed::kScaleWaitMs)
                    usleep(1000);
                feeds.poll(b.now);
                if (extra)
                    extra->poll(b.now);
                if (round > 0 && n <= 0 && !pending && w != MapFeed::kScaleWaitMs)
                    break;
            }
        }
    };
    const auto video_layers = [&]() {
        unsigned n = 0;
        for (const crs::Layer *x : b.svc->compositor().layers())
            n += video_like(x);
        return n;
    };
    const auto band_layer = [&](const Strip &s) -> const crs::Layer * {
        for (const crs::Layer *x : b.svc->compositor().layers())
            if (video_like(x) && x->params.rect.x == s.x && x->params.rect.y == s.y &&
                x->params.rect.w == s.w && x->params.rect.h == s.h)
                return x;
        return nullptr;
    };
    /* The strip's quad, as the panel's scene shows it: hidden until its first
     * picture, so a layer with no strip on it is a black band. */
    const auto band_shown = [&](const Strip &s) {
        crs::FakeGraph *g = b.gpu.graph("panel");
        if (!g)
            return false;
        for (const auto &kv : g->shown.quads)
            if (kv.second.visible && kv.second.r.x == s.x && kv.second.r.y == s.y && kv.second.r.w == s.w &&
                kv.second.r.h == s.h)
                return true;
        return false;
    };
    const std::vector<uint8_t> f1 = atlas(1);
    /* The frame's rows and their half-height chroma, as band_cut hands them
     * over (map_feed.cpp): 1088x120 for 80 rows against the map's 1088x720,
     * with the chroma plane starting at the frame's height. */
    const auto band_picture = [&](const Strip &s) {
        std::vector<uint8_t> want;
        want.insert(want.end(), f1.begin() + (size_t)s.src_y * 1088,
                    f1.begin() + (size_t)(s.src_y + s.src_h) * 1088);
        const size_t chroma = 480 + s.src_y / 2;
        want.insert(want.end(), f1.begin() + chroma * 1088, f1.begin() + (chroma + s.src_h / 2) * 1088);
        crs::FakeGraph *g = b.gpu.graph("panel");
        if (!g)
            return false;
        return has_atlas(g, want);
    };
    /* A strip that is there: its layer, its quad, and its own rows on it. */
    const auto shown = [&](unsigned i) {
        return band_layer(strip[i]) && band_shown(strip[i]) && band_picture(strip[i]);
    };

    bpump(1500, &f1);
    ok("bands: the test profile loads, with three strips and their rows and rects",
       loaded && fv.plan(1920, 720, 1088, 480).bands.on() == kMaxRoadBands);
    if (!loaded) {
        ::unlink(conf.c_str());
        return;
    }
    ok("bands: the map on its own target: no strip asked for, one layer",
       feeds.status("decode").target == "map" && video_layers() == 1 && !band_layer(strip[0]) &&
           !band_layer(strip[1]) && !band_layer(strip[2]));

    /* The small map's contour. The arc pair in the profile reaches the layer
     * as the panel's arch (400) with the four numbers in the shape slots; a
     * layer that asks for an arch the renderer does not know is refused
     * outright -- 401 was, on the car, and took the HUD down with it -- so
     * the wire value is worth a check of its own. */
    {
        const std::string arc_conf = "/tmp/woc-map-arc-" + std::to_string(getpid()) + ".conf";
        {
            std::ofstream a(arc_conf);
            a << "car_code = ARCTEST\ncompatibility = verified\n"
                 "map_shape_top = 249x236\nmap_shape_bottom = 272x112\n";
        }
        FullViewEngine arc_engine;
        const bool arc_loaded = arc_engine.load_profile(arc_conf, &err) && arc_engine.set_mode("center", &err);
        ok("arc: the centre profile loads", arc_loaded);
        start_map(arc_engine);
        bpump(1500, &f1);
        const crs::Layer *first = nullptr;
        for (const crs::Layer *x : b.svc->compositor().layers())
            if (video_like(x) && !first)
                first = x;
        ok("arc: the small map is the inner arc, not a rectangle",
           has_uniform(b.gpu.graph("map"), first, "u_arch", {400}) &&
           has_uniform(b.gpu.graph("map"), first, "u_shape", {249,236,272,112}) &&
           has_uniform(b.gpu.graph("map"), first, "u_fade", {0,0,0,0}));
        ::unlink(arc_conf.c_str());
    }

    /* The stock slot. Its rect is in panel pixels (416,120 1088x600), so the
     * layer has to be made on the panel: sent to the map -- whose scene is
     * 1088x480 -- it was cut off at the right edge and the map showed as a
     * square in the corner for the whole first drive. The panel graph having
     * a picture is what tells the two apart; the rect alone does not, because
     * the quad comes from the plan either way. */
    {
        const std::string slot_conf = "/tmp/woc-slot-" + std::to_string(getpid()) + ".conf";
        std::ofstream out(slot_conf);
        out << "car_code = SLOT\ncompatibility = verified\n"
               "map_slot_rect = 416,120,1088,480\nmap_slot_extend = 120\n"
               "map_slot_tab = 560\nmap_slot_feather = 40\n";
        out.close();
        FullViewEngine slot_engine;
        const bool slot_loaded = slot_engine.load_profile(slot_conf, &err) && slot_engine.set_mode("stock", &err);
        ok("slot: the profile loads", slot_loaded);
        start_map(slot_engine);
        bpump(1500, &f1);
        const crs::Layer *sv = nullptr;
        for (const crs::Layer *x : b.svc->compositor().layers())
            if (video_like(x) && x->params.rect.w == 1088 && x->params.rect.h == 600)
                sv = x;
        bool with = false;
        ok("slot: the map covers the slot on the panel, 416,120 1088x600",
           sv && sv->params.rect.x == 416 && sv->params.rect.y == 120 && b.drawing("panel", f1, &with) &&
               has_uniform(b.gpu.graph("panel"), sv, "u_arch", {402}));
        ::unlink(slot_conf.c_str());
    }

    start_map(fv);
    bpump(1500, &f1);
    ok("bands: the map and its three strips, each with the rows of its own",
       video_layers() == 4 && shown(0) && shown(1) && shown(2) && feeds.status("decode").state == "showing");

    feeds.set_hud(true);
    bpump(1500, &f1);
    ok("bands: the map on both displays with the strips: all five places filled",
       video_layers() == 5 && shown(0) && shown(1) && shown(2) && feeds.status("decode").hud_state == "showing");

    /* FullView off puts the map back on its own target and takes every
     * strip's layer with it: that is the moment to let another app hold a
     * place, so the last strip's ask is the sixth one and is refused. */
    start_map(FullViewEngine(), true);
    bpump(1500, &f1);
    ok("bands: fullview off, their layers go with the mode",
       video_layers() == 2 && !band_layer(strip[0]) && !band_layer(strip[1]) && !band_layer(strip[2]));
    FeedConfig efc;
    efc.socket = b.path;
    efc.video.level_bits = 0;
    extra.reset(new MapFeed(efc));
    extra->set_stream(true, false, Picture::Shown);
    bpump(1500, &f1);
    ok("another app: its layer is the third place, still no strip", video_layers() == 3 && !band_layer(strip[0]));

    start_map(fv, true);
    bpump(1500, &f1);
    /* The places go to those who asked first: the map, then the strips in the
     * order their profile lists them, so the fifth place is the second
     * strip's and the third is left without one. */
    ok("bands: stock effect assets do not consume native-video places, all strips shown",
       video_layers() == 6 && shown(0) && shown(1) && shown(2));
    ok("bands: the refusal is not the map's news -- the panel still shows, the HUD too",
       feeds.status("decode").state == "showing" &&
           feeds.status("decode").hud_state == "showing" &&
           feeds.status("decode").reason.find("video layers") == std::string::npos);

    /* The renderer's answer is asynchronous, so poll() asks again while a
     * strip is wanted and missing; the place frees with the other app. */
    extra.reset();
    bpump(3500, &f1);
    ok("bands: once a place frees, the asking on poll() takes it",
       video_layers() == 5 && shown(0) && shown(1) && shown(2));

    ::unlink(conf.c_str());
}

/* The strips share the panel's upload budget with the map. The renderer
 * charges a whole flush at once -- every layer stages against the same
 * allowance and the bytes are spent after the flush (compositor.cpp) -- so a
 * strip cannot take the allowance before the map's frame in that flush; what
 * it does do is add its bytes to the debt the next flush waits on. A budget
 * the map's first frame alone spends must still leave the map showing, with
 * the strip beside it and not in front of it. */
static void band_budget()
{
    Rig b(false, 6000, false, true, false);
    b.feed.reset();   /* the rig's single feed is not used here */
    /* 200 KB/s with the service's 250 ms burst: 50 KB to start, against the
     * map's 765 KB atlas and the strip's 128 KB. The first flush leaves a debt
     * that takes seconds to repay, so the wait below is a real one. */
    b.sc.budget.max_bps = b.sc.budget.floor_bps = 200 * 1024;
    b.start();
    const std::string conf = "/tmp/woc-band-budget-" + std::to_string(getpid()) + ".conf";
    std::ofstream out(conf);
    out << "car_code = BANDTEST\ncompatibility = verified\n"
           "band = 1\nband_src_y = 400\nband_src_h = 80\nband_rect = 400,615,1120,82\nband_fps = 5\n";
    out.close();
    std::string err;
    FullViewEngine fv;
    const bool loaded = fv.load_profile(conf, &err) && fv.set_mode("auto", &err);
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    std::vector<uint8_t> spare;
    const auto pump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                spare.assign(frame->begin(), frame->end());
                /* A moving map, in a row the strip does not copy, so a feed
                 * made by the mode switch gets a whole frame of its own. */
                spare[(size_t)((b.now / 65) % 130 + 60) * 1088] ^= 0x80;
                feeds.offer(&spare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = feeds.cluster() && feeds.cluster()->wants_write();
                feeds.poll(b.now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    };
    const std::vector<uint8_t> f1 = atlas(1);
    ok("budget: the panel mode taken, with one strip",
       loaded && feeds.set_fullview(fv, &err) && feeds.status("decode").target == "panel");
    if (!loaded) {
        ::unlink(conf.c_str());
        return;
    }
    pump(300, &f1);
    const crs::Layer *map = nullptr, *band = nullptr;
    for (const crs::Layer *x : b.svc->compositor().layers()) {
        if (!video_like(x))
            continue;
        if (x->params.klass == crs::Klass::Content)
            map = x;
        else
            band = x;
    }
    ok("budget: the strip is a layer of its own beside the map", map && band && map != band);
    /* The panel's scene is charged to the same budget when the target is
     * taken, so the first frame waits for that debt too: wait for it. */
    for (int i = 0; i < 800 && map && !has_picture(b.gpu.graph("panel"), map); i++)
        pump(100, &f1);
    ok("budget: a budget the map's first frame alone spends still shows the map",
       has_picture(b.gpu.graph("panel"), map) && feeds.status("decode").state == "showing");
    // The shared 200KB/s pacer may spend its credit on the map first. The
    // strip must upload within ten seconds too; first-map readiness is not
    // a promise that a second independent texture committed in that flush.
    for (int i = 0; i < 100 && band && !has_picture(b.gpu.graph("panel"), band); i++)
        pump(100, &f1);
    ok("budget: the strip's bytes are charged too, and it is shown beside the map",
       band && band->params.visible && has_picture(b.gpu.graph("panel"), band));

    /* The strip takes the map's guide_hold, and follows it when it changes: a
     * layer with guide_hold 0 vetoes the hold for the whole target, so one
     * strip left at the old value would keep BMW's turn box over the map. */
    ok("budget: the strip holds with the map", map && band && band->params.guide_hold == map->params.guide_hold);
    feeds.set_guide_hold(false);
    pump(100, nullptr);
    ok("budget: the hold released, the strip's with it",
       map && band && !map->params.guide_hold && !band->params.guide_hold);
    feeds.set_guide_hold(true);
    pump(100, nullptr);
    ok("budget: the hold asked for again, the strip's with it: no veto left behind",
       map && band && map->params.guide_hold && band->params.guide_hold);

    ::unlink(conf.c_str());
}

/* A band cut to a sub-rectangle of the frame (src_x/src_w), not whole rows:
 * the ETA pod. Its layer is the sub-rect's own frame size, placed where the
 * profile says, and shown only once a cut atlas of exactly that size went --
 * a wrong column cut would mismatch the layer's frame and never show. */
static void band_subrect()
{
    Rig b(false, 6000, false, true, false);
    b.feed.reset();
    b.start();
    const std::string conf = "/tmp/woc-band-subrect-" + std::to_string(getpid()) + ".conf";
    std::ofstream out(conf);
    out << "car_code = BANDSUB\ncompatibility = verified\n"
           "band = 1\nband_src_y = 400\nband_src_h = 80\nband_src_x = 0\nband_src_w = 288\n"
           "band_rect = 760,506,400,110\nband_fps = 5\nband_feather = 24\n";
    out.close();
    std::string err;
    FullViewEngine fv;
    const bool loaded = fv.load_profile(conf, &err) && fv.set_mode("auto", &err);
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    std::vector<uint8_t> spare;
    const auto pump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                spare.assign(frame->begin(), frame->end());
                spare[(size_t)((b.now / 65) % 130 + 60) * 1088] ^= 0x80;
                feeds.offer(&spare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = feeds.cluster() && feeds.cluster()->wants_write();
                feeds.poll(b.now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    };
    const std::vector<uint8_t> f1 = atlas(1);
    ok("subrect: the profile with a column cut loads", loaded && feeds.set_fullview(fv, &err));
    if (!loaded) {
        ::unlink(conf.c_str());
        return;
    }
    pump(600, &f1);
    const crs::Layer *band = nullptr;
    for (const crs::Layer *x : b.svc->compositor().layers()) {
        if (video_like(x) && x->params.klass != crs::Klass::Content)
            band = x;
    }
    ok("subrect: the pod placed bottom-centre at the profile's rect",
       band && band->params.rect.x == 760 && band->params.rect.y == 506 && band->params.rect.w == 400 &&
           band->params.rect.h == 110);
    ok("subrect: a cut atlas of the sub-rect's own size went and the pod shows",
       band && band->params.visible && has_picture(b.gpu.graph("panel"), band));
    /* The pod's own feathered edge: a 400x110 r8 bound as its u_mask, so the
     * strip blends into the map and the bezel instead of reading as a box. */
    crs::FakeGraph *bg = b.gpu.graph("panel");
    bool feathered = false;
    if (bg)
        for (const auto &kv : bg->shown.buffers)
            feathered = feathered || (kv.second.f == crs::TexFormat::R8 && kv.second.px.size() == 400u * 110);
    ok("subrect: the pod carries its own 400x110 feather mask", feathered);
    ::unlink(conf.c_str());
}

/* The phone's maneuver card and arrival time, drawn as two glass pods over
 * the fullscreen map. Each is the speed pod's own overlay layer: a small
 * NV12 frame cut from the decoded atlas, a fixed r8 glass uploaded once, and
 * its own fps. Two pods also prove the five-video-layer budget holds with
 * the panel map beside them. */
static void info_pods()
{
    Rig b(false, 6000, false, true, false);
    b.feed.reset();
    b.start();
    const std::string conf = "/tmp/woc-info-pods-" + std::to_string(getpid()) + ".conf";
    std::ofstream out(conf);
    out << "car_code = INFOPOD\ncompatibility = verified\n"
           "maneuver_pod = 1\nmaneuver_pod_rect = 586,4,376,124\n"
           "maneuver_pod_src = 300,8,240,72\nmaneuver_pod_fps = 5\nmaneuver_pod_feather = 16\n"
           "eta_pod = 1\neta_pod_rect = 1312,4,292,94\n"
           "eta_pod_src = 784,8,184,52\neta_pod_fps = 5\neta_pod_feather = 16\n"
           "eta_pod_inset = 8\n";
    out.close();
    std::string err;
    FullViewEngine fv;
    const bool loaded = fv.load_profile(conf, &err) && fv.set_mode("auto", &err);
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    std::vector<uint8_t> spare;
    const auto pump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                spare.assign(frame->begin(), frame->end());
                spare[(size_t)((b.now / 65) % 130 + 60) * 1088] ^= 0x80;
                feeds.offer(&spare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = feeds.cluster() && feeds.cluster()->wants_write();
                feeds.poll(b.now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    };
    const std::vector<uint8_t> f1 = atlas(1);
    ok("info pods: the profile with two cards loads", loaded && feeds.set_fullview(fv, &err));
    if (!loaded) {
        ::unlink(conf.c_str());
        return;
    }
    pump(900, &f1);

    const crs::Layer *turn = nullptr, *eta = nullptr;
    unsigned videos = 0;
    for (const crs::Layer *x : b.svc->compositor().layers()) {
        if (!video_like(x))
            continue;
        videos++;
        if (x->params.klass == crs::Klass::Content)
            continue;
        if (x->params.rect.x == 586 && x->params.rect.y == 4)
            turn = x;
        if (x->params.rect.x == 1312 && x->params.rect.y == 4)
            eta = x;
    }
    ok("info pods: the panel map and both cards fit the five-video-layer budget", videos == 3);
    ok("info pods: the maneuver card is its own overlay at the profile's rect",
       turn && turn->params.rect.w == 376 && turn->params.rect.h == 124);
    ok("info pods: the ETA bar is its own overlay at the profile's rect",
       eta && eta->params.rect.w == 292 && eta->params.rect.h == 94);
    ok("info pods: both pods show only once they have a picture",
       turn && eta && turn->params.visible && eta->params.visible &&
           has_picture(b.gpu.graph("panel"), turn) && has_picture(b.gpu.graph("panel"), eta));
    /* Each pod's glass is a fixed r8 of its own frame size, uploaded once.
     * A pod whose mask the renderer refused would read as a hard box. */
    crs::FakeGraph *bg = b.gpu.graph("panel");
    bool glass_turn = false, glass_eta = false;
    if (bg)
        for (const auto &kv : bg->shown.buffers) {
            if (kv.second.f != crs::TexFormat::R8)
                continue;
            glass_turn = glass_turn || kv.second.px.size() == 376u * 124;
            glass_eta = glass_eta || kv.second.px.size() == 292u * 94;
        }
    ok("info pods: each carries its own feathered glass mask", glass_turn && glass_eta);
    ok("info pods: no road band was needed", fv.plan(1920, 720, 1088, 480).bands.on() == 0);
    ::unlink(conf.c_str());
}

/* The two cards on the HUD. The phone's HUD picture is one big arrow and a
 * distance and nothing else, so what is left of the route and the arrival
 * clock get cards of their own. They are laid out from the HUD map's quad,
 * anchored on its right corners -- the turn card at the top, the arrival card
 * at the bottom, where the factory speed readout is -- with hud_gap inside
 * the corner and dx/dy to line up with it. Their size is their own and never
 * follows the map's quad. Plate-less: they sit over the HUD's black
 * background, and there is no frame under a card to blur. */
static void hud_trip_card()
{
    Rig b(false, 6000, false, true, true, 6);
    b.feed.reset();
    b.start();
    const std::string conf = "/tmp/woc-hud-trip-" + std::to_string(getpid()) + ".conf";
    std::ofstream out(conf);
    out << "car_code = HUDTRIP\ncompatibility = verified\n"
           "trip_pod = 1\ntrip_pod_rect = 720,638,480,72\n"
           "trip_pod_hud = 1\ntrip_pod_hud_w = 400\ntrip_pod_hud_h = 72\ntrip_pod_hud_gap = 6\n"
           "trip_pod_hud_anchor = 1\ntrip_pod_hud_dx = 4\ntrip_pod_hud_cap = 26\n";
    out.close();
    std::string err;
    FullViewEngine fv;
    const bool loaded = fv.load_profile(conf, &err) && fv.set_mode("auto", &err);
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, true, 10);
    feeds.set_stream(true, false, Picture::Shown);
    std::vector<uint8_t> spare;
    const auto pump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                spare.assign(frame->begin(), frame->end());
                spare[(size_t)((b.now / 65) % 130 + 60) * 1088] ^= 0x80;
                feeds.offer(&spare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = feeds.cluster() && feeds.cluster()->wants_write();
                feeds.poll(b.now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    };
    const std::vector<uint8_t> f1 = atlas(1);
    ok("hud trip: the profile loads", loaded && feeds.set_fullview(fv, &err));
    if (!loaded) {
        ::unlink(conf.c_str());
        return;
    }
    {
        const FullViewPlan pl = fv.plan(800, 480, 1088, 480);
        ok("hud trip: the profile carries the card to the HUD",
           pl.enabled && pl.trip_pod.enabled && pl.trip_pod.hud && pl.trip_pod.hud_w == 400 &&
               pl.trip_pod.hud_h == 72 && pl.trip_pod.hud_gap == 6 && pl.target == "panel");
    }
    feeds.set_hud(true);
    /* A map narrower than the HUD leaves a band of black above it, which is
     * where the card belongs. */
    feeds.set_hud_width(60);
    /* A reading to draw: the card is hidden without one. */
    GuidanceStore::instance().set_test(1);
    pump(1200, &f1);

    const crs::Layer *panel_card = nullptr, *hud_card = nullptr;
    for (const crs::Layer *x : b.svc->compositor().layers()) {
        if (x->params.klass == crs::Klass::Content)
            continue;
        if (x->target() == 1 && video_like(x) && x->params.rect.w == 480 && x->params.rect.h == 72)
            panel_card = x;
        if (x->target() == 2 && (std::string(x->kind()) == "image" || video_like(x)) &&
            x->params.rect.w == 400 && x->params.rect.h == 72)
            hud_card = x;
    }
    ok("hud trip: the panel keeps its own card", panel_card && panel_card->params.rect.x == 720);
    ok("hud trip: the HUD gets a card of its own above the map", hud_card != nullptr);
    if (hud_card) {
        /* The HUD map is 60% wide, 480x212 centred at (160,134): the card is
         * anchored on the map's bottom right, hud_gap inside it, then nudged
         * 4 px right -- the arrival reading beside the factory speed. */
        ok("hud trip: on the map's bottom right, hud_gap inside and the nudge applied",
           hud_card->params.rect.x == 238 && hud_card->params.rect.y == 268);
        ok("hud trip: drawn, once the reading is there", hud_card->params.visible);
        ok("hud trip: a layer of its own, not a piece of the map",
           hud_card->params.klass == crs::Klass::Overlay);
    }
    /* Plate-less: the card's alpha is its own RGBA content (or R8 mask). */
    crs::FakeGraph *hg = b.gpu.graph("hud");
    bool hud_mask = false;
    if (hg)
        for (const auto &kv : hg->shown.buffers)
            hud_mask = hud_mask || (kv.second.f == crs::TexFormat::RGBA8 && kv.second.px.size() == 400u * 72 * 4) ||
                       (kv.second.f == crs::TexFormat::R8 && kv.second.px.size() == 400u * 72);
    ok("hud trip: no glass, the reading carries its own alpha", hud_mask);

    std::ofstream split(conf);
    split << "car_code = HUDSPLIT\ncompatibility = verified\n"
             "hud_mini_pod = 1\nhud_square_rect = 368,196,304,120\n"
             "guidance_pod = 1\nguidance_pod_rect = 540,100,416,132\n"
             "guidance_pod_hud = 1\nguidance_pod_hud_w = 304\nguidance_pod_hud_h = 80\n"
             "guidance_pod_hud_anchor = 0\nguidance_pod_hud_gap = 0\nguidance_pod_hud_dy = -80\n"
             "trip_pod = 1\ntrip_pod_rect = 720,638,480,72\n"
             "trip_pod_hud = 1\ntrip_pod_hud_w = 304\ntrip_pod_hud_h = 44\n"
             "trip_pod_hud_anchor = 1\ntrip_pod_hud_gap = 0\ntrip_pod_hud_dy = 44\n";
    split.close();
    FullViewEngine fv_split;
    ok("hud split: profile loads", fv_split.load_profile(conf, &err) && fv_split.set_mode("auto", &err) &&
       feeds.set_fullview(fv_split, &err));
    const auto split_at = [&](int x, int y) {
        unsigned matches = 0;
        for (const auto *l : b.svc->compositor().layers()) {
            const auto &r = l->params.rect;
            if (l->target() == 2 &&
                ((r.x == x + 44 && r.y == y + 18 && r.w == 216 && r.h == 84) ||
                 (r.x == x && r.w == 304 && ((r.h == 80 && r.y == y - 80) || (r.h == 44 && r.y == y + 120)))))
                ++matches;
        }
        return matches == 3;
    };
    pump(1200, &f1);
    ok("hud split: the saved 60% map is centred and both cards start in their profile positions", split_at(368, 196));
    feeds.set_hud_offset(24, -10);
    pump(1200, &f1);
    ok("hud split: offsets move the map and both cards together", split_at(392, 186));
    feeds.set_hud(false);
    pump(400, &f1);
    feeds.set_hud(true);
    pump(1200, &f1);
    ok("hud split: rebuilding the layer preserves the same offsets", split_at(392, 186));

    GuidanceStore::instance().set_test(0);
    ::unlink(conf.c_str());
}

static void panel_hud_cards_only_and_bc()
{
    Rig b(false, 6000, false, true, true, 10);
    b.sc.limits.client_videos = 10;
    b.sc.limits.pixel_bytes = 24u << 20;
    b.feed.reset();
    b.start();
    const std::string conf = "/tmp/woc-p0p2-" + std::to_string(getpid()) + ".conf";
    std::ofstream out(conf);
    out << "car_code = P0P2\ncompatibility = verified\n"
           "safe_rect = 144,0,1632,720\nmap_rect = 144,0,1632,720\nfit = cover\n"
           "shape_top = 374x354\nshape_bottom = 408x168\nshape_arch = 400\nshape_fade_bottom = 20\n"
           "alert = 1\nalert_band = 80\nalert_bottom = 0\n"
           "trip_pod = 1\ntrip_pod_rect = 720,638,480,72\n"
           "trip_pod_hud = 1\ntrip_pod_hud_w = 304\ntrip_pod_hud_h = 44\n"
           "bc_pod = 1\nbc_pod_rect = 1284,240,372,248\nbc_pod_fps = 1\n";
    out.close();

    std::string err;
    FullViewEngine fv_panel, fv_stock;
    ok("p0/p2: profile loads",
       fv_panel.load_profile(conf, &err) && fv_panel.set_mode("panel-safe", &err) &&
       fv_stock.load_profile(conf, &err) && fv_stock.set_mode("stock", &err));

    BcStore::instance().set(BcData()); /* kBcOff */
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);

    std::vector<uint8_t> spare;
    const auto pump = [&](int64_t ms, const std::vector<uint8_t> *frame) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                spare.assign(frame->begin(), frame->end());
                spare[(size_t)((b.now / 65) % 130 + 60) * 1088] ^= 0x80;
                feeds.offer(&spare, (uint64_t)b.now, b.now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = (feeds.cluster() && feeds.cluster()->wants_write()) ||
                                     (feeds.hud_feed() && feeds.hud_feed()->wants_write());
                feeds.poll(b.now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    };
    const auto find_layer = [&](int target, crs::Klass klass, uint32_t w) -> const crs::Layer * {
        for (const crs::Layer *x : b.svc->compositor().layers()) {
            if (video_like(x) && x->target() == target && x->params.klass == klass &&
                (!w || x->params.rect.w == w))
                return x;
        }
        return nullptr;
    };

    const std::vector<uint8_t> f1 = atlas(1);
    SpeedStore::instance().set_test(75);
    SpeedStore::instance().set_limit(60);
    ok("p0/p2: set_fullview panel-safe", feeds.set_fullview(fv_panel, &err));
    pump(1200, &f1);

    const crs::Layer *panel_map = find_layer(1, crs::Klass::Content, 1632);
    const crs::Layer *hud_map = find_layer(2, crs::Klass::Content, 0);
    const crs::Layer *bc_layer = find_layer(1, crs::Klass::Overlay, 372);
    ok("p0: panel-safe with hud_cards_only shows panel map without stalling",
       feeds.status("decode").state == "showing" && panel_map && panel_map->params.visible);
    ok("p0: hud_cards_only map layer stays non-contending and hidden",
       feeds.hud_feed() && feeds.hud_feed()->hud_cards_only() &&
       (!hud_map || (!hud_map->params.visible && !hud_map->params.contend)));
    ok("p0: panel map carries cluster_arc shape_arch=400 and shape_fade_bottom=20",
       has_uniform(b.gpu.graph("panel"), panel_map, "u_arch", {400}) &&
       has_uniform(b.gpu.graph("panel"), panel_map, "u_fade", {0,20,0,0}));
    const auto original_crop = shown_uniform(b.gpu.graph("panel"), panel_map, "u_crop");
    auto padded = f1;
    for (unsigned y = 0; y < 480; y++)
        std::fill_n(padded.begin() + y * 1088 + 924, 164, 28);
    pump(500, &padded);
    const auto trimmed = shown_uniform(b.gpu.graph("panel"), panel_map, "u_crop");
    ok("fullscreen: neutral right padding is cropped with the contour and bottom retained",
       trimmed.size() == 4 && std::abs(trimmed[0] - 920.0f / 1088) < 1e-5f && trimmed[1] < 1.0f &&
       trimmed[2] == 0.0f && std::abs(trimmed[1] + trimmed[3] - 1.0f) < 1e-5f &&
       has_uniform(b.gpu.graph("panel"), panel_map, "u_arch", {400}));
    auto dark_water = padded;
    for (unsigned y = 480; y < 720; y++)
        std::fill_n(dark_water.begin() + y * 1088 + 462, 82, 148);
    pump(500, &dark_water);
    ok("fullscreen: the same dark margin with non-neutral color stays part of the map",
       shown_uniform(b.gpu.graph("panel"), panel_map, "u_crop") == original_crop);
    pump(500, &f1);
    ok("fullscreen: normal image restores the original framing on the same layer",
       find_layer(1, crs::Klass::Content, 1632) == panel_map &&
       shown_uniform(b.gpu.graph("panel"), panel_map, "u_crop") == original_crop);
    ok("overspeed: red glow is off by default even above the known limit",
       has_uniform(b.gpu.graph("panel"), panel_map, "u_alert", {0,0,0,0}));
    feeds.set_overspeed_alert(true);
    feeds.cluster()->refresh_alert(b.now); // The map process does this after reading speed and limit.
    pump(150, &f1);
    const auto glow = shown_uniform(b.gpu.graph("panel"), panel_map, "u_alert");
    ok("overspeed: opt-in lights up the existing fullscreen map layer",
       find_layer(1, crs::Klass::Content, 1632) == panel_map && glow.size() == 4 && glow[0] > 0 && glow[1] == 80);
    feeds.set_overspeed_alert(false);
    feeds.cluster()->refresh_alert(b.now);
    pump(150, &f1);
    ok("overspeed: disabling clears the glow and keeps the same fullscreen map layer",
       find_layer(1, crs::Klass::Content, 1632) == panel_map && panel_map && panel_map->params.visible &&
       has_uniform(b.gpu.graph("panel"), panel_map, "u_alert", {0,0,0,0}));
    SpeedStore::instance().set_test(-1);
    SpeedStore::instance().set_limit(0);
    ok("p2: BC pod layer stays hidden when page == off",
       bc_layer && !bc_layer->params.visible);

    FullViewEngine fv_classic = fv_panel;
    const auto start_map = [&](const FullViewEngine &mode) {
        bfc.fullview = mode;
        feeds = MapFeeds(bfc, true, false, 10);
        feeds.set_stream(true, false, Picture::Shown);
    };
    ok("classic: select CLASSIC without replacing the fullscreen layer", fv_classic.set_mode("classic", &err) &&
       feeds.set_fullview(fv_classic, &err) && feeds.fullview_pending());
    start_map(fv_classic);
    pump(1200, &f1);
    const crs::Layer *classic_map = find_layer(0, crs::Klass::Content, 1088);
    ok("classic: plain video in the whole original map slot", classic_map &&
       classic_map->params.visible && classic_map->params.rect.h == 480 &&
       feeds.status("decode").target == "map" &&
       !has_uniform(b.gpu.graph("map"), classic_map, "u_arch", {400}));
    ok("classic: no fullscreen map, BC or HUD cards",
       !find_layer(1, crs::Klass::Content, 0) && !find_layer(1, crs::Klass::Overlay, 0) &&
       !feeds.hud_feed());
    std::vector<uint8_t> classic_padded(1088 * 720, 128);
    for (unsigned y = 0; y < 480; y++) {
        std::fill_n(classic_padded.begin() + y * 1088, 924, 76);
        std::fill_n(classic_padded.begin() + y * 1088 + 924, 164, 28);
    }
    pump(250, nullptr);
    spare = classic_padded;
    feeds.offer(&spare, (uint64_t)b.now, b.now);
    ok("classic: a single scaled cluster frame sets the poll deadline with the HUD off",
       !feeds.hud_feed() && feeds.cluster() && feeds.cluster()->wake_in_ms(b.now) == MapFeed::kScaleWaitMs &&
       feeds.wake_in_ms(b.now) == MapFeed::kScaleWaitMs);
    pump(1200, &classic_padded);
    const auto classic_trimmed = [&]() {
        for (const auto &slot : b.gpu.graph("map")->shown.buffers) {
            const auto &buf = slot.second;
            if (buf.f == crs::TexFormat::R8 && buf.w == 1088 && buf.h == 720 &&
                !buf.px.empty() && buf.px[240u * 1088 + 1060] == 76)
                return true;
        }
        return false;
    };
    // Simulated display time can advance before the real scaling worker runs.
    for (unsigned i = 0; i < 200 && !classic_trimmed(); ++i) {
        usleep(1000);
        pump(15, nullptr);
    }
    ok("classic: an already slot-sized phone frame loses its padding before native video",
       classic_map && classic_trimmed() && find_layer(0, crs::Klass::Content, 1088) == classic_map &&
       std::string(classic_map->kind()) == "video");

    const auto classic_marker_frame = [](unsigned margin, unsigned marker_x) {
        std::vector<uint8_t> frame(1920 * 1080, 128);
        for (unsigned y = 0; y < 720; y++) {
            auto row = frame.begin() + y * 1920;
            std::fill_n(row, 1920 - margin, 76);
            std::fill_n(row + 1920 - margin, margin, 24);
            std::fill_n(row + marker_x - 6, 12, 220);
        }
        return frame;
    };
    unsigned marker_width = 0;
    const auto classic_sample = [&]() -> std::pair<double, unsigned> {
        marker_width = 0;
        for (const auto &slot : b.gpu.graph("map")->shown.buffers) {
            const auto &buf = slot.second;
            if (buf.f != crs::TexFormat::R8 || buf.w != 1088 || buf.h != 720 || buf.px.empty())
                continue;
            const uint8_t *row = &buf.px[380u * 1088];
            unsigned n = 0, sum = 0;
            for (unsigned x = 0; x < 1088; x++)
                if (row[x] > 150) {
                    ++n;
                    sum += x;
                }
            if (n) {
                marker_width = n;
                return {(double)sum / n + 0.5, row[1060]};
            }
        }
        return {-1, 0};
    };
    const auto settle_classic = [&]() {
        for (unsigned i = 0; i < 20; i++) {
            pump(15, nullptr);
            usleep(1000);
        }
    };
    const auto single_classic_frame = [&](unsigned margin, unsigned marker_x) {
        spare = classic_marker_frame(margin, marker_x);
        feeds.offer(&spare, (uint64_t)b.now, b.now);
        settle_classic();
    };
    feeds.set_frame_size(1920, 720);
    settle_classic();
    single_classic_frame(152, 960);
    const auto near_threshold = classic_sample();
    bool stable = std::abs(near_threshold.first - 544) <= 1 && near_threshold.second == 24;
    for (unsigned i = 0; i < 6; i++) {
        single_classic_frame(i % 2 ? 152 : 154, 960);
        stable = stable && classic_sample() == near_threshold;
    }
    ok("classic: alternating 152/154 px right strip keeps the marker centered", stable);

    single_classic_frame(260, 828);
    const auto single = classic_sample();
    feeds.repeat((uint64_t)b.now, b.now);
    settle_classic();
    const auto second = classic_sample();
    feeds.repeat((uint64_t)b.now, b.now);
    settle_classic();
    const auto confirmed = classic_sample();
    ok("classic: two decoded repeats confirm a real crop and rescale the retained picture",
       single == second && single.first > 0 && single.first < 500 && single.second == 24 &&
       std::abs(confirmed.first - 544) <= 1 && confirmed.second == 76);

    feeds.set_stream(false, false, Picture::None);
    settle_classic();
    feeds.set_stream(true, false, Picture::Shown);
    single_classic_frame(152, 960);
    ok("classic: a new stream uses its first padding observation immediately", classic_sample() == near_threshold);
    single_classic_frame(260, 828);
    feeds.repeat((uint64_t)b.now, b.now);
    settle_classic();
    feeds.repeat((uint64_t)b.now, b.now);
    settle_classic();
    classic_sample();
    const unsigned original_width = marker_width;
    ok("classic: 160% zoom is applied", fv_classic.set_scale_pct(160, &err) && feeds.set_fullview(fv_classic, &err));
    single_classic_frame(260, 828);
    const auto zoomed = classic_sample();
    const crs::Layer *zoomed_map = find_layer(0, crs::Klass::Content, 1088);
    ok("classic: zoom enlarges features but preserves centre, padding removal and the stock slot",
       zoomed_map && zoomed_map->params.rect.h == 480 && original_width > 0 && marker_width > original_width &&
       std::abs(zoomed.first - 544) <= 1 && zoomed.second == 76);
    feeds.set_frame_size(1088, 480);
    const uint32_t classic_layer = feeds.cluster()->presentation().layer;
    const int classic_socket = feeds.cluster()->fd();
    ok("classic: fullscreen is saved for restart while the classic map remains visible",
       feeds.set_fullview(fv_panel, &err) && feeds.fullview_pending());
    pump(350, &f1);
    ok("classic: selecting fullscreen keeps the map layer, target and socket",
       classic_layer && feeds.cluster()->presentation().layer == classic_layer &&
       feeds.cluster()->presentation().target == "map" && feeds.cluster()->fd() == classic_socket &&
       feeds.status("decode").fullview_mode == "panel-safe" && !find_layer(1, crs::Klass::Content, 0));
    ok("classic: selecting the active view again cancels the pending fullscreen",
       feeds.set_fullview(fv_classic, &err) && !feeds.fullview_pending() &&
       feeds.cluster()->presentation().layer == classic_layer);
    ok("classic: save fullscreen again", feeds.set_fullview(fv_panel, &err) && feeds.fullview_pending());
    feeds.set_cluster(false);
    pump(200, nullptr);
    ok("classic: a temporary yield keeps the requested fullscreen pending", feeds.fullview_pending());
    feeds.set_cluster(true);
    pump(400, &f1);
    ok("classic: resuming the cluster restores Classic with fullscreen still pending",
       feeds.fullview_pending() && feeds.cluster()->fullview().resolved_mode() == FullViewMode::Classic &&
       feeds.cluster()->presentation().target == "map" && !find_layer(1, crs::Klass::Content, 0));
    start_map(fv_panel);
    pump(1200, &f1);
    panel_map = find_layer(1, crs::Klass::Content, 1632);
    ok("classic: fullscreen contour returns", panel_map && panel_map->params.visible &&
       has_uniform(b.gpu.graph("panel"), panel_map, "u_arch", {400}));

    ok("fullscreen: 160% zoom is applied separately",
       fv_panel.set_panel_scale_pct(160, &err) && feeds.set_fullview(fv_panel, &err));
    pump(500, &padded);
    panel_map = find_layer(1, crs::Klass::Content, 1632);
    const auto panel_zoom = shown_uniform(b.gpu.graph("panel"), panel_map, "u_crop");
    ok("fullscreen: zoom keeps the crop centred and bottom aligned even with right padding",
       panel_map && panel_map->params.rect.h == 720 && panel_zoom.size() == 4 &&
       std::abs(panel_zoom[0] / trimmed[0] - 0.625f) < 1e-5f &&
       std::abs(panel_zoom[2] + panel_zoom[0] / 2 - trimmed[0] / 2) < 1e-5f &&
       std::abs(panel_zoom[1] + panel_zoom[3] - 1.0f) < 1e-5f);
    ok("fullscreen: reset zoom", fv_panel.set_panel_scale_pct(100, &err) && feeds.set_fullview(fv_panel, &err));
    pump(500, &f1);

    /* Round-trip stock -> panel-safe through a restart and verify the arc. */
    ok("p0: save stock from panel-safe", feeds.set_fullview(fv_stock, &err) && feeds.fullview_pending());
    start_map(fv_stock);
    pump(400, &f1);
    ok("p0: save panel-safe from stock", feeds.set_fullview(fv_panel, &err) && feeds.fullview_pending());
    const auto pending_panel = feeds.status("decode");
    ok("p0: report the active Standard view separately from the requested fullscreen",
       pending_panel.fullview_active_mode == "stock" && pending_panel.fullview_mode == "panel-safe");
    start_map(fv_panel);
    pump(1200, &f1);
    panel_map = find_layer(1, crs::Klass::Content, 1632);
    ok("p0: panel-safe recovers showing state and inner-arc contour after stock round-trip",
       feeds.status("decode").state == "showing" && panel_map && panel_map->params.visible &&
       has_uniform(b.gpu.graph("panel"), panel_map, "u_arch", {400}) &&
       has_uniform(b.gpu.graph("panel"), panel_map, "u_fade", {0,20,0,0}));

    /* Activate BC Trip page -> layer becomes visible; Off -> hidden again. */
    BcData bc;
    bc.page = kBcTrip;
    bc.trip_km_x10 = 256;
    bc.range_km = 420;
    BcStore::instance().set(bc);
    pump(500, &f1);
    bc_layer = find_layer(1, crs::Klass::Overlay, 372);
    ok("p2: BC pod becomes visible on Trip page", bc_layer && bc_layer->params.visible);

    bc.page = kBcOff;
    BcStore::instance().set(bc);
    pump(300, &f1);
    bc_layer = find_layer(1, crs::Klass::Overlay, 372);
    ok("p2: BC pod hides immediately on Off page", bc_layer && !bc_layer->params.visible);

    BcStore::instance().set(BcData());
    feeds = MapFeeds(bfc, true, false, 10, PanelAccess::Waiting);
    feeds.set_stream(true, false, Picture::Shown);
    feeds.update_panel_access(Dcsm2Link::Starting, true);
    pump(300, &f1);
    ok("fullscreen protection: no panel connection while Dcsm2 starts",
       !feeds.cluster() && !find_layer(1, crs::Klass::Content, 0));
    feeds.update_panel_access(Dcsm2Link::Ready, true);
    pump(600, &f1);
    const uint32_t protected_layer = feeds.cluster() ? feeds.cluster()->presentation().layer : 0;
    ok("fullscreen protection: a stable Dcsm2 link opens the panel", protected_layer != 0);
    ok("fullscreen protection: an intermittent missing status keeps the current panel",
       !feeds.update_panel_access(Dcsm2Link::Unknown, true) && feeds.cluster() &&
       feeds.cluster()->presentation().layer == protected_layer);
    ok("fullscreen protection: a confirmed loss with the map idle does not latch",
       !feeds.update_panel_access(Dcsm2Link::Lost, false) && feeds.panel_access() == PanelAccess::Waiting);
    feeds.update_panel_access(Dcsm2Link::Ready, true);
    pump(600, &f1);
    ok("fullscreen protection: loss during a live map releases the panel and its automatic HUD cards",
       feeds.update_panel_access(Dcsm2Link::Lost, true) && !feeds.cluster() && !feeds.hud_feed());
    feeds.update_panel_access(Dcsm2Link::Ready, true);
    feeds.set_cluster(false);
    feeds.set_cluster(true);
    pump(300, &f1);
    ok("fullscreen protection: link recovery and resuming cluster cannot reopen the panel",
       feeds.panel_access() == PanelAccess::Locked && !find_layer(1, crs::Klass::Content, 0));
    FullViewEngine stock_on_panel = fv_stock;
    const std::string panel_slot_conf = conf + ".slot";
    std::ofstream(panel_slot_conf) << "map_slot_rect = 200,80,640,360\n";
    std::string fallback_err;
    ok("fullscreen protection: load a standard map profile with a panel slot",
       stock_on_panel.load_profile(panel_slot_conf, &fallback_err));
    ::unlink(panel_slot_conf.c_str());
    ok("fullscreen protection: a standard map that uses the panel is deferred",
       feeds.set_fullview(stock_on_panel, &fallback_err) && feeds.fullview_pending() && !feeds.cluster());
    ok("fullscreen protection: Standard in the native map slot can start without a restart",
       feeds.set_fullview(fv_stock, &fallback_err) && feeds.cluster() && !feeds.fullview_pending() &&
       feeds.cluster()->fullview().resolved_mode() == FullViewMode::Stock);
    ok("fullscreen protection: the fallback keeps the panel locked",
       feeds.set_fullview(bfc.fullview, &fallback_err) && !feeds.cluster() && feeds.panel_access() == PanelAccess::Locked);
    feeds = MapFeeds(bfc, true, false, 10, PanelAccess::Locked);
    ok("fullscreen protection: the saved lock blocks fullscreen at the next start", !feeds.cluster());
    bfc.fullview = fv_stock;
    feeds = MapFeeds(bfc, true, false, 10, PanelAccess::Locked);
    ok("fullscreen protection: Standard remains available after restart", feeds.cluster() != nullptr);
    ::unlink(conf.c_str());
}

static void id7_panel_renderers()
{
    const std::string file = __FILE__;
    const size_t pos = file.rfind("test/map_feed_test.cpp");
    const std::string profile = (pos == std::string::npos ? std::string() : file.substr(0, pos)) + "vehicles/ID7.conf";
    const struct { const char *mode; crk::PanelEdge edge; bool shade; bool r8; } cases[] = {
        {"panel-safe", crk::PanelEdge::Fullscreen, false, false},
        {"panel-extended", crk::PanelEdge::Extended, false, false},
        {"panel-soft", crk::PanelEdge::Soft, false, false},
        {"panel-soft", crk::PanelEdge::Soft, true, true},
    };
    for (const auto renderer : {Id7PanelRenderer::Default, Id7PanelRenderer::Compatibility, Id7PanelRenderer::AuraMap}) {
        const bool legacy = renderer == Id7PanelRenderer::Compatibility;
        const bool aura = renderer == Id7PanelRenderer::AuraMap;
        for (const auto &scenario : cases) {
            Rig rig;
            FeedConfig cfg;
            cfg.socket = rig.path;
            cfg.target = "panel";
            cfg.video.w = 1632;
            cfg.video.h = 608;
            cfg.video.level_bits = 0;
            cfg.id7_panel_renderer = renderer;
            cfg.aura_shifted_edge = aura && scenario.shade;
            std::string err;
            const bool prepared = cfg.fullview.load_profile(profile, &err) &&
                                  cfg.fullview.set_mode(scenario.mode, &err) &&
                                  cfg.fullview.set_panel_scale_pct(120, &err);
            ok("id7 wire: use the archived quad geometry and 120% zoom",
               prepared && cfg.fullview.plan(1920, 720, 1632, 608).refine_panel_edge);
            if (!prepared) continue;
            cfg.fullview.set_speed_limit_shade(scenario.shade);
            rig.feed.reset(new MapFeed(cfg));
            rig.feed->set_stream(true, false, Picture::Shown);
            const std::vector<uint8_t> atlas(1632u * (608u + 304u), 96);
            rig.pump(1300, &atlas);
            const auto *g = rig.gpu.graph("panel");
            const bool expect_r8 = !aura && (!legacy || scenario.r8);
            const auto edge = aura ? crk::PanelEdge::AuraContour : scenario.edge;
            bool r8 = false, exact_shader = false, geometry = false, expected_edge_uniform = false;
            bool expected_aura_soft = !aura;
            if (g) {
                for (const auto &buffer : g->shown.buffers) {
                    const auto &b = buffer.second;
                    r8 |= b.f == crs::TexFormat::R8 && b.w == 816 && b.h == 304 && b.px.size() == 816u * 304;
                }
                for (const auto &item : g->shown.quads) {
                    const auto &q = item.second;
                    if (!q.visible || q.r.x != 144 || q.r.y != 32 || q.r.w != 1632 || q.r.h != 608)
                        continue;
                    geometry = true;
                    const auto shader = rig.gpu.effects.find(q.effect);
                    exact_shader = shader != rig.gpu.effects.end() &&
                        shader->second == crk::map_edge_block_shader(edge, legacy);
                    expected_edge_uniform = (q.uniforms.count("u_panel_edge") != 0) == (!aura && !legacy);
                    if (aura) {
                        const auto u = q.uniforms.find("u_aura_soft_edge");
                        expected_aura_soft = u != q.uniforms.end() &&
                            u->second == std::vector<float>{scenario.edge == crk::PanelEdge::Soft ? 1.f : 0.f};
                    }
                }
            }
            const char *variant = aura ? "AuraMap " : legacy ? "compatibility " : "default ";
            const std::string name = std::string("id7 wire: ") + variant + scenario.mode +
                (scenario.shade ? " shaded" : " unshaded");
            ok(name.c_str(), geometry && exact_shader && expected_edge_uniform && expected_aura_soft && r8 == expect_r8);
            if (legacy && scenario.edge == crk::PanelEdge::Extended) {
                const auto *layer = rig.map_layer();
                const auto id = layer ? layer->id() : 0;
                rig.feed->set_speed_limit_shade(true);
                rig.pump(150);
                layer = rig.map_layer();
                ok("id7 wire: legacy Extended still toggles sign shade on the same effect",
                   id && layer && layer->id() == id &&
                   has_uniform(rig.gpu.graph("panel"), layer, "u_remove_sign_shade", {0}));
            }
            if (scenario.edge == crk::PanelEdge::Fullscreen) {
                FullViewEngine soft = cfg.fullview;
                if (legacy) {
                    ok("id7 wire: compatibility Safe defers the different static shader for Soft",
                       soft.set_mode("panel-soft", &err) && !rig.feed->set_panel_fullview(soft));
                } else if (aura) {
                    const auto *layer = rig.map_layer();
                    const auto id = layer ? layer->id() : 0;
                    const auto crop = shown_uniform(rig.gpu.graph("panel"), layer, "u_crop");
                    ok("id7 wire: AuraMap accepts Soft on the same parametric effect",
                       soft.set_mode("panel-soft", &err) && rig.feed->set_panel_fullview(soft));
                    rig.pump(150);
                    layer = rig.map_layer();
                    ok("id7 wire: AuraMap changes the Soft fade and retains the 120% crop on the same layer",
                       id && layer && layer->id() == id && crop.size() == 4 && crop[0] < 0.9 &&
                       has_uniform(rig.gpu.graph("panel"), layer, "u_aura_soft_edge", {1}) &&
                       has_uniform(rig.gpu.graph("panel"), layer, "u_crop", crop));
                }
            }
        }
    }
    const std::string safe = crk::map_edge_block_shader(crk::PanelEdge::Fullscreen, true);
    const std::string soft = crk::map_edge_block_shader(crk::PanelEdge::Soft, true);
    const std::string extended = crk::map_edge_block_shader(crk::PanelEdge::Extended, true);
    ok("id7 wire: static panel shader sources differ and omit the live edge selector",
       safe != soft && safe != extended && soft != extended &&
       safe.find("u_panel_edge") == std::string::npos && soft.find("u_panel_edge") == std::string::npos &&
       extended.find("u_panel_edge") == std::string::npos);
    const std::string aura = crk::map_edge_block_shader(crk::PanelEdge::AuraContour);
    ok("id7 wire: AuraMap keeps the parametric arc and instrument/sign clearances without edge extension",
       aura.find("float mask = cluster_mask(arc)") != std::string::npos &&
       aura.find("panel_badge_clearance(scene) * speedometer_clearance(scene)") != std::string::npos &&
       aura.find("mask *= sign_clear * soft") != std::string::npos &&
       aura.find("u_aura_soft_edge * smoothstep(520.0, 601.0, scene.y)") != std::string::npos &&
       aura.find("u_panel_edge") == std::string::npos && aura.find("extend_map_edge") == std::string::npos);

    Rig rig;
    FeedConfig cfg;
    cfg.socket = rig.path;
    cfg.target = "panel";
    cfg.video.w = 1632;
    cfg.video.h = 608;
    cfg.id7_panel_renderer = Id7PanelRenderer::AuraMap;
    std::string err;
    const bool ready = cfg.fullview.load_profile(profile, &err) &&
        cfg.fullview.set_mode("panel-safe", &err) && cfg.fullview.set_offset(0, 20, &err);
    ok("id7 wire: AuraMap test moves the fullscreen rectangle off its calibrated origin", ready &&
        !cfg.fullview.plan(1920, 720, 1632, 608).refine_panel_edge);
    if (!ready)
        return;
    rig.feed.reset(new MapFeed(cfg));
    rig.feed->set_stream(true, false, Picture::Shown);
    const std::vector<uint8_t> atlas(1632u * (608u + 304u), 96);
    rig.pump(1300, &atlas);
    const auto *layer = rig.map_layer();
    FullViewEngine shifted_soft = cfg.fullview;
    const bool soft_ready = shifted_soft.set_mode("panel-soft", &err);
    ok("id7 wire: Variant 3 keeps the released shifted layer when the experiment is off",
       layer && !rig.feed->has_live_panel_edge() && !rig.feed->id7_panel_layer() &&
       shown_uniform(rig.gpu.graph("panel"), layer, "u_aura_panel").empty() &&
       soft_ready && !rig.feed->set_panel_fullview(shifted_soft));
    cfg.aura_shifted_edge = true;
    rig.feed.reset(new MapFeed(cfg));
    rig.feed->set_stream(true, false, Picture::Shown);
    rig.pump(1300, &atlas);
    layer = rig.map_layer();
    const auto id = layer ? layer->id() : 0;
    const auto panel = shown_uniform(rig.gpu.graph("panel"), layer, "u_aura_panel");
    ok("id7 wire: AuraMap uses the shifted placement for the factory clearances",
       id && layer->params.rect.y == 52 && panel == std::vector<float>{144, 52, 1632, 608} &&
       has_uniform(rig.gpu.graph("panel"), layer, "u_aura_soft_edge", {0}));
    const bool switched = soft_ready && rig.feed->set_panel_fullview(shifted_soft);
    rig.pump(150);
    layer = rig.map_layer();
    auto *graph = rig.gpu.graph("panel");
    bool raster_mask = false;
    if (graph)
        for (const auto &buffer : graph->shown.buffers)
            raster_mask |= buffer.second.f == crs::TexFormat::R8 && buffer.second.w == 816 && buffer.second.h == 304;
    ok("id7 wire: AuraMap Soft on a shifted panel applies live on the same layer without a raster mask",
       switched && layer && layer->id() == id && graph && !raster_mask && !rig.feed->id7_panel_layer() &&
       has_uniform(graph, layer, "u_aura_panel", panel) && has_uniform(graph, layer, "u_aura_soft_edge", {1}));
}

static void id7_guidance_visibility_and_crop()
{
    Rig b(false, 6000, false, true, true, 10);
    b.sc.limits.client_videos = 10;
    b.sc.limits.pixel_bytes = 24u << 20;
    b.feed.reset();
    b.start();

    const std::string file = __FILE__;
    const size_t pos = file.rfind("test/map_feed_test.cpp");
    const std::string id7_path = (pos == std::string::npos ? std::string() : file.substr(0, pos)) + "vehicles/ID7.conf";

    std::string err;
    FullViewEngine fv_panel, fv_stock;
    const bool loaded = fv_panel.load_profile(id7_path, &err) && fv_panel.set_mode("auto", &err) &&
                        fv_stock.load_profile(id7_path, &err) && fv_stock.set_mode("stock", &err);
    ok("id7 e2e: ID7.conf loads for panel-safe and stock", loaded);
    if (!loaded)
        return;

    GuidanceStore::instance().set_test(3);
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.w = 1632;
    bfc.video.h = 720;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);

    std::vector<uint8_t> spare;
    const std::vector<uint8_t> f1632((size_t)1632 * (720 + 360), 96);
    bool hud_landmarks = false;
    const auto pump = [&](int64_t ms, bool send_new, bool send_repeats = true) {
        for (int64_t t = 0; t < ms; t += 10) {
            b.now += 10;
            if (t % 70 == 0 && (send_new || send_repeats)) {
                if (send_new) {
                    spare = f1632;
                    if (hud_landmarks) {
                        std::fill(spare.begin() + 1632 * 720, spare.end(), 128);
                        for (unsigned y = 400; y < 480; ++y)
                            std::fill_n(spare.begin() + y * 1632 + 784, 96, 224);
                        for (unsigned y = 675; y < 692; ++y)
                            std::fill_n(spare.begin() + y * 1632 + 784, 96, 192);
                    }
                    spare[(size_t)((b.now / 70) % 200 + 60) * 1632] ^= 0x80;
                    feeds.offer(&spare, (uint64_t)b.now, b.now);
                } else {
                    feeds.repeat((uint64_t)b.now, b.now);
                }
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = (feeds.cluster() && feeds.cluster()->wants_write()) ||
                                     (feeds.hud_feed() && feeds.hud_feed()->wants_write());
                feeds.poll(b.now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    };
    const auto find_layer = [&](int target, const char *kind, uint32_t w, uint32_t h) -> const crs::Layer * {
        for (const crs::Layer *x : b.svc->compositor().layers()) {
            if (x->target() == target && (std::string(kind) == "video" ? video_like(x) : std::string(x->kind()) == kind) &&
                x->params.klass == crs::Klass::Overlay && x->params.rect.w == w && x->params.rect.h == h)
                return x;
        }
        return nullptr;
    };

    ok("id7 e2e: set_fullview panel-safe", feeds.set_fullview(fv_panel, &err));
    pump(1400, true);
    const crs::Layer *p_turn = find_layer(1, "video", 416, 132);
    const crs::Layer *p_trip = find_layer(1, "video", 480, 68);
    const crs::Layer *h_turn = find_layer(2, "image", 304, 80);
    const crs::Layer *h_trip = find_layer(2, "image", 304, 44);
    /* Map mode (panel-safe, hud_cards_only): HUD has no map, so turn & trip
     * cards stack compactly inside the visible right column (368,196 and 368,310). */
    ok("id7 e2e: panel-safe shows turn, trip, and compact HUD cards at 368,196 and 368,310",
       p_turn && p_turn->params.visible &&
       p_trip && p_trip->params.visible &&
       h_turn && h_turn->params.visible &&
       h_turn->params.rect.x == 368 && h_turn->params.rect.y == 196 &&
       h_trip && h_trip->params.visible &&
       h_trip->params.rect.x == 368 && h_trip->params.rect.y == 310);
    if (p_turn && p_trip && h_turn) {
        const auto turn = p_turn->params.rect;
        const auto turn_id = p_turn->id();
        const auto trip_id = p_trip->id();
        const auto hud_id = h_turn->id();
        const int panel_socket = feeds.cluster()->fd();
        feeds.set_turn_card_size(150);
        pump(250, false);
        const auto *larger = find_layer(1, "video", 624, 198);
        const auto *trip = find_layer(1, "video", 480, 68);
        const auto *hud = find_layer(2, "image", 304, 80);
        ok("id7 e2e: range endpoint scales only the cluster turn layer around its top centre",
           larger && larger->id() == turn_id && larger->params.visible &&
           larger->params.rect.x + 312 == turn.x + 208 && larger->params.rect.y == turn.y &&
           trip && trip->id() == trip_id && hud && hud->id() == hud_id &&
           feeds.cluster()->fd() == panel_socket && feeds.status("decode").turn_card_size_pct == 150);
        feeds.set_turn_card_size(100);
        pump(250, false);
        p_turn = find_layer(1, "video", 416, 132);
        ok("id7 e2e: 100 percent restores the same turn layer and its profile geometry",
           p_turn && p_turn->id() == turn_id && p_turn->params.rect.x == turn.x && p_turn->params.rect.y == turn.y);
    }

    const auto snapshot = [&](const char *target, const crs::Layer *widget) {
        const auto *pixels = shown_pixels(b.gpu.graph(target), widget);
        return pixels ? *pixels : std::vector<uint8_t>();
    };
    GuidanceStore::instance().set_test(-1);
    GuidanceData reading;
    reading.nav_active = 1;
    reading.turn = kTurnLeft;
    reading.distance_m = 300;
    reading.remain_m = 11300;
    reading.arrival_hh = 18;
    reading.arrival_mm = 30;
    GuidanceStore::instance().set(reading, b.now);
    pump(1100, false);
    const auto turn_before = snapshot("hud", h_turn);
    const auto trip_before = snapshot("hud", h_trip);
    reading.arrival_mm++;
    GuidanceStore::instance().set(reading, b.now);
    pump(900, false);
    const auto trip_arrival = snapshot("hud", h_trip);
    ok("widgets: changing the arrival time preserves the turn pixels",
       !turn_before.empty() && !trip_arrival.empty() && trip_arrival != trip_before &&
           snapshot("hud", h_turn) == turn_before);

    auto &locale = fullmap_locale();
    const int old_locale = locale.effective.load();
    locale.effective.store(old_locale == 1 ? 2 : 1);
    locale.revision.fetch_add(1);
    pump(900, false);
    const auto trip_localized = snapshot("hud", h_trip);
    ok("widgets: language changes redeliver the current trip reading",
       !trip_localized.empty() && trip_localized != trip_arrival);
    locale.effective.store(old_locale);
    locale.revision.fetch_add(1);

    PodShift shift;
    shift.turn_dx = 2;
    feeds.set_pod_shift(shift);
    pump(150, false);
    const auto old_glass = snapshot("panel", p_turn);
    spare.assign(f1632.size(), 176);
    feeds.offer(&spare, (uint64_t)b.now, b.now);
    pump(80, false);
    ok("widgets: a new plate background arriving before its cadence is deferred",
       !old_glass.empty() && snapshot("panel", p_turn) == old_glass);
    pump(850, false);
    const auto drawn_glass = snapshot("panel", p_turn);
    ok("widgets: the next due repeat draws the deferred plate background",
       !drawn_glass.empty() && drawn_glass != old_glass);
    feeds.set_pod_shift(PodShift());

    GuidanceStore::instance().set(reading, b.now - kGuidanceStaleMs - 1);
    pump(800, false);
    ok("widgets: stale guidance hides both retained HUD cards",
       h_turn && !h_turn->params.visible && h_trip && !h_trip->params.visible);
    GuidanceStore::instance().set_test(3);

    const crs::Layer *bc = find_layer(1, "image", 536, 520);
    BcData onboard;
    onboard.trip_km_x10 = 345;
    onboard.range_km = 270;
    onboard.press_kpa[0] = 231;
    onboard.title = "Bench track";
    onboard.inst_fuel_x10 = 76;
    std::vector<uint8_t> previous;
    for (const int page : {kBcTrip, kBcTpms, kBcMedia, kBcEnergy}) {
        onboard.page = page;
        BcStore::instance().set(onboard);
        pump(550, false);
        const auto pixels = snapshot("panel", bc);
        const std::string label = std::string("widgets: BC shows the selected ") + bc_page_name(page) + " page";
        ok(label.c_str(), !pixels.empty() && pixels != previous);
        previous = pixels;
    }
    onboard.page = kBcOff;
    BcStore::instance().set(onboard);
    pump(100, false, false);
    ok("widgets: BC Off hides the right card even without a phone frame or repeat", bc && !bc->params.visible);
    onboard.page = kBcTrip;
    BcStore::instance().set(onboard);
    pump(100, false);
    const auto resumed = snapshot("panel", bc);
    ok("widgets: after BC Off, Trip comes back with newly painted content",
       bc && bc->params.visible && !resumed.empty() && resumed != previous);
    onboard.odometer_km = 168235;
    BcStore::instance().set(onboard);
    pump(550, false);
    ok("widgets: the fullscreen Trip card redraws when only the odometer changes",
       bc && bc->params.visible && !resumed.empty() && snapshot("panel", bc) != resumed);
    BcStore::instance().set(BcData());

    const auto hud_content_at = [&](int x, int y, uint32_t w, uint32_t h) {
        for (const crs::Layer *layer : b.svc->compositor().layers()) {
            const auto &r = layer->params.rect;
            if (layer->target() == 2 && layer->params.klass == crs::Klass::Content && layer->params.visible &&
                r.x == x && r.y == y && r.w == w && r.h == h)
                return true;
        }
        return false;
    };
    feeds.set_hud(true);
    pump(1200, true);
    ok("id7 HUD map: Standard fills the profiled area and offers separate zoom",
       hud_content_at(368, 196, 304, 120) && feeds.status("decode").hud_standard_width_pct == 85 &&
       feeds.status("decode").hud_zoom_pct == 100);
    feeds.set_hud_width(40);
    pump(1000, true);
    h_turn = find_layer(2, "image", 304, 80);
    h_trip = find_layer(2, "image", 304, 44);
    ok("id7 HUD map: 40% resizes its quad and keeps the two cards anchored",
       hud_content_at(448, 228, 144, 56) && h_turn && h_turn->params.rect.x == 368 &&
       h_turn->params.rect.y == 116 && h_trip && h_trip->params.rect.x == 368 && h_trip->params.rect.y == 316);
    feeds.set_hud_offset(20, -10);
    pump(300, true);
    ok("id7 HUD map: the offset moves the 40% map and both cards together",
       hud_content_at(468, 218, 144, 56) &&
       h_turn && h_turn->params.rect.x == 388 && h_turn->params.rect.y == 106 &&
       h_trip && h_trip->params.rect.x == 388 && h_trip->params.rect.y == 306);
    feeds.set_hud_offset(0, 0);
    feeds.set_hud_width(20);
    pump(1000, true);
    ok("id7 HUD map: the smallest setting keeps a usable video texture", hud_content_at(480, 240, 80, 32));
    hud_landmarks = true;
    feeds.set_hud_width(85);
    pump(1000, true);
    ok("id7 HUD map: 85% restores the full profiled area", hud_content_at(368, 196, 304, 120));

    const auto content = [&](int target) -> const crs::Layer * {
        for (const crs::Layer *layer : b.svc->compositor().layers())
            if (layer->target() == target && layer->params.klass == crs::Klass::Content && layer->params.visible)
                return layer;
        return nullptr;
    };
    const std::vector<uint8_t> hud_normal = snapshot("hud", content(2));
    feeds.set_hud_zoom(160);
    pump(1000, true);
    const std::vector<uint8_t> hud_zoomed = snapshot("hud", content(2));
    h_turn = find_layer(2, "image", 304, 80);
    h_trip = find_layer(2, "image", 304, 44);
    const auto bright_pixels = [](const std::vector<uint8_t> &packed, unsigned first_row, unsigned threshold) {
        unsigned count = 0;
        if (packed.size() != crk::block_bytes(304, 120))
            return count;
        for (unsigned y = first_row; y < 120; ++y) {
            for (unsigned x = 0; x < 304; ++x) {
                uint8_t rgb[3];
                crk::block_rgb(packed.data(), 304, x, y, rgb);
                count += rgb[0] > threshold;
            }
        }
        return count;
    };
    ok("id7 HUD zoom: larger landmarks, bottom marker retained, the map and cards stay in their boxes",
       hud_content_at(368, 196, 304, 120) && feeds.status("decode").hud_width_pct == 85 &&
       feeds.status("decode").hud_zoom_pct == 160 &&
       h_turn && h_turn->params.rect.x == 368 && h_turn->params.rect.y == 116 &&
       h_trip && h_trip->params.rect.x == 368 && h_trip->params.rect.y == 316 &&
       bright_pixels(hud_normal, 0, 220) > 0 &&
       bright_pixels(hud_zoomed, 0, 220) > bright_pixels(hud_normal, 0, 220) &&
       bright_pixels(hud_zoomed, 110, 175) > 0);
    hud_landmarks = false;
    feeds.set_hud_zoom(100);
    pump(1000, true);
    const uint32_t hud_ref = content(2) ? content(2)->id() : 0;
    const uint32_t panel_ref = content(1) ? content(1)->id() : 0;
    const int initial_socket = feeds.cluster()->fd();
    FullViewEngine soft = feeds.fullview();
    ok("id7 e2e: select Soft edge from the running panel",
       soft.set_mode("panel-soft", &err) && feeds.set_fullview(soft, &err));
    pump(700, false);
    ok("id7 e2e: Soft edge keeps the panel layer and connection",
       panel_ref && content(1) && content(1)->id() == panel_ref &&
       feeds.cluster()->fd() == initial_socket &&
       has_uniform(b.gpu.graph("panel"), content(1), "u_panel_edge", {2}));
    FullViewEngine more = feeds.fullview();
    ok("id7 e2e: select More map from a running fullscreen map",
       more.set_mode("panel-extended", &err) && feeds.set_fullview(more, &err));
    pump(1000, false);
    const crs::Layer *panel = content(1);
    const uint32_t shaded_ref = panel ? panel->id() : 0;
    const int panel_socket = feeds.cluster()->fd();
    std::string reason;
    ok("id7 e2e: More map shows the retained frame and keeps the same HUD layer",
       shaded_ref && shaded_ref == panel_ref && panel_socket == initial_socket &&
       b.svc->compositor().state(shaded_ref, &reason) == crs::LayerState::Shown &&
       has_uniform(b.gpu.graph("panel"), panel, "u_panel_edge", {3}) &&
       has_uniform(b.gpu.graph("panel"), panel, "u_remove_sign_shade", {0}) &&
       hud_ref && content(2) && content(2)->id() == hud_ref);
    const auto presentation = feeds.cluster()->presentation();
    ok("transitions: retained frame submitted with the extended edge and a shown layer",
       presentation.connected && presentation.layer && presentation.extended &&
       presentation.frame_submitted && presentation.layer_state == "shown" && presentation.target == "panel");
    feeds.set_speed_limit_shade(false);
    pump(150, false, false);
    panel = content(1);
    ok("id7 e2e: More map removes sign shade with the same layer and socket, without a phone frame",
       panel && panel->id() == shaded_ref && feeds.cluster()->fd() == panel_socket &&
       has_uniform(b.gpu.graph("panel"), panel, "u_remove_sign_shade", {1}) &&
       !feeds.status("decode").speed_limit_shade &&
       b.svc->compositor().state(panel->id(), &reason) == crs::LayerState::Shown &&
       content(2) && content(2)->id() == hud_ref);
    feeds.set_speed_limit_shade(true);
    pump(150, false, false);
    panel = content(1);
    ok("id7 e2e: More map restores shade on the same visible layer",
       panel && panel->id() == shaded_ref && feeds.status("decode").speed_limit_shade &&
       has_uniform(b.gpu.graph("panel"), panel, "u_remove_sign_shade", {0}));

    FullViewEngine shifted_more = feeds.fullview();
    ok("id7 e2e: a shifted More map runs without the profile-specific extension",
       shifted_more.set_offset(0, 20, &err) && feeds.set_fullview(shifted_more, &err));
    pump(700, false);
    panel = content(1);
    const uint32_t shifted_ref = panel ? panel->id() : 0;
    feeds.set_speed_limit_shade(false);
    pump(150, false, false);
    panel = content(1);
    ok("id7 e2e: shade is saved without rebuilding when the extension cannot be used",
       shifted_ref && panel && panel->id() == shifted_ref && !feeds.cluster()->presentation().extended &&
       shown_uniform(b.gpu.graph("panel"), panel, "u_remove_sign_shade").empty() &&
       !feeds.status("decode").speed_limit_shade);
    FullViewEngine centred_more = feeds.fullview();
    ok("id7 e2e: restore the supported geometry with the saved shade choice",
       centred_more.set_offset(0, 0, &err) && feeds.set_fullview(centred_more, &err));
    pump(700, false);
    panel = content(1);
    ok("id7 e2e: a new More map layer applies the saved unshaded setting",
       feeds.cluster()->presentation().extended &&
       has_uniform(b.gpu.graph("panel"), panel, "u_remove_sign_shade", {1}));

    feeds.set_hud_width(0);
    feeds.set_hud(false);

    ok("id7 e2e: keep the live panel when selecting the stock map",
       feeds.set_fullview(fv_stock, &err) && feeds.status("decode").fullview_pending);
    pump(450, false);
    ok("id7 e2e: pending stock mode retains More map until restart",
       feeds.status("decode").fullview_pending && feeds.cluster()->presentation().extended);
    bfc.fullview = feeds.fullview();
    feeds = MapFeeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    ok("id7 e2e: restart takes the saved stock mode",
       !feeds.status("decode").fullview_pending);
    pump(300, true);
    /* Stationary stream (repeat only) AND moving stream must both show turn & trip cards. */
    pump(1400, false);
    const crs::Layer *m_turn = find_layer(0, "video", 416, 128);
    const crs::Layer *m_trip = find_layer(0, "video", 480, 60);
    h_trip = find_layer(2, "image", 304, 44);
    ok("id7 e2e: stock stationary repeat shows map turn, map trip, and HUD arrival strip",
       m_turn && m_turn->params.visible && m_trip && m_trip->params.visible &&
       h_trip && h_trip->params.visible);

    pump(900, true);
    ok("id7 e2e: stock bottom-aligned crop-zoom scales frames cleanly",
       feeds.cluster() && feeds.cluster()->scaled_frames() > 0 &&
       m_turn && m_turn->params.visible && m_trip && m_trip->params.visible);
    if (m_turn && m_trip) {
        const auto turn_id = m_turn->id();
        const auto trip_id = m_trip->id();
        PodShift map_shift;
        map_shift.turn_dx = -4096;
        map_shift.turn_dy = 4096;
        feeds.set_pod_shift({}, map_shift);
        feeds.set_turn_card_size(75);
        pump(250, false);
        const auto *smaller = find_layer(0, "video", 312, 96);
        const auto *trip = find_layer(0, "video", 480, 60);
        ok("id7 e2e: Standard turn card stays inside its cropped map target at 75 percent",
           smaller && smaller->id() == turn_id && smaller->params.visible &&
           smaller->params.rect.x >= 0 && smaller->params.rect.x + 312 <= 1088 &&
           smaller->params.rect.y >= 0 && smaller->params.rect.y + 96 <= 480 &&
           trip && trip->id() == trip_id && feeds.cluster()->presentation().target == "map");
        feeds.set_turn_card_size(149);
        ok("id7 e2e: invalid size keeps the previously accepted 75 percent",
           feeds.status("decode").turn_card_size_pct == 75);
    }
    const std::string stock_target = feeds.cluster()->presentation().target;
    const uint32_t stock_ref = feeds.cluster()->presentation().layer;
    const int stock_socket = feeds.cluster()->fd();
    ok("id7 e2e: choosing More map from stock saves it without replacing the stock layer",
       feeds.set_fullview(more, &err) && feeds.status("decode").fullview_pending);
    pump(500, true);
    ok("id7 e2e: stock layer and socket stay live until restart",
       stock_ref && feeds.cluster()->presentation().layer == stock_ref &&
       feeds.cluster()->presentation().target == stock_target && feeds.cluster()->fd() == stock_socket);

    GuidanceStore::instance().set_test(-1);
}

/* The speed window cut in the silhouette mask: the panel draws over the
 * gauges without taking them over, so the hole is what lets the factory
 * speed show through the map. Clear inside, feathered at its own edge, and
 * never raising an alpha the mask already had. */
static void mask_window()
{
    const uint32_t w = 200, h = 160;
    std::vector<uint8_t> px((size_t)w * h, 255);
    MapRect win;
    win.x = 40;
    win.y = 40;
    win.w = 160;
    win.h = 120;
    mask_speed_window(&px, w, h, win);
    ok("window: the interior is clear", px[(size_t)100 * w + 120] == 0 && px[(size_t)80 * w + 120] == 0);
    ok("window: the edge keeps the mask's alpha", px[(size_t)100 * w + 40] == 255);
    ok("window: the feather ramps between them", px[(size_t)52 * w + 120] == 145);
    ok("window: the corners are rounded, not square", px[(size_t)44 * w + 44] == 255);
    ok("window: outside is untouched",
       px[0] == 255 && px[(size_t)39 * w + 120] == 255 && px[(size_t)100 * w + 39] == 255);
    /* A mask edge that falls inside the window keeps its own softer alpha. */
    px[(size_t)52 * w + 120] = 50;
    mask_speed_window(&px, w, h, win);
    ok("window: an alpha already lower is not raised", px[(size_t)52 * w + 120] == 50);
    const std::vector<uint8_t> before = px;
    MapRect none;
    mask_speed_window(&px, w, h, none);
    ok("window: an unset window leaves the mask alone", px == before);
    mask_speed_window(&px, w, h + 1, win);
    ok("window: a buffer of the wrong size is left alone", px == before);
    /* A horizontal shear leans the hole into the parallelogram the factory
     * speed backdrop uses: the top edge sits right of the bottom edge, so a
     * column clear near the top is masked near the bottom and vice versa. */
    std::vector<uint8_t> lean((size_t)w * h, 255);
    mask_speed_window(&lean, w, h, win, 24);
    ok("window: a positive skew leans the top edge right of the bottom",
       lean[(size_t)70 * w + 185] == 0 && lean[(size_t)130 * w + 185] != 0 &&
           lean[(size_t)130 * w + 75] == 0 && lean[(size_t)70 * w + 75] != 0);
    /* The feather is tunable: a wider ramp pulls the clear core in, so a point
     * mid-ramp at the default 28 (145) sits further out -- more opaque -- at 40,
     * while the centre stays clear. */
    std::vector<uint8_t> soft((size_t)w * h, 255);
    mask_speed_window(&soft, w, h, win, 0, 40);
    ok("window: a wider feather ramps over more pixels",
       soft[(size_t)52 * w + 120] == 178 && soft[(size_t)100 * w + 120] == 0);
}

static void shared_renderer_lifecycle()
{
    const std::string path = "/tmp/fullmap-renderer-guard-" + std::to_string(getpid()) + ".sock";
    const int listener = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listener < 0) {
        ok("renderer guard protocol test can open a listener", false);
        return;
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::snprintf(address.sun_path, sizeof address.sun_path, "%s", path.c_str());
    if (bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0 || listen(listener, 2) != 0) {
        ok("renderer guard protocol test can bind and listen", false);
        close(listener);
        return;
    }
    const auto accept_waiting = [&] {
        pollfd p = {listener, POLLIN, 0};
        return poll(&p, 1, 1000) == 1 ? accept(listener, nullptr, nullptr) : -1;
    };
    const auto send_event = [](int peer, const char *json) {
        const std::string event = cr::encode(cr::kJson, json);
        return write(peer, event.data(), event.size()) == static_cast<ssize_t>(event.size());
    };
    cr::Client client("fullmap-map", path);
    client.poll(0);
    const int blocked = accept_waiting();
    ok("renderer guard protocol test accepts the first hello", blocked >= 0);
    if (blocked >= 0) {
        char hello[2048];
        ok("client sends its app identity", recv(blocked, hello, sizeof hello, MSG_DONTWAIT) > 0);
        ok("shared renderer sends quarantine before hello",
           send_event(blocked, R"({"ev":"quarantine","reason":"display service went away"})"));
        client.poll(1);
        ok("quarantine is distinct from an unresponsive renderer",
           !client.connected() && client.quarantine_reason() == "display service went away");
        client.request_status();
        client.poll(2);
        ok("a quarantined client leaves the socket open and sends nothing",
           recv(blocked, hello, sizeof hello, MSG_DONTWAIT) < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
           !client.wants_write());
        close(blocked);
        client.poll(3);
        client.poll(60000);
        const int restored = accept_waiting();
        ok("client reconnects after the renderer releases the guard", restored >= 0);
        if (restored >= 0) {
            ok("fresh hello and target verification",
               send_event(restored, R"({"ev":"hello","backend":"id7","targets":"map:1088x480"})") &&
               send_event(restored, R"({"ev":"target","target":"map","state":"waiting","reason":"map slot busy","rendering":"checking","retry_in_ms":1500})"));
            client.poll(60001);
            auto timing = client.target_timing.find("map");
            ok("the new session clears quarantine and keeps target evidence",
               client.connected() && client.quarantine_reason().empty() && timing != client.target_timing.end() &&
               timing->second.rendering == "checking" && timing->second.retry_in_ms == "1500");
            ok("older renderer sends target state without verification",
               send_event(restored, R"({"ev":"target","target":"map","state":"shown"})"));
            client.poll(60002);
            timing = client.target_timing.find("map");
            ok("a target event without verification drops the previous sample",
               timing != client.target_timing.end() && timing->second.rendering.empty() &&
                   timing->second.retry_in_ms.empty());
            close(restored);
        }
    }
    close(listener);
    unlink(path.c_str());
}

/* Run the FULLMAP client against a separately built official host_service.
 * The ordinary suite above uses the vendored renderer and inspects its
 * graphs directly. This checks the same client over the public socket. */
static void official_renderer_contract(const std::string &socket)
{
    const auto until = [](int64_t timeout, const auto &step, const auto &ready) {
        const int64_t end = cld::now_ms() + timeout;
        do {
            step(cld::now_ms());
            if (ready())
                return true;
            ::poll(nullptr, 0, 10);
        } while (cld::now_ms() < end);
        return false;
    };
    cr::Client observer("fullmap-contract", socket);
    const bool host = until(2500, [&](int64_t now) { observer.poll(now); },
                            [&] { return observer.connected(); }) && observer.backend == "host";
    ok("official renderer: the socket belongs to a host test backend", host);
    if (!host)
        return;

    FeedConfig config;
    config.socket = socket;
    config.target = "panel";
    config.video.w = 1632;
    config.video.h = 608;
    config.guide_hold = false;
    std::string err;
    const bool prepared = config.fullview.load_profile("vehicles/ID7.conf", &err) &&
                          config.fullview.set_mode("panel-soft", &err) &&
                          config.fullview.set_panel_scale_pct(120, &err);
    ok("official renderer: load ID7 Soft edge at 120%", prepared);
    if (!prepared)
        return;
    config.fullview.set_speed_limit_shade(true);
    const auto presented = [](const MapFeed *feed, const char *target) {
        if (!feed)
            return false;
        const auto info = feed->presentation();
        return info.target == target && info.layer_state == "shown" && info.frame_submitted;
    };

    for (const auto renderer : {Id7PanelRenderer::Default, Id7PanelRenderer::Compatibility, Id7PanelRenderer::AuraMap}) {
        config.id7_panel_renderer = renderer;
        MapFeeds feeds(config, true, true, 10);
        feeds.set_stream(true, false, Picture::Shown);
        std::vector<uint8_t> frame(config.video.w * config.video.h * 3 / 2, 128);
        feeds.offer(&frame, 1, cld::now_ms());

        TurnViewYield yield(true);
        cr::Client camera("iteriodev-turnview", socket);
        unsigned snapshot = 0;
        std::string report;
        observer.on_status = [&](const std::string &text) {
            report = text;
            yield.observe(text, std::to_string(++snapshot), cld::now_ms());
        };
        int64_t next = 0;
        uint64_t frame_id = 1;
        bool cluster_enabled = true;
        const auto step = [&](int64_t now) {
            observer.poll(now);
            camera.poll(now);
            if (cluster_enabled != yield.cluster_enabled()) {
                cluster_enabled = yield.cluster_enabled();
                feeds.set_cluster(cluster_enabled);
            }
            if (now >= next) {
                next = now + 100;
                observer.request_status();
                feeds.repeat(++frame_id, now);
            }
            feeds.poll(now);
        };
        const auto panel_and_hud = [&] {
            return feeds.cluster() && feeds.cluster()->id7_panel_layer() &&
                   presented(feeds.cluster(), "panel") && presented(feeds.hud_feed(), "hud");
        };
        const char *name = renderer == Id7PanelRenderer::Default ? "Normal" :
            renderer == Id7PanelRenderer::Compatibility ? "previous shaders" : "no bitmap mask";
        const bool showing = until(7500, step, panel_and_hud);
        ok((std::string("official renderer: panel and HUD show with ") + name).c_str(), showing);
        if (showing && renderer == Id7PanelRenderer::AuraMap) {
            const uint32_t hud_layer = feeds.hud_feed()->presentation().layer;
            const auto same_hud = [&] {
                return presented(feeds.hud_feed(), "hud") &&
                       feeds.hud_feed()->presentation().layer == hud_layer;
            };
            cr::LayerOptions overlay;
            overlay.target = "panel";
            overlay.w = overlay.h = 16;
            overlay.exclusive = true;
            overlay.z = 100;
            cr::ImageOptions image;
            image.w = image.h = 16;
            const uint32_t ref = camera.image(overlay, image);
            const std::vector<uint8_t> pixels(16 * 16 * 4, 255);
            const bool sent = ref && camera.pixels(ref, {}, pixels.data(), pixels.size());
            ok("official renderer: Turn View yields the cluster and leaves the HUD running",
               sent && until(5000, step, [&] { return yield.paused() && !feeds.cluster() && same_hud(); }));
            camera.drop(ref);
            ok("official renderer: the panel resumes after Turn View with the same HUD layer",
               until(7500, step, [&] { return !yield.paused() && panel_and_hud() && same_hud(); }));
            const bool locked = feeds.update_panel_access(Dcsm2Link::Lost, true);
            feeds.update_panel_access(Dcsm2Link::Ready, true);
            const unsigned last_snapshot = snapshot;
            ok("official renderer: loss protection releases both layers and link recovery leaves fullscreen locked",
               locked && until(3000, step, [&] {
                   return snapshot > last_snapshot && feeds.panel_access() == PanelAccess::Locked &&
                          !feeds.cluster() && !feeds.hud_feed() &&
                          report.find(" of fullmap-map on ") == std::string::npos;
               }));
        }
        observer.on_status = {};
    }
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc == 3 && std::string(argv[1]) == "--renderer-socket") {
        official_renderer_contract(argv[2]);
        return failures ? 1 : 0;
    }
    if (argc != 1) {
        std::fprintf(stderr, "Usage: %s [--renderer-socket HOST_SERVICE_SOCKET]\n", argv[0]);
        return 2;
    }
    shared_renderer_lifecycle();
    hosting();
    Rig r;
    r.pump(100);
    const crs::Layer *l = r.map_layer();
    ok("connected: one contending content layer on the map target, covering the 1088x480 slot",
       l && l->target() == 0 && l->params.contend && l->params.klass == crs::Klass::Content && l->params.rect.x == 0 &&
           l->params.rect.y == 0 && l->params.rect.w == 1088 && l->params.rect.h == 480);
    ok("no frame yet: idle, and the slot is not asked for", r.st().state == "idle" && r.port.requests == 0);

    const std::vector<uint8_t> f1 = atlas(1);
    r.pump(20, &f1);
    ok("the first frame asks for the slot: starting", r.st().state == "starting" && r.port.requests == 1);
    r.pump(1100, &f1);
    crs::FakeGraph *g = r.gpu.graph("map");
    bool drawn = false;
    if (g)
        for (const auto &kv : g->shown.buffers)
            drawn = drawn || (kv.second.f == crs::TexFormat::R8 && kv.second.px == f1);
    ok("granted: showing, with the decoded frame in the slot's scene",
       r.st().state == "showing" && drawn && r.st().page.find("Waze map — ") == 0);
    ok("the status line counts the frames handed over", r.st().page.find("15 frames/s") != std::string::npos);
    const std::string lost = "Stream lost";   /* until the layer stalls */
    ok("showing carries the stream's reason", r.feed->status("decode", lost).state == "showing" &&
                                                  r.feed->status("decode", lost).reason == lost &&
                                                  r.feed->status("decode", lost).stream_reason);

    r.port.steal(r.sc.targets[0]);
    r.pump(20, &f1);
    ok("the stock map takes the slot: starting, with that reason",
       r.st().state == "starting" && r.st().reason == "the stock map holds the slot");
    r.pump(2200, &f1);
    const crs::SlotInfo *ours = r.port.row(0x100, 0x010004f0), *stock = r.port.row(0x100, 0x01000101);
    ok("the map contends: it takes the stock map over and is shown, the stock map parked behind it",
       r.st().state == "showing" && r.port.requests == 2 && r.port.taken_over.size() == 1 &&
           r.port.taken_over[0] == 0x01000101 && ours && ours->map_status == 1 && stock && stock->map_status == 3);

    /* Many frames between two writes: only the newest is drawn. */
    const std::vector<uint8_t> f2 = atlas(2), f3 = atlas(3);
    std::vector<uint8_t> b2 = f2, b3 = f3;
    r.feed->offer(&b2, 2, r.now);
    r.feed->offer(&b3, 3, r.now);
    ok("a frame is taken without a copy: an earlier frame's buffer comes back for each, the last sent kept",
       b2.size() == f2.size() && b3.size() == f3.size() && b2 == f1 && b3 == f1);
    r.pump(200);
    g = r.gpu.graph("map");
    bool newest = false, stale = false;
    for (const auto &kv : g->shown.buffers)
        if (kv.second.f == crs::TexFormat::R8) {
            newest = newest || kv.second.px == f3;
            stale = stale || kv.second.px == f2;
        }
    ok("frames faster than the writes: the newest is drawn", newest && !stale);

    ok("an unknown target is refused", !r.feed->set_target("cockpit"));
    ok("a control start moves the map to the whole panel", r.feed->set_target("panel"));
    r.pump(1200, &f3);
    l = r.map_layer();
    ok("centred in the 1920x720 panel at 416,120, showing",
       l && l->target() == 1 && l->params.rect.x == 416 && l->params.rect.y == 120 && l->params.rect.w == 1088 &&
           r.st().state == "showing" && r.st().target == "panel");
    r.pump(1600);
    ok("the map target, no longer wanted, is released after its linger",
       r.port.releases >= 1 && !r.port.row(0x100, 0x010004f0));
    r.feed->set_target("sail");
    r.pump(1200, &f3);
    ok("sail is the map slot", r.map_layer() && r.map_layer()->target() == 0 && r.st().state == "showing");

    const int releases = r.port.releases;
    r.pump(6100);
    ok("frames stop: idle after stall_ms", r.st().state == "idle");
    const std::string waiting = "Stream lost";
    ok("idle while the stream is live carries the stream's reason", r.feed->status("decode", waiting).reason == waiting);
    r.pump(2000);   /* the fade out, then the linger */
    ok("and the slot is released after the linger",
       r.port.releases > releases && !r.port.row(0x100, 0x010004f0));

    r.svc.reset();
    r.pump(100);
    ok("the renderer gone: starting while it may be starting", r.st().state == "starting" &&
                                                               r.st().reason == "waiting for the cluster renderer");
    r.pump(15000);
    ok("still gone 15 s on: an error the app shows", r.st().state == "error" &&
                                                     r.st().reason == "cluster renderer not reachable");
    r.start();
    r.pump(3000, &f1);
    ok("it comes back: the map layer made again, showing with the next frames",
       r.map_layer() && r.st().state == "showing");

    /* the governor counts evidence seen while writes go */
    r.svc->compositor().governor().activity(r.now);
    r.svc->compositor().governor().evidence(crs::Evidence::LinkStall, r.now);
    r.svc->compositor().governor().evidence(crs::Evidence::LinkStall, r.now);
    r.pump(100, &f1);
    ok("a lowered shared upload cap shows on the status line",
       r.st().page.find("upload cap 5000 KB/s") != std::string::npos);
    ok("the status carries the cap and why",
       r.st().upload_cap_kb == 5000 && r.st().upload_reason.find("lowered from 5500 KB/s") == 0 &&
           r.st().upload_reason.find("heartbeat replies silent") != std::string::npos);
    /* A minute of healthy upload raises it back to the ceiling, which the
     * status line leaves out. */
    for (int s = 0; s < 62; s++) {
        r.svc->compositor().governor().activity(r.now);
        r.pump(1000, &f1);
    }
    ok("back at the ceiling after healthy upload: the cap leaves the status line, its reason stays",
       r.st().upload_cap_kb == 5500 && r.st().page.find("upload cap") == std::string::npos &&
           r.st().upload_reason.find("raised from 5000 KB/s") == 0);
    /* the stream's liveness drives the layer, whatever the frames do */
    const int before = r.port.releases;
    r.feed->set_stream(false, false, Picture::Shown);
    r.pump(2000, &f1);   /* the fade out, then the linger */
    stock = r.port.row(0x100, 0x01000101);
    ok("the stream not live: the layer hidden, idle, and the slot released, the parked stock map shown",
       r.map_layer() && !r.map_layer()->params.visible && r.st().state == "idle" && r.port.releases > before &&
           !r.port.row(0x100, 0x010004f0) && stock && stock->map_status == 1);
    ok("and no stream reason", r.feed->status("decode", waiting).reason.empty());
    r.feed->set_stream(true, false, Picture::Shown);
    r.pump(1200, &f1);
    ok("live again: visible and showing with the frames", r.map_layer()->params.visible && r.st().state == "showing");
    r.feed->set_stream(true, true, Picture::Blank);
    r.pump(100, &f1);
    ok("frozen: hidden, and the status says why",
       !r.map_layer()->params.visible && r.st().state == "frozen" && r.st().reason == "the phone's cluster stream froze");
    r.feed->set_stream(true, false, Picture::Shown);
    r.pump(1200, &f1);
    ok("no longer frozen: shown again", r.map_layer()->params.visible && r.st().state == "showing");

    Rig h;
    h.feed->set_stream(false, false, Picture::None);
    h.svc.reset();
    h.start();
    h.pump(3000, &f1);
    ok("a layer made while the stream is not live is hidden: idle, the slot not asked for",
       h.map_layer() && !h.map_layer()->params.visible && h.st().state == "idle" && h.port.requests == 0);

    /* The stream's own pictures, from a stream start with the stock map up. */
    std::vector<uint8_t> black(1088 * 720, 128);
    std::fill(black.begin(), black.begin() + 1088 * 480, 16);
    Rig b(true, 60000);
    b.port.stock_map(0x100, 0x01000101);
    b.pump(100);
    ok("blank start: live, no frame yet: idle, no reason, the slot not asked for",
       b.st().state == "idle" && b.st().reason.empty() && b.port.requests == 0);
    b.pump(2000, &black, 20);   /* the car's start: about 100 blank frames in 2 s */
    b.pump(60000);              /* then a pause */
    const crs::SlotInfo *stock_b = b.port.row(0x100, 0x01000101);
    ok("blank start: the burst and a minute's pause never ask for the slot; the stock map stays",
       b.port.requests == 0 && !b.port.row(0x100, 0x010004f0) && stock_b && stock_b->map_status == 1 &&
           b.map_layer() && !b.map_layer()->params.visible);
    ok("blank start: idle, and the app told it waits for the phone's map",
       b.st().state == "idle" && b.st().reason == MapFeed::kWaiting && !b.st().stream_reason &&
           b.st().reason == "Waiting for the phone's map");
    ok("blank start: a lost stream's reason comes first",
       b.feed->status("decode", lost).reason == lost && b.feed->status("decode", lost).stream_reason);
    b.pump(5, &f1);   /* one non-blank frame, then nothing */
    b.pump(1500);
    g = b.gpu.graph("map");
    drawn = false;
    if (g)
        for (const auto &kv : g->shown.buffers)
            drawn = drawn || (kv.second.f == crs::TexFormat::R8 && kv.second.px == f1);
    stock_b = b.port.row(0x100, 0x01000101);
    ok("first picture: the slot asked for once, the stock map taken over, that frame shown",
       b.st().state == "showing" && drawn && b.port.requests == 1 && b.port.taken_over.size() == 1 && stock_b &&
           stock_b->map_status == 3);
    for (int spell = 0; spell < 6; spell++) {
        b.pump(9000, &black, 1000);   /* a blank frame a second for 9 s */
        b.pump(5, &f1);
    }
    ok("blank spells of 9 s between pictures: showing throughout, the slot not asked for again",
       b.st().state == "showing" && b.port.requests == 1 && b.map_layer()->params.visible);
    const int rel_b = b.port.releases;
    b.pump(5, &black);   /* one blank frame, then nothing */
    b.pump(9900);
    ok("one blank frame, then nothing: the map stays until blank_ms",
       b.st().state == "showing" && b.port.releases == rel_b);
    b.pump(2500);   /* blank_ms, then the fade out and the linger */
    stock_b = b.port.row(0x100, 0x01000101);
    ok("blank for blank_ms: hidden, the slot given back, the stock map shown, the app told it waits for the phone's map",
       !b.map_layer()->params.visible && b.port.releases > rel_b && !b.port.row(0x100, 0x010004f0) && stock_b &&
           stock_b->map_status == 1 && b.st().state == "idle" && b.st().reason == MapFeed::kWaiting);
    b.pump(5, &f1);
    b.pump(1500);
    ok("the next picture takes the slot again", b.st().state == "showing" && b.port.requests == 2);

    Rig fz(true, 60000);
    fz.port.stock_map(0x100, 0x01000101);
    fz.pump(31000, &black, 65);   /* blank at 15 fps from the start */
    ok("blank at full rate from the start: frozen after 30 s, the slot never asked for",
       fz.st().state == "frozen" && fz.port.requests == 0 && !fz.map_layer()->params.visible);

    Rig lf(true, 60000);
    lf.live_stall_ms = 6000;
    lf.port.stock_map(0x100, 0x01000101);
    lf.pump(100);
    bool every = true;
    for (int k = 0; k < 3; k++) {
        lf.pump(5, &f1);   /* one frame, then nothing for 10 s */
        lf.pump(1500);
        every = every && lf.st().state == "showing" && lf.map_layer()->params.visible;
        lf.pump(8500);
        every = every && lf.st().state == "idle";
    }
    ok("live through a recent frame: a static map's frame every 10 s is shown each time it makes the stream live",
       every && lf.port.requests == 3);

    Rig nl(true, 60000);
    nl.port.stock_map(0x100, 0x01000101);
    nl.pump(1500, &f1);
    ok("reconnect: the first stream shows", nl.st().state == "showing" && nl.port.requests == 1);
    uint64_t seq = 0;
    std::vector<std::string> lines;
    cld::log_lines_since(&seq, &lines);
    lines.clear();
    nl.live = false;   /* the connection ends */
    nl.pump(2000);
    nl.pump(5, &f1);   /* the ended stream's last frame, still on its way */
    nl.pump(200, &black, 20);
    nl.pump(3500);
    nl.live = true;   /* the next connection */
    nl.pump(1500);
    const crs::SlotInfo *stock_nl = nl.port.row(0x100, 0x01000101);
    ok("reconnect: a frame decoded after the end, the next stream live seconds later: idle, hidden, the stock map shown",
       nl.st().state == "idle" && nl.st().reason.empty() && !nl.map_layer()->params.visible &&
           nl.port.requests == 1 && stock_nl && stock_nl->map_status == 1);
    cld::log_lines_since(&seq, &lines);
    int not_live = 0;
    for (const std::string &line : lines)
        not_live += line.find("cluster stream is not live") != std::string::npos;
    ok("reconnect: the stream ending is logged once, whatever frames still come", not_live == 1);
    nl.live = false;
    nl.pump(2000);
    nl.pump(5, &f1);
    nl.pump(500);
    nl.live = true;   /* a new stream's first frame, decoded before its connection is read */
    nl.pump(1500);
    ok("reconnect: a frame decoded just before the stream is live takes the slot",
       nl.st().state == "showing" && nl.port.requests == 2);

    StatusLog sl;
    FeedStatus a;
    a.state = "showing";
    a.target = "map";
    a.page = "Waze map — 15 frames/s";
    int64_t t = 1000000;
    ok("status log: the first status", sl.due(a, t));
    a.page = "Waze map — 14 frames/s";
    a.upload_cap_kb = 5500;
    a.upload_reason = "slow flushes";
    ok("status log: not for the page or the upload cap", !sl.due(a, t));
    a.reason = "Stream lost";
    a.stream_reason = true;
    ok("status log: the stream's reason", sl.due(a, t));
    a.reason.clear();
    a.stream_reason = false;
    ok("status log: the stream whole again within 10 s waits", !sl.due(a, t + 2000));
    a.reason = "Stream lost";
    a.stream_reason = true;
    ok("status log: so does its next loss; the logged reason is the same, nothing to log",
       !sl.due(a, t + 4000) && !sl.due(a, t + 10000));
    a.reason.clear();
    a.stream_reason = false;
    ok("status log: a change still standing 10 s after the last such line is logged",
       !sl.due(a, t + 9000) && sl.due(a, t + 10500));
    a.state = "idle";
    a.reason = "Stream lost";
    a.stream_reason = true;
    ok("status log: a state change is logged at once, with its reason", sl.due(a, t + 11000));
    a.state = "starting";
    a.reason = "the stock map holds the slot";
    a.stream_reason = false;
    ok("status log: a state and reason", sl.due(a, t + 11100));
    ok("status log: the same again is not", !sl.due(a, t + 11200));
    a.reason = "another app holds the slot";
    ok("status log: a reason of the feed's own alone, at once", sl.due(a, t + 11300));
    a.target = "panel";
    ok("status log: a target alone", sl.due(a, t + 11400));

    guide_hold();
    show_off();
    only_what_is_needed();
    road_band();
    band_budget();
    band_subrect();
    info_pods();
    hud_trip_card();
    panel_hud_cards_only_and_bc();
    id7_guidance_visibility_and_crop();
    id7_panel_renderers();
    mask_window();
    {   /* (its own scope: the names of the rest of main) */
    /* ---- MapFeeds: the cluster, and the HUD's copy when it is on ---- */
    Rig b(false, 6000, false, true, true);
    b.feed.reset();   /* the rig's single feed is not used here */
    b.sc.targets[2].share = true;
    b.start();
    FeedConfig bfc;
    bfc.socket = b.path;
    bfc.video.level_bits = 0;
    MapFeeds feeds(bfc, true, false, 10);
    feeds.set_stream(true, false, Picture::Shown);
    std::vector<uint8_t> bspare, boffered;
    bool hud_asked = false;
    /* vary: each frame differs from the one before (a moving map); a frame
     * the same as the last offered goes as a repeat, as the producer hands
     * it over */
    const auto bpump = [&](int64_t ms, const std::vector<uint8_t> *frame, bool vary = false) {
        for (int64_t t = 0; t < ms; t += 5) {
            b.now += 5;
            if (frame && t % 65 == 0) {
                bspare.assign(frame->begin(), frame->end());
                if (vary)
                    bspare[(size_t)(t / 65) % 1088] ^= 0x80;
                if (bspare == boffered) {
                    feeds.repeat((uint64_t)b.now, b.now);
                } else {
                    boffered = bspare;
                    feeds.offer(&bspare, (uint64_t)b.now, b.now);
                }
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = b.svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                b.port.tick(b.now);
                b.svc->after_poll(fds, first, b.now);
                const bool pending = (feeds.cluster() && feeds.cluster()->wants_write()) || (feeds.hud_feed() && feeds.hud_feed()->wants_write());
                const bool scaling = hud_scaling(feeds, b.now);
                if (scaling)
                    usleep(1000);
                feeds.poll(b.now);
                hud_asked = hud_asked || b.svc->slots().requested(2);
                if (round > 0 && n <= 0 && !pending && !scaling)
                    break;
            }
        }
    };
    const auto layer_on = [&](int target) -> const crs::Layer * {
        for (const crs::Layer *x : b.svc->compositor().layers())
            if (x->target() == target)
                return x;
        return nullptr;
    };
    const auto shown_r8 = [&](const char *target, const std::vector<uint8_t> &px) {
        crs::FakeGraph *g = b.gpu.graph(target);
        bool on = false;
        if (g)
            for (const auto &kv : g->shown.buffers)
                on = on || (kv.second.f == crs::TexFormat::R8 && kv.second.px == px);
        return on;
    };
    b.port.grant_ms = 3000;
    bpump(1500, &f1);
    ok("map frame sent while the cluster waits for the scene",
       feeds.status("decode").waiting_for_display && feeds.cluster()->presentation().frame_submitted);
    bpump(3000, &f1);
    ok("HUD off (the default): the map on the cluster, no HUD feed, layer or request",
       layer_on(0) && shown_r8("map", f1) && !feeds.hud_feed() && !layer_on(2) && !hud_asked &&
           feeds.status("decode").state == "showing" && !feeds.status("decode").waiting_for_display &&
           feeds.status("decode").hud_state == "off" && !feeds.status("decode").hud);
    ok("HUD off: no hud scene ever published", !b.gpu.graph("hud"));

    feeds.set_hud(true);
    bpump(1500, &f1);
    ok("HUD scene waiting is reported independently of the shown cluster map",
       feeds.status("decode").state == "showing" && feeds.status("decode").hud_waiting_for_display &&
           feeds.hud_feed()->presentation().frame_submitted);
    bpump(3000, &f1);
    b.port.grant_ms = 50;
    /* the HUD shows the map smaller: its frame is scaled on the head unit */
    AtlasScaler ref;
    std::vector<uint8_t> f1_hud;
    ref.configure(1088, 480, 452, 200, 2);   /* FeedConfig::scaled_level_bits */
    ref.set_corner_radius(200 / 12);         /* FeedConfig::hud_round_corners */
    ref.set_black_background(true);          /* FeedConfig::hud_black_background */
    ref.scale(f1.data(), &f1_hud);
    const crs::Layer *bh = layer_on(2);
    ok("HUD on: a layer on each target, the frame on the cluster whole and on the HUD scaled to 452x200, showing",
       layer_on(0) && bh && shown_r8("map", f1) && shown_r8("hud", f1_hud) && feeds.status("decode").state == "showing" &&
           feeds.status("decode").hud_state == "showing" && !feeds.status("decode").hud_waiting_for_display &&
           feeds.status("decode").target == "map");
    ok("HUD on: its map fitted inside its 800x480 scene",
       bh && bh->params.rect.w <= 800 && bh->params.rect.h <= 480 && bh->params.rect.x + bh->params.rect.w <= 800);
    {
        const uint64_t before = feeds.hud_feed()->scaled_frames();
        bpump(2000, &f2, true);
        const uint64_t scaled = feeds.hud_feed()->scaled_frames() - before;
        char name[160];
        std::snprintf(name, sizeof name, "HUD on: at most 10 frames a second while the cluster takes 15 (%llu in 2 s)",
                      (unsigned long long)scaled);
        ok(name, scaled >= 15 && scaled <= 21);
        /* one more frame right after a HUD frame went, then none: it is not
         * due yet, and still reaches the HUD */
        const auto hud_px = [&]() {
            crs::FakeGraph *g = b.gpu.graph("hud");
            std::vector<uint8_t> px;
            if (g)
                for (const auto &kv : g->shown.buffers)
                    if (kv.second.f == crs::TexFormat::R8)
                        px = kv.second.px;
            return px;
        };
        const std::vector<uint8_t> before_last = hud_px(), f3 = atlas(3);
        bspare.assign(f3.begin(), f3.end());
        boffered = f3;
        feeds.offer(&bspare, (uint64_t)b.now, b.now);
        bpump(600, nullptr);
        ok("HUD on: the newest frame, offered between two HUD frames, reaches the HUD once the stream stops",
           shown_r8("map", f3) && !before_last.empty() && hud_px() != before_last);
        const uint64_t still_from = feeds.hud_feed()->scaled_frames();
        bpump(8000, &f3);   /* past the layers' stall_ms (6 s) */
        const crs::Layer *hs = layer_on(2);
        std::string why;
        ok("HUD on, a still map: the same frame not scaled again, the HUD layer kept fed past its stall time",
           feeds.hud_feed()->scaled_frames() == still_from && shown_r8("map", f3) && hs &&
               b.svc->compositor().state(hs->id(), &why) == crs::LayerState::Shown &&
               feeds.status("decode").hud_state == "showing");
    }

    ok("start: the HUD alone is no cluster target", !feeds.set_target("hud") && feeds.cluster()->target() == "map");
    ok("start: panel keeps the HUD's feed", feeds.set_target("panel") && feeds.hud_feed());
    bpump(2500, &f2);
    ok("on panel: the panel and the HUD both shown, each with the map",
       layer_on(1) && layer_on(2) && shown_r8("panel", f2) && feeds.status("decode").hud_state == "showing" &&
           b.svc->slots().status(1).state == crs::TargetState::Shown &&
           b.svc->slots().status(2).state == crs::TargetState::Shown);
    ok("start: back on map, the HUD's feed kept", feeds.set_target("map") && feeds.hud_feed());
    bpump(2500, &f2);

    /* ---- the HUD map's size ---- */
    const crs::Layer *hl = layer_on(2);
    const unsigned default_w = hl ? hl->params.rect.w : 0;
    ok("the default HUD map is the kit's fitted box, narrower than the HUD", hl && default_w > 0 && default_w < 800);
    feeds.set_hud_width(100);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("100 %: held to the widest, 85 % (680x300), the picture's shape kept, centred",
       hl && hl->params.rect.w == 680 && hl->params.rect.h == 300 && hl->params.rect.x == 60 && hl->params.rect.y == 90 &&
           feeds.status("decode").hud_width_pct == 85);
    feeds.set_hud_width(40);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("40 %: resized live, centred", hl && hl->params.rect.w == 320 && hl->params.rect.h == 140 &&
                                      hl->params.rect.x == 240 && hl->params.rect.y == 169);
    /* the frame goes at the size it is shown: 320x140, 67,200 B instead of 783,360 */
    crs::FakeGraph *g40 = b.gpu.graph("hud");
    bool small = false;
    if (g40)
        for (const auto &kv : g40->shown.buffers)
            small = small || (kv.second.f == crs::TexFormat::R8 && kv.second.px.size() == 320u * 210);
    ok("40 %: the HUD's texture is the scaled frame, 320x140 (67,200 B)", small);
    ok("the size leaves the cluster's map alone", layer_on(0) && layer_on(0)->params.rect.w == 1088);
    feeds.set_hud(false);
    bpump(2500, &f2);
    ok("HUD off again: its layer gone, the cluster's map as it was", !layer_on(2) && layer_on(0) && shown_r8("map", f2));
    feeds.set_hud(true);
    bpump(2500, &f2);
    ok("a HUD feed made later takes the size", layer_on(2) && layer_on(2)->params.rect.w == 320);
    feeds.set_hud_width(0);
    bpump(300, &f2);
    ok("0: back to the default box", layer_on(2) && layer_on(2)->params.rect.w == default_w);

    /* ---- where the HUD map is ---- */
    feeds.set_hud_width(40);
    bpump(300, &f2);
    const crs::Layer *at40 = layer_on(2);
    const uint32_t ref40 = at40 ? at40->id() : 0;
    feeds.set_hud_offset(100, -50);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("moved: 100 right, 50 up from the centre (240,169 -> 340,119)", hl && hl->params.rect.x == 340 && hl->params.rect.y == 119 &&
                                                                          hl->params.rect.w == 320 && hl->params.rect.h == 140);
    ok("moved: the same layer, only its place changed (no new texture)", hl && hl->id() == ref40);
    ok("moved: the status carries the offset", feeds.status("decode").hud_offset_x == 100 && feeds.status("decode").hud_offset_y == -50);
    feeds.set_hud_offset(800, 800);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("moved too far: held inside the HUD (its bottom right corner)",
       hl && hl->params.rect.x + hl->params.rect.w == 800 && hl->params.rect.y + hl->params.rect.h >= 479 && hl->params.rect.y + hl->params.rect.h <= 480);
    ok("moved too far: the offset reported as far as it goes (240,170 for 320x140)",
       feeds.status("decode").hud_offset_x == 240 && feeds.status("decode").hud_offset_y == 170);
    feeds.set_hud_offset(-800, -800);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("moved too far the other way: the top left corner", hl && hl->params.rect.x == 0 && hl->params.rect.y == 0);
    feeds.set_hud_offset(-30, 20);
    feeds.set_hud_width(60);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("resized while moved: the new size, still moved (60 %: 480x211 centred at 160,134, so 130,154)",
       hl && hl->params.rect.w == 480 && hl->params.rect.x == 130 && hl->params.rect.y == 154);
    feeds.set_hud_offset(200, 0);
    feeds.set_hud_width(85);
    bpump(300, &f2);
    feeds.set_hud_width(40);
    bpump(300, &f2);
    hl = layer_on(2);
    ok("moved, made larger (held to 60 px) and smaller again: back where it was asked (240+200 = 440)",
       hl && hl->params.rect.x == 440 && feeds.status("decode").hud_offset_x == 200);
    feeds.set_hud_offset(-30, 20);
    feeds.set_hud_width(60);
    bpump(300, &f2);
    ok("the offset leaves the cluster's map alone", layer_on(0) && layer_on(0)->params.rect.x == 0 && layer_on(0)->params.rect.y == 0);
    feeds.set_hud_offset(0, 0);
    feeds.set_hud_width(0);

    /* ---- the HUD map over BMW's pop-ups ---- */
    bpump(300, &f2);
    ok("by default the HUD map gives way (its layer's yield 1)",
       layer_on(2) && layer_on(2)->params.yield && !feeds.status("decode").hud_keep_shown);
    b.port.stock_map(0x322, 0x01000251);   /* the media source list on the HUD */
    bpump(300, &f2);
    ok("by default: a list on the HUD releases the HUD map",
       b.svc->slots().status(2).state == crs::TargetState::Waiting);
    const uint32_t yield_ref = layer_on(2) ? layer_on(2)->id() : 0;
    feeds.set_hud_keep_shown(true);
    bpump(2500, &f2);
    ok("kept shown: the same layer with yield 0, shown over the list, the status says so",
       layer_on(2) && layer_on(2)->id() == yield_ref && !layer_on(2)->params.yield &&
           b.svc->slots().status(2).state == crs::TargetState::Shown && feeds.status("decode").hud_keep_shown);
    ok("kept shown: the cluster's map layer untouched", layer_on(0) && layer_on(0)->params.yield);
    feeds.set_hud(false);
    bpump(2500, &f2);
    feeds.set_hud(true);
    bpump(2500, &f2);
    ok("a HUD feed made later keeps it shown", layer_on(2) && !layer_on(2)->params.yield &&
                                                 b.svc->slots().status(2).state == crs::TargetState::Shown);
    feeds.set_hud_keep_shown(false);
    bpump(300, &f2);
    ok("giving way again: released for the list", layer_on(2) && layer_on(2)->params.yield &&
                                                     b.svc->slots().status(2).state == crs::TargetState::Waiting);
    b.port.stock_unmap(0x322, 0x01000251);
    bpump(2500, &f2);
    ok("the list gone: the HUD map shown again", b.svc->slots().status(2).state == crs::TargetState::Shown);

    /* ---- where the map shows: the cluster, the HUD, both, neither ---- */
    {
        const std::vector<uint8_t> f4 = atlas(4), f5 = atlas(5);
        feeds.set_cluster(false);
        bool map_asked = false;
        for (int k = 0; k < 100; k++) {   /* the map's linger (1.5 s) and fade first */
            bpump(50, &f4, true);
            map_asked = map_asked || (k > 50 && b.svc->slots().requested(0));
        }
        FeedStatus st = feeds.status("decode");
        ok("the HUD alone: no cluster feed or map layer, the map target let go, the HUD showing, status off/on",
           !feeds.cluster() && !layer_on(0) && !map_asked && layer_on(2) && feeds.wants_frames() && st.state == "off" &&
               !st.cluster && st.hud && st.hud_state == "showing");
        const uint64_t alone_from = feeds.hud_feed()->scaled_frames();
        bpump(2000, &f4, true);
        const uint64_t alone = feeds.hud_feed()->scaled_frames() - alone_from;
        char name[160];
        std::snprintf(name, sizeof name, "the HUD alone: its frames taken without a copy, at most 10 a second (%llu in 2 s)",
                      (unsigned long long)alone);
        ok(name, alone >= 15 && alone <= 21);
        feeds.set_hud(false);
        bpump(2500, &f4, true);
        st = feeds.status("decode");
        ok("neither: no feed, no layer, no frames wanted, status off/off",
           !feeds.cluster() && !feeds.hud_feed() && !layer_on(0) && !layer_on(2) && !feeds.wants_frames() &&
               st.state == "off" && st.hud_state == "off" && !st.cluster && !st.hud);
        bspare.assign(f4.begin(), f4.end());
        feeds.offer(&bspare, 1, b.now);
        ok("neither: an offered frame goes nowhere", !layer_on(0) && !layer_on(2));
        feeds.set_cluster(true);
        bpump(1500, &f5);
        ok("the cluster on again: its layer back, the next frame shown, the HUD still off",
           layer_on(0) && shown_r8("map", f5) && !layer_on(2) && feeds.status("decode").state == "showing" &&
               feeds.wants_frames());
        feeds.set_hud(true);
        bpump(1500, &f5);
        ok("both again: the HUD's layer back beside the cluster's", layer_on(0) && layer_on(2) &&
                                                                     feeds.status("decode").hud_state == "showing");
        feeds.set_cluster(false);
        feeds.set_cluster(true);
        bpump(1500, &f5);
        ok("the cluster off and on with the HUD on: both shown, the HUD kept", layer_on(0) && layer_on(2) && shown_r8("map", f5));
    }

    /* ---- repeats: a still map costs nothing on either target ---- */
    {
        /* frames whole, and every frame the renderer counted (whole, repeats
         * and the frames they superseded) */
        const auto counted = [&](int target, unsigned long long *whole) {
            unsigned long long n[4] = {};
            if (const crs::Layer *l = layer_on(target))
                std::sscanf(l->stats().c_str(), "%llu sent, %llu unchanged, %llu within threshold, %llu superseded",
                            &n[0], &n[1], &n[2], &n[3]);
            *whole = n[0];
            return n[0] + n[1] + n[2] + n[3];
        };
        const auto shown = [&](int target) {
            const crs::Layer *l = layer_on(target);
            std::string why;
            return l && b.svc->compositor().state(l->id(), &why) == crs::LayerState::Shown;
        };
        const auto hud_r8 = [&]() {
            std::vector<uint8_t> px;
            if (crs::FakeGraph *g = b.gpu.graph("hud"))
                for (const auto &kv : g->shown.buffers)
                    if (kv.second.f == crs::TexFormat::R8)
                        px = kv.second.px;
            return px;
        };
        const std::vector<uint8_t> f6 = atlas(6), f7 = atlas(7);
        bpump(1500, &f6);
        unsigned long long cw0, hw0;
        const unsigned long long c0 = counted(0, &cw0), h0 = counted(2, &hw0);
        const uint64_t s0 = feeds.hud_feed()->scaled_frames();
        const std::vector<uint8_t> still_hud = hud_r8();
        bpump(8000, &f6);   /* repeats only, past the layers' stall_ms (6 s) */
        unsigned long long cw1, hw1;
        const unsigned long long c1 = counted(0, &cw1), h1 = counted(2, &hw1);
        const uint64_t s1 = feeds.hud_feed()->scaled_frames();
        char name[200];
        std::snprintf(name, sizeof name,
                      "both, a still map: repeats keep both layers shown past stall_ms, no frame whole and none scaled "
                      "(cluster %llu, HUD %llu counted in 8 s)",
                      c1 - c0, h1 - h0);
        ok(name, cw1 == cw0 && hw1 == hw0 && s1 == s0 && c1 - c0 >= 100 && h1 - h0 >= 100 && shown(0) && shown(2) &&
                     shown_r8("map", f6) && hud_r8() == still_hud && feeds.status("decode").state == "showing" &&
                     feeds.status("decode").hud_state == "showing");
        bpump(2000, &f7, true);   /* moving */
        unsigned long long cw2, hw2;
        const unsigned long long c2 = counted(0, &cw2);
        counted(2, &hw2);
        const uint64_t s2 = feeds.hud_feed()->scaled_frames();
        std::snprintf(name, sizeof name,
                      "still, then moving: the HUD scales at most 10 a second (%llu in 2 s) and is written (%llu), "
                      "the cluster keeps its rate (%llu frames in 2 s, %llu in 2 s still)",
                      (unsigned long long)(s2 - s1), hw2 - hw1, c2 - c1, (c1 - c0) / 4);
        ok(name, s2 - s1 >= 15 && s2 - s1 <= 21 && hw2 - hw1 >= 5 && hud_r8() != still_hud && cw2 - cw1 >= 25 &&
                     c2 - c1 + 3 >= (c1 - c0) / 4 && shown(0) && shown(2));

        /* the HUD alone, from both with a still map: its picture kept, and
         * repeats of its last scaled frame */
        bpump(1500, &f6);
        feeds.set_cluster(false);
        bpump(2500, &f6);
        unsigned long long hw3;
        const unsigned long long h3 = counted(2, &hw3);
        const uint64_t s3 = feeds.hud_feed()->scaled_frames();
        bpump(8000, &f6);
        unsigned long long hw4;
        const unsigned long long h4 = counted(2, &hw4);
        ok("the HUD alone, a still map: repeats keep it shown past stall_ms, no frame whole and none scaled",
           !layer_on(0) && hw4 == hw3 && h4 - h3 >= 100 && feeds.hud_feed()->scaled_frames() == s3 && shown(2) &&
               feeds.status("decode").hud_state == "showing");
        bpump(2000, &f7, true);
        const uint64_t s5 = feeds.hud_feed()->scaled_frames();
        ok("the HUD alone, then moving: scaled at most 10 a second", s5 - s3 >= 15 && s5 - s3 <= 21 && shown(2));

        /* a feed made beside the other starts from its picture: no new one
         * comes, the map is still */
        bpump(1500, &f6);
        feeds.set_cluster(true);
        bpump(1500, &f6);
        ok("the cluster on beside the HUD, a still map: the picture shown from the HUD's at once",
           shown(0) && shown_r8("map", f6) && shown(2));
        feeds.set_hud(false);
        bpump(1500, &f6);
        feeds.set_hud(true);
        feeds.set_cluster(false);
        bpump(2500, &f6);
        ok("the cluster's map moved to the HUD, a still map: the HUD shows it, scaled once",
           !layer_on(0) && shown(2) && feeds.hud_feed()->scaled_frames() == 1 && !hud_r8().empty());
        feeds.set_cluster(true);
        bpump(1500, &f6);
    }

    feeds.set_stream(false, false, Picture::None);
    bpump(200, &f2);
    ok("the stream not live reaches both feeds: idle", feeds.status("decode").state == "idle" &&
                                                      feeds.status("decode").hud_state == "idle");
    }

    {   /* ---- before the renderer: the HUD's place as saved ---- */
    FeedConfig nfc;
    nfc.socket = "/tmp/woc-feed-no-renderer-" + std::to_string(getpid()) + ".sock";
    nfc.hud_offset_x = 30;
    nfc.hud_offset_y = -20;
    MapFeeds none(nfc, true, true, 10);
    none.poll(1000);
    ok("HUD on, no renderer yet: the status has the saved place, not the centre",
       none.status("decode").hud_offset_x == 30 && none.status("decode").hud_offset_y == -20);
    none.set_hud_offset(40, -20);
    ok("and a move then is taken as asked", none.status("decode").hud_offset_x == 40);
    }

    std::printf(failures ? "%d FAILED\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}

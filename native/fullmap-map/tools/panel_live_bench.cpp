// SPDX-License-Identifier: GPL-3.0-or-later
/* The cluster panel on the host: the shared renderer's service on fake
 * display backends (as map_feed_test runs it), the map feed with a vehicle
 * profile, and the on-board computer pages from a shared file in the format
 * bc_feed.js writes. For each page it prints the panel's layers and writes
 * what the panel shows as a PNG.
 *
 * Image layers (RGBA) are drawn with their own pixels. Video layers are not:
 * their look is the renderer's shader. The map is drawn as the synthetic
 * frame it was fed, without the contour; the other video layers as frames.
 * The KOMBI's own dials are not part of FULLMAP and are not drawn.
 *
 *   panel_live_bench --profile vehicles/G20.conf [--bc FILE] [--pages trip,tpms,...]
 *               [--speed KMH] [--limit KMH] [--turn N] [--lang ru|en|...]
 *               [--mode panel-safe] [--warmup MS] [--settle MS] --out DIR
 *
 * --watch FILE keeps running instead: whenever FILE changes (a BC file, as
 * tools/panel_live.js writes it) the panel is drawn again into DIR/panel.png.
 *
 * Next to each panel PNG: NAME-pods.png, the image layers alone over a
 * transparent panel (the BC card and the other glass pods as they reach the
 * KOMBI), and NAME-layers.json, the panel's drawn layers and their rects. */
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "src/service.h"
#include "src/stack.h"
#include "src/log.h"
#include "test/fake_graph.h"
#include "test/fake_port.h"
#include "block_pack.h"
#include "yuv_atlas.h"
#include "../src/map_feeds.h"
#include "../src/bc_overlay.h"
#include "../src/speed_overlay.h"
#include "../src/fullmap_locale.h"

using namespace woc;

namespace {

const uint32_t kPanelW = 1920, kPanelH = 720;
const uint32_t kFrameW = 1088, kFrameH = 480;

struct Args {
    std::string profile, bc, out, mode = "panel-safe", lang, watch;
    std::vector<std::string> pages;
    int speed = 75, limit = 0, turn = -1;
    int64_t warmup_ms = 1500, settle_ms = 1000;
};

void usage()
{
    std::fprintf(stderr,
                 "usage: panel_live_bench --profile FILE --out DIR [--bc FILE] [--pages trip,tpms,media,energy,off]\n"
                 "                   [--speed KMH] [--limit KMH] [--turn N] [--lang CODE] [--mode MODE]\n"
                 "                   [--warmup MS] [--settle MS] [--watch FILE]\n");
}

bool parse_args(int argc, char **argv, Args *a)
{
    for (int i = 1; i < argc; i++) {
        const std::string k = argv[i];
        if (i + 1 >= argc)
            return false;
        const std::string v = argv[++i];
        if (k == "--profile") a->profile = v;
        else if (k == "--bc") a->bc = v;
        else if (k == "--out") a->out = v;
        else if (k == "--mode") a->mode = v;
        else if (k == "--lang") a->lang = v;
        else if (k == "--watch") a->watch = v;
        else if (k == "--speed") a->speed = std::atoi(v.c_str());
        else if (k == "--limit") a->limit = std::atoi(v.c_str());
        else if (k == "--turn") a->turn = std::atoi(v.c_str());
        else if (k == "--warmup") a->warmup_ms = std::atoll(v.c_str());
        else if (k == "--settle") a->settle_ms = std::atoll(v.c_str());
        else if (k == "--pages") {
            std::stringstream ss(v);
            std::string p;
            while (std::getline(ss, p, ','))
                if (!p.empty())
                    a->pages.push_back(p);
        } else {
            return false;
        }
    }
    return !a->profile.empty() && !a->out.empty();
}

/* ---- PNG, stored deflate blocks: no zlib needed ---- */

uint32_t crc32_of(const uint8_t *p, size_t n, uint32_t crc = 0)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; i++)
        crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

void put_be32(std::vector<uint8_t> *v, uint32_t x)
{
    v->push_back((uint8_t)(x >> 24));
    v->push_back((uint8_t)(x >> 16));
    v->push_back((uint8_t)(x >> 8));
    v->push_back((uint8_t)x);
}

void put_chunk(std::vector<uint8_t> *png, const char *type, const std::vector<uint8_t> &data)
{
    put_be32(png, (uint32_t)data.size());
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    png->insert(png->end(), body.begin(), body.end());
    put_be32(png, crc32_of(body.data(), body.size()));
}

/* channels: 3 for RGB, 4 for RGBA with straight alpha */
bool write_png(const std::string &path, const std::vector<uint8_t> &px, uint32_t w, uint32_t h,
               uint32_t channels = 3)
{
    const size_t stride = (size_t)w * channels;
    std::vector<uint8_t> raw;
    raw.reserve((stride + 1) * h);
    for (uint32_t y = 0; y < h; y++) {
        raw.push_back(0);
        raw.insert(raw.end(), px.begin() + (size_t)y * stride, px.begin() + (size_t)(y + 1) * stride);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    for (size_t off = 0; off < raw.size() || off == 0;) {
        const size_t n = std::min<size_t>(65535, raw.size() - off);
        const bool last = off + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back((uint8_t)n);
        z.push_back((uint8_t)(n >> 8));
        z.push_back((uint8_t)~n);
        z.push_back((uint8_t)(~n >> 8));
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
        off += n;
        if (last)
            break;
    }
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    put_be32(&z, (s2 << 16) | s1);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    std::vector<uint8_t> ihdr;
    put_be32(&ihdr, w);
    put_be32(&ihdr, h);
    ihdr.insert(ihdr.end(), {8, (uint8_t)(channels == 4 ? 6 : 2), 0, 0, 0});   /* 8-bit RGB or RGBA */
    put_chunk(&png, "IHDR", ihdr);
    put_chunk(&png, "IDAT", z);
    put_chunk(&png, "IEND", {});
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    return std::fclose(f) == 0 && ok;
}

/* ---- the synthetic map frame ---- */

uint8_t clamp8(double v) { return (uint8_t)std::max(0.0, std::min(255.0, v + 0.5)); }

void map_rgb_at(uint32_t x, uint32_t y, int *r, int *g, int *b)
{
    *r = 34; *g = 40; *b = 48;                               /* blocks */
    const bool street = x % 136 < 8 || y % 96 < 8;
    if (street) { *r = 78; *g = 86; *b = 96; }
    const int cx = (int)kFrameW / 2, cy = (int)kFrameH * 2 / 3;
    const int dx = (int)x - cx, dy = (int)y - cy;
    const bool route = (std::abs(dx) < 7 && dy <= 0 && dy > -cy + 90) ||
                       ((int)y > 90 - 7 && (int)y < 90 + 7 && dx >= 0 && dx < 330);
    if (route) { *r = 66; *g = 133; *b = 244; }
    if (dx * dx + dy * dy < 16 * 16) { *r = 240; *g = 240; *b = 240; }   /* the car */
}

std::vector<uint8_t> make_map_atlas()
{
    const uint32_t w = kFrameW, h = kFrameH;
    std::vector<uint8_t> a((size_t)w * crk::atlas_height(h));
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            int r, g, b;
            map_rgb_at(x, y, &r, &g, &b);
            a[(size_t)y * w + x] = clamp8(0.299 * r + 0.587 * g + 0.114 * b);
            if (x % 2 == 0 && y % 2 == 0) {
                const size_t row = (size_t)(h + y / 2) * w;
                a[row + x / 2] = clamp8(-0.168736 * r - 0.331264 * g + 0.5 * b + 128);
                a[row + w / 2 + x / 2] = clamp8(0.5 * r - 0.418688 * g - 0.081312 * b + 128);
            }
        }
    return a;
}

BcData sample_bc()
{
    BcData d;
    d.trip_km_x10 = 1370;
    d.odometer_km = 48210;
    d.drive_min = 562;
    d.fuel_x10 = 127;
    d.range_km = 372;
    for (int i = 0; i < 4; i++) {
        d.press_kpa[i] = i == 1 ? 230 : 240;
        d.target_kpa[i] = 240;
        d.temp_c[i] = i == 1 ? 2 : 3;
    }
    return d;
}

bool load_bc(const std::string &path, BcData *out)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::stringstream text;
    text << in.rdbuf();
    std::ofstream shm(kBcSharedPath, std::ios::binary | std::ios::trunc);
    shm << text.str();
    shm.close();
    return shm && bc_read_shared(out);
}

/* ---- the bench ---- */

struct Bench {
    std::string path = "/tmp/panel-live-bench-" + std::to_string(getpid()) + ".sock";
    crs::FakeGpu gpu;
    crs::FakePort port;
    crs::ServiceConfig sc;
    std::unique_ptr<crs::Service> svc;
    std::unique_ptr<MapFeeds> feeds;
    int panel = -1;
    const FullViewProfile *profile = nullptr;
    int64_t now = 200000;
    std::vector<uint8_t> frame, spare, map_rgb;

    bool start(std::string *err)
    {
        crs::TargetSpec m, p;
        m.name = "map"; m.slot = 0x100; m.scene_id = 0x010004f0; m.width = 1088; m.height = 480; m.linger_ms = 1500;
        m.take_over_stock = true;
        p.name = "panel"; p.slot = 0x203; p.scene_id = 0x010004f8; p.width = kPanelW; p.height = kPanelH;
        p.linger_ms = 3000;
        sc.targets = {m, p};
        sc.socket_path = path;
        sc.backend = "fake";
        sc.limits.videos = 10;
        sc.limits.client_videos = 10;
        sc.limits.pixel_bytes = 24u << 20;
        svc.reset(new crs::Service(&gpu, &port, sc));
        port.m = &svc->slots();
        if (!svc->start(err))
            return false;
        panel = svc->slots().index("panel");
        frame = make_map_atlas();
        map_rgb.resize((size_t)kFrameW * kFrameH * 3);
        crk::atlas_to_rgb(frame.data(), kFrameW, kFrameH, map_rgb.data());
        return true;
    }

    void pump(int64_t ms)
    {
        for (int64_t t = 0; t < ms; t += 5) {
            now += 5;
            if (t % 65 == 0) {
                /* a pixel changes each frame, so the map is never a repeat */
                spare.assign(frame.begin(), frame.end());
                spare[(size_t)((now / 65) % 130 + 60) * kFrameW] ^= 0x80;
                feeds->offer(&spare, (uint64_t)now, now);
            }
            for (int round = 0; round < 400; round++) {
                std::vector<pollfd> fds;
                const size_t first = svc->poll_fds(&fds);
                const int n = ::poll(fds.data(), fds.size(), 0);
                port.tick(now);
                svc->after_poll(fds, first, now);
                const bool pending = feeds->cluster() && feeds->cluster()->wants_write();
                feeds->poll(now);
                if (round > 0 && n <= 0 && !pending)
                    break;
            }
        }
    }
};

struct Drawn {
    int32_t order;
    const crs::Layer *layer;
    const crs::FakeQuad *quad;
};

std::vector<Drawn> drawn_layers(Bench &b, std::vector<const crs::Layer *> *all)
{
    std::vector<Drawn> out;
    crs::FakeGraph *g = b.gpu.graph("panel");
    for (const crs::Layer *l : b.svc->compositor().layers()) {
        if (l->target() != b.panel)
            continue;
        all->push_back(l);
        if (!g)
            continue;
        const crs::Rect &r = l->drawn_params().rect;
        const crs::FakeQuad *best = nullptr;
        for (const auto &kv : g->shown.quads) {
            const crs::FakeQuad &q = kv.second;
            if (!q.visible || !(q.r == r))
                continue;
            const bool image = q.textures.count("u_image") != 0;
            const bool best_image = best && best->textures.count("u_image") != 0;
            if (!best || (image && !best_image) || (image == best_image && q.order < best->order))
                best = &q;
        }
        if (best)
            out.push_back({best->order, l, best});
    }
    std::stable_sort(out.begin(), out.end(), [](const Drawn &a, const Drawn &c) { return a.order < c.order; });
    return out;
}

/* Blends an image layer into dst: RGB (channels 3) as the panel shows it, or
 * RGBA (channels 4), source over, keeping straight alpha. */
void blend_image(std::vector<uint8_t> *dst, const crs::FakeGraph &g, const crs::FakeQuad &q, uint32_t channels = 3)
{
    const auto tex = q.textures.find("u_image");
    if (tex == q.textures.end())
        return;
    const auto buf = g.shown.buffers.find(tex->second);
    if (buf == g.shown.buffers.end() || buf->second.f != crs::TexFormat::RGBA8 || !q.r.w || !q.r.h)
        return;
    const crs::FakeBuffer &b = buf->second;
    float opacity = 1.0f;
    const auto op = q.uniforms.find("u_opacity");
    if (op != q.uniforms.end() && !op->second.empty())
        opacity = op->second[0];
    for (uint32_t y = 0; y < q.r.h; y++) {
        const int64_t py = (int64_t)q.r.y + y;
        if (py < 0 || py >= (int64_t)kPanelH)
            continue;
        const uint32_t sy = (uint32_t)((uint64_t)y * b.h / q.r.h);
        for (uint32_t x = 0; x < q.r.w; x++) {
            const int64_t px = (int64_t)q.r.x + x;
            if (px < 0 || px >= (int64_t)kPanelW)
                continue;
            const uint32_t sx = (uint32_t)((uint64_t)x * b.w / q.r.w);
            const uint8_t *s = &b.px[((size_t)sy * b.w + sx) * 4];
            const float a = s[3] / 255.0f * opacity;
            uint8_t *d = &(*dst)[((size_t)py * kPanelW + (size_t)px) * channels];
            if (channels == 4) {
                const float da = d[3] / 255.0f, oa = a + da * (1.0f - a);
                for (int c = 0; c < 3 && oa > 0.0f; c++)
                    d[c] = clamp8((s[c] * a + d[c] * da * (1.0f - a)) / oa);
                d[3] = clamp8(oa * 255.0f);
                continue;
            }
            for (int c = 0; c < 3; c++)
                d[c] = clamp8(d[c] * (1.0f - a) + s[c] * a);
        }
    }
}

void draw_map(std::vector<uint8_t> *dst, const std::vector<uint8_t> &rgb, const crs::Rect &r)
{
    if (!r.w || !r.h)
        return;
    /* cover: the frame scaled to fill the rect, centred, the overflow cut */
    const double scale = std::max((double)r.w / kFrameW, (double)r.h / kFrameH);
    const double ox = (kFrameW * scale - r.w) / 2, oy = (kFrameH * scale - r.h) / 2;
    for (uint32_t y = 0; y < r.h; y++) {
        const int64_t py = (int64_t)r.y + y;
        if (py < 0 || py >= (int64_t)kPanelH)
            continue;
        const uint32_t sy = std::min(kFrameH - 1, (uint32_t)((y + oy) / scale));
        for (uint32_t x = 0; x < r.w; x++) {
            const int64_t px = (int64_t)r.x + x;
            if (px < 0 || px >= (int64_t)kPanelW)
                continue;
            const uint32_t sx = std::min(kFrameW - 1, (uint32_t)((x + ox) / scale));
            std::memcpy(&(*dst)[((size_t)py * kPanelW + (size_t)px) * 3], &rgb[((size_t)sy * kFrameW + sx) * 3], 3);
        }
    }
}

void draw_frame(std::vector<uint8_t> *dst, const crs::Rect &r, uint8_t cr, uint8_t cg, uint8_t cb)
{
    const int t = 3;
    for (int64_t y = r.y; y < (int64_t)r.y + (int64_t)r.h; y++)
        for (int64_t x = r.x; x < (int64_t)r.x + (int64_t)r.w; x++) {
            if (x < 0 || y < 0 || x >= (int64_t)kPanelW || y >= (int64_t)kPanelH)
                continue;
            const bool edge = x - r.x < t || y - r.y < t || (int64_t)r.x + (int64_t)r.w - 1 - x < t ||
                              (int64_t)r.y + (int64_t)r.h - 1 - y < t;
            if (!edge)
                continue;
            uint8_t *d = &(*dst)[((size_t)y * kPanelW + (size_t)x) * 3];
            d[0] = cr; d[1] = cg; d[2] = cb;
        }
}

std::string rect_text(const crs::Rect &r)
{
    char s[64];
    std::snprintf(s, sizeof s, "%d,%d %ux%u", r.x, r.y, r.w, r.h);
    return s;
}

/* Which profile pod a layer is, by its rect; empty when none matches (a
 * layout preset can move a pod off its profile rect). */
std::string pod_name(const Bench &b, const crs::Rect &r)
{
    if (!b.profile)
        return std::string();
    const FullViewProfile &p = *b.profile;
    const struct {
        const char *name;
        bool on;
        MapRect rect;
    } pods[] = {{"bc", p.bc_pod.enabled, p.bc_pod.rect},
                {"speed", p.speed_pod.enabled, p.speed_pod.rect},
                {"guidance", p.guidance_pod.enabled, p.guidance_pod.rect},
                {"trip", p.trip_pod.enabled, p.trip_pod.rect}};
    for (const auto &pod : pods)
        if (pod.on && (int64_t)pod.rect.x == r.x && (int64_t)pod.rect.y == r.y && pod.rect.w == r.w &&
            pod.rect.h == r.h)
            return pod.name;
    return std::string();
}

bool write_layers_json(const std::string &path, const Bench &b, const std::vector<const crs::Layer *> &all,
                       const std::vector<Drawn> &shown)
{
    std::string j = "{\"panel\":[1920,720],\"layers\":[";
    for (size_t i = 0; i < all.size(); i++) {
        const crs::Layer *l = all[i];
        bool drawn = false;
        for (const Drawn &x : shown)
            drawn = drawn || x.layer == l;
        const crs::Rect &r = l->drawn_params().rect;
        char row[256];
        std::snprintf(row, sizeof row,
                      "%s{\"id\":%u,\"kind\":\"%s\",\"class\":\"%s\",\"pod\":\"%s\",\"rect\":[%d,%d,%u,%u],"
                      "\"wanted\":%s,\"drawn\":%s}",
                      i ? "," : "", l->id(), l->kind(), crs::klass_name(l->params.klass), pod_name(b, r).c_str(),
                      r.x, r.y, r.w, r.h, l->params.visible ? "true" : "false", drawn ? "true" : "false");
        j += row;
    }
    j += "]}\n";
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(j.data(), 1, j.size(), f) == j.size();
    return std::fclose(f) == 0 && ok;
}

/* NAME.png -> NAME-pods.png, NAME-layers.json */
std::string beside(const std::string &png, const char *suffix)
{
    const std::string base = png.size() > 4 && png.compare(png.size() - 4, 4, ".png") == 0
        ? png.substr(0, png.size() - 4) : png;
    return base + suffix;
}

bool snapshot(Bench &b, const std::string &name, const std::string &png, const std::string &pods_png,
              const std::string &layers_json)
{
    std::vector<const crs::Layer *> all;
    const std::vector<Drawn> shown = drawn_layers(b, &all);
    const FeedStatus st = b.feeds->status("decode");
    std::printf("== %s  map=%s target=%s  bc_store_page=%s\n", name.c_str(), st.state.c_str(), st.target.c_str(),
                bc_page_name(BcStore::instance().page()));
    std::printf("   %-5s %-4s %-6s %-8s %-20s %-7s %-10s %s\n", "order", "id", "kind", "class", "rect", "wanted",
                "on_display", "drawn");
    for (const crs::Layer *l : all) {
        const Drawn *d = nullptr;
        for (const Drawn &x : shown)
            if (x.layer == l)
                d = &x;
        char order[16] = "-";
        if (d)
            std::snprintf(order, sizeof order, "%d", d->order);
        std::printf("   %-5s %-4u %-6s %-8s %-20s %-7s %-10s %s\n", order, l->id(), l->kind(),
                    crs::klass_name(l->params.klass), rect_text(l->drawn_params().rect).c_str(),
                    l->params.visible ? "yes" : "no", l->on_display() ? "yes" : "no", d ? "yes" : "no");
    }

    std::vector<uint8_t> rgb((size_t)kPanelW * kPanelH * 3, 0);
    std::vector<uint8_t> pods((size_t)kPanelW * kPanelH * 4, 0);
    crs::FakeGraph *g = b.gpu.graph("panel");
    for (const Drawn &d : shown) {
        const std::string kind = d.layer->kind();
        if (kind == "image" && g) {
            blend_image(&rgb, *g, *d.quad);
            blend_image(&pods, *g, *d.quad, 4);
        } else if (d.layer->params.klass == crs::Klass::Content)
            draw_map(&rgb, b.map_rgb, d.layer->drawn_params().rect);
        else
            draw_frame(&rgb, d.layer->drawn_params().rect, 255, 196, 0);
    }
    if (!write_png(png, rgb, kPanelW, kPanelH)) {
        std::fprintf(stderr, "panel_live_bench: cannot write %s\n", png.c_str());
        return false;
    }
    if (!pods_png.empty() && !write_png(pods_png, pods, kPanelW, kPanelH, 4)) {
        std::fprintf(stderr, "panel_live_bench: cannot write %s\n", pods_png.c_str());
        return false;
    }
    if (!layers_json.empty() && !write_layers_json(layers_json, b, all, shown)) {
        std::fprintf(stderr, "panel_live_bench: cannot write %s\n", layers_json.c_str());
        return false;
    }
    return true;
}

/* Moves the snapshot's three files from their .tmp names into place; the PNG
 * last, as panel_live.js reloads on its mtime. */
bool publish(const std::string &png)
{
    const std::string files[] = {beside(png, "-pods.png"), beside(png, "-layers.json"), png};
    bool ok = true;
    for (const std::string &f : files)
        if (std::rename((f + ".tmp").c_str(), f.c_str()) != 0) {
            std::fprintf(stderr, "panel_live_bench: cannot replace %s\n", f.c_str());
            ok = false;
        }
    return ok;
}

volatile sig_atomic_t g_stop = 0;

void on_stop(int) { g_stop = 1; }

bool same_file_state(const struct stat &a, const struct stat &b)
{
    return a.st_ino == b.st_ino && a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec &&
           a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}

/* Draws the panel again each time the BC file changes, as main.cpp reads it
 * on its mtime; the PNG is replaced whole, so a reader never sees half of it. */
int watch_loop(Bench &b, const Args &a)
{
    const std::string png = a.out + "/panel.png";
    struct stat last;
    std::memset(&last, 0, sizeof last);
    bool seen = false;
    std::printf("watching %s, drawing %s (Ctrl-C stops)\n", a.watch.c_str(), png.c_str());
    while (!g_stop) {
        struct stat st;
        if (stat(a.watch.c_str(), &st) != 0 || (seen && same_file_state(st, last))) {
            b.pump(100);
            usleep(100 * 1000);
            continue;
        }
        seen = true;
        last = st;
        BcData next;
        if (!load_bc(a.watch, &next)) {
            std::fprintf(stderr, "panel_live_bench: cannot read %s as the BC file\n", a.watch.c_str());
            continue;
        }
        BcStore::instance().set(next);
        b.pump(a.settle_ms);
        if (!snapshot(b, "page=" + std::string(bc_page_name(next.page)), png + ".tmp",
                      beside(png, "-pods.png") + ".tmp", beside(png, "-layers.json") + ".tmp"))
            continue;
        if (publish(png))
            std::printf("   -> %s\n", png.c_str());
    }
    return 0;
}

}  // namespace

int main(int argc, char **argv)
{
    Args a;
    if (!parse_args(argc, argv, &a)) {
        usage();
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    cld::log_name = "panel_live_bench";
    if (!a.lang.empty()) {
        if (fullmap_language_id(a.lang) < 0) {
            std::fprintf(stderr, "panel_live_bench: unknown language %s\n", a.lang.c_str());
            return 2;
        }
        fullmap_apply_language_mode(a.lang);
    }

    BcData bc = sample_bc();
    if (!a.bc.empty() && !load_bc(a.bc, &bc)) {
        std::fprintf(stderr, "panel_live_bench: cannot read %s as the BC file\n", a.bc.c_str());
        return 1;
    }
    std::vector<int> pages;
    std::vector<std::string> names;
    if (a.pages.empty()) {
        pages.push_back(bc.page);
        names.push_back("");
    }
    for (const std::string &p : a.pages) {
        pages.push_back(bc_page_parse(p));
        names.push_back(bc_page_name(pages.back()));
    }

    std::string err;
    FullViewEngine fv;
    if (!fv.load_profile(a.profile, &err) || !fv.set_mode(a.mode, &err)) {
        std::fprintf(stderr, "panel_live_bench: profile %s: %s\n", a.profile.c_str(), err.c_str());
        return 1;
    }

    Bench b;
    b.profile = &fv.profile();
    if (!b.start(&err)) {
        std::fprintf(stderr, "panel_live_bench: service: %s\n", err.c_str());
        return 1;
    }
    SpeedStore::instance().set_test(a.speed);
    SpeedStore::instance().set_limit(a.limit);
    if (a.turn >= 0)
        GuidanceStore::instance().set_test(a.turn);

    BcData off = bc;
    off.page = kBcOff;
    BcStore::instance().set(off);
    FeedConfig fc;
    fc.socket = b.path;
    fc.video.level_bits = 0;
    fc.fullview = fv;
    b.feeds.reset(new MapFeeds(fc, true, false, 10));
    b.feeds->set_stream(true, false, Picture::Shown);
    b.pump(a.warmup_ms);

    int rc = 0;
    if (!a.watch.empty()) {
        signal(SIGINT, on_stop);
        signal(SIGTERM, on_stop);
        rc = watch_loop(b, a);
        pages.clear();
    }
    for (size_t i = 0; i < pages.size(); i++) {
        bc.page = pages[i];
        BcStore::instance().set(bc);
        b.pump(a.settle_ms);
        const std::string label = names[i].empty() ? std::string(bc_page_name(bc.page)) : names[i];
        const std::string png = a.out + (names[i].empty() ? "/panel.png" : "/panel-" + names[i] + ".png");
        if (snapshot(b, "page=" + label, png, beside(png, "-pods.png"), beside(png, "-layers.json")))
            std::printf("   -> %s\n", png.c_str());
        else
            rc = 1;
    }
    b.feeds.reset();
    unlink(b.path.c_str());
    return rc;
}

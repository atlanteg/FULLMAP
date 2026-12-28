// SPDX-License-Identifier: GPL-3.0-or-later
// Offline FakeGpu/FakePort bench adapted from rbkhrv/FULLMAP panel-bench, bc5b908.
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "bc_overlay.h"
#include "map_feeds.h"
#include "speed_overlay.h"
#include "src/log.h"
#include "src/service.h"
#include "test/fake_graph.h"
#include "test/fake_port.h"

namespace {

constexpr uint32_t kPanelW = 1920, kPanelH = 720;
constexpr uint32_t kFrameW = 1280, kFrameH = 720;

struct Bench {
    std::string socket = "/tmp/fullmap-panel-bench-" + std::to_string(getpid()) + ".sock";
    crs::FakeGpu gpu;
    crs::FakePort port;
    std::unique_ptr<crs::Service> renderer;
    std::unique_ptr<woc::MapFeeds> feeds;
    int64_t now = 200000;
    std::vector<uint8_t> atlas;

    bool start(const woc::FullViewEngine &profile, uint32_t hud_w, uint32_t hud_h, std::string *err,
               bool reject_mask = false)
    {
        crs::TargetSpec map, panel, hud;
        map.name = "map"; map.slot = 0x100; map.scene_id = 0x010004f0; map.width = 1088; map.height = 480;
        panel.name = "panel"; panel.slot = 0x203; panel.scene_id = 0x010004f8; panel.width = kPanelW; panel.height = kPanelH;
        hud.name = "hud"; hud.slot = hud_w == 480 ? 0x373 : 0x323; hud.scene_id = 0x01000400;
        hud.width = hud_w; hud.height = hud_h;
        crs::ServiceConfig spec;
        spec.socket_path = socket;
        spec.backend = "fake";
        spec.targets = {map, panel, hud};
        if (reject_mask)
            spec.limits.assets_per_client = 1;   // Allow the packed atlas, then reject the mask.
        renderer.reset(new crs::Service(&gpu, &port, spec));
        port.m = &renderer->slots();
        if (!renderer->start(err))
            return false;

        woc::FeedConfig cfg;
        cfg.socket = socket;
        cfg.fullview = profile;
        cfg.video.w = kFrameW;
        cfg.video.h = kFrameH;
        cfg.hud_width_pct = 85;
        if (profile.profile().shape_mask_required)
            cfg.rect = {180, 90, 1500, 600};   // An older global override must not move this silhouette.
        feeds.reset(new woc::MapFeeds(cfg, true, true, 10));
        feeds->set_stream(true, false, woc::Picture::Shown);
        atlas.assign(kFrameW * kFrameH * 3 / 2, 128);
        for (uint32_t y = 0; y < kFrameH; ++y)
            for (uint32_t x = 0; x < kFrameW; ++x)
                atlas[y * kFrameW + x] = x % 160 < 8 || y % 100 < 8 ? 100 : 55;
        return true;
    }

    void pump(int duration)
    {
        for (int step = 0; step < duration; step += 10) {
            now += 10;
            if (step % 100 == 0) {
                std::vector<uint8_t> frame = atlas;
                frame[kFrameW * ((now / 100) % 80)] ^= 0x80;
                feeds->offer(&frame, static_cast<uint64_t>(now), now);
            }
            for (int round = 0; round < 400; ++round) {
                std::vector<pollfd> fds;
                const size_t first = renderer->poll_fds(&fds);
                const int ready = poll(fds.data(), fds.size(), 0);
                port.tick(now);
                renderer->after_poll(fds, first, now);
                feeds->poll(now);
                const bool pending = (feeds->cluster() && feeds->cluster()->wants_write()) ||
                                     (feeds->hud_feed() && feeds->hud_feed()->wants_write());
                if (round > 0 && ready <= 0 && !pending)
                    break;
            }
        }
    }

    std::vector<const crs::Layer *> visible(const char *target) const
    {
        std::vector<const crs::Layer *> result;
        const auto index = renderer->slots().index(target);
        for (const auto *layer : renderer->compositor().layers())
            if (layer->target() == index && layer->params.visible && layer->on_display())
                result.push_back(layer);
        return result;
    }
};

const crs::FakeBuffer *texture(const crs::FakeGraph &graph, const crs::FakeQuad &quad, const char *name)
{
    const auto binding = quad.textures.find(name);
    if (binding == quad.textures.end())
        return nullptr;
    const auto pixels = graph.shown.buffers.find(binding->second);
    return pixels == graph.shown.buffers.end() ? nullptr : &pixels->second;
}

bool mask_enabled(const crs::FakeQuad &quad)
{
    const auto uniform = quad.uniforms.find("u_mask_on");
    return uniform != quad.uniforms.end() && !uniform->second.empty() && uniform->second.front() > 0.5;
}

bool f40_mask_bound(Bench &bench)
{
    const auto *graph = bench.gpu.graph("panel");
    if (!graph)
        return false;
    for (const auto &entry : graph->shown.quads) {
        const auto &quad = entry.second;
        if (!quad.visible || quad.r.x != 144 || quad.r.y != 48 || quad.r.w != 1632 || quad.r.h != 672)
            continue;
        const auto *mask = texture(*graph, quad, "u_mask");
        return mask_enabled(quad) && mask && mask->f == crs::TexFormat::R8 &&
               mask->w == 816 && mask->h == 336 && mask->px.size() == 816 * 336 &&
               quad.uniforms.count("u_panel_edge") == 0;
    }
    return false;
}

void print_layers(const char *target, const std::vector<const crs::Layer *> &layers)
{
    for (const auto *layer : layers) {
        const auto &rect = layer->drawn_params().rect;
        std::printf("%-5s %-8s %-7s %d,%d %ux%u\n", target, crs::klass_name(layer->params.klass),
                    layer->kind(), rect.x, rect.y, rect.w, rect.h);
    }
}

bool preview(const std::string &path, const crs::FakeGraph *graph, unsigned width, unsigned height)
{
    if (!graph)
        return false;
    std::vector<uint8_t> rgb(width * height * 3);
    for (const int id : graph->visible()) {
        const auto &quad = graph->shown.quads.at(id);
        const auto &rect = quad.r;
        const auto *image = texture(*graph, quad, "u_image");
        const auto *mask = mask_enabled(quad) ? texture(*graph, quad, "u_mask") : nullptr;
        const bool image_rgba = image && image->f == crs::TexFormat::RGBA8 &&
            image->w == rect.w && image->h == rect.h && image->px.size() == rect.w * rect.h * 4;
        for (unsigned y = 0; y < rect.h; ++y) {
            const int py = rect.y + static_cast<int>(y);
            if (py < 0 || py >= static_cast<int>(height))
                continue;
            for (unsigned x = 0; x < rect.w; ++x) {
                const int px = rect.x + static_cast<int>(x);
                if (px < 0 || px >= static_cast<int>(width))
                    continue;
                uint8_t sample[] = {42, 59, 71, 255};
                if (image_rgba) {
                    std::copy_n(&image->px[(y * rect.w + x) * 4], 4, sample);
                } else {
                    // This is a layout preview, not a graphics shader emulator.
                    if (x % 132 < 5 || y % 88 < 5) {
                        sample[0] = 77;
                        sample[1] = 100;
                        sample[2] = 113;
                    }
                    if (mask && mask->f == crs::TexFormat::R8 && mask->px.size() == mask->w * mask->h) {
                        const unsigned mx = x * mask->w / rect.w, my = y * mask->h / rect.h;
                        sample[3] = mask->px[my * mask->w + mx];
                    }
                }
                auto *pixel = &rgb[(static_cast<unsigned>(py) * width + px) * 3];
                for (unsigned channel = 0; channel < 3; ++channel)
                    pixel[channel] = (sample[channel] * sample[3] + pixel[channel] * (255 - sample[3])) / 255;
            }
        }
    }
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << width << " " << height << "\n255\n";
    out.write(reinterpret_cast<const char *>(rgb.data()), rgb.size());
    return out.good();
}

bool run(const std::string &profile_path, const std::string &out, int page, bool alternate_hud = false)
{
    std::string err;
    woc::FullViewEngine profile;
    if (!profile.load_profile(profile_path, &err) || !profile.set_mode("panel-safe", &err)) {
        std::fprintf(stderr, "%s: %s\n", profile_path.c_str(), err.c_str());
        return false;
    }
    const bool f40 = profile.profile().car_code == "F40";
    // Test the F40's small HUD and the map-only fallback at regular dimensions.
    const uint32_t hud_w = f40 && !alternate_hud ? 480 : 800;
    const uint32_t hud_h = f40 && !alternate_hud ? 240 : 480;
    Bench bench;
    if (!bench.start(profile, hud_w, hud_h, &err)) {
        std::fprintf(stderr, "panel bench: %s\n", err.c_str());
        return false;
    }
    woc::BcData bc;
    bc.page = page;
    bc.trip_km_x10 = 1370;
    bc.odometer_km = 48210;
    bc.drive_min = 562;
    bc.range_km = 372;
    for (int i = 0; i < 4; ++i)
        bc.press_kpa[i] = 230 + i * 5;
    woc::BcStore::instance().set(bc);
    woc::GuidanceStore::instance().set_test(3);
    woc::SpeedStore::instance().set_test(75);
    bench.pump(1750);
    const auto panel = bench.visible("panel"), hud = bench.visible("hud");
    bool panel_map = false, bc_card = false, hud_bounds = false;
    for (const auto *layer : panel) {
        const auto &r = layer->drawn_params().rect;
        panel_map |= layer->params.klass == crs::Klass::Content &&
            r.x == 144 && r.y == (f40 ? 48 : 32) && r.w == 1632 && r.h == (f40 ? 672 : 608);
        bc_card |= std::string(layer->kind()) == "image" && r.x == 1244 && r.y == 88 && r.w == 536 && r.h == 520;
    }
    for (const auto *layer : hud) {
        const auto &r = layer->drawn_params().rect;
        hud_bounds |= layer->params.klass == crs::Klass::Content && r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 &&
                      r.x + r.w <= hud_w && r.y + r.h <= hud_h;
    }
    const auto status = bench.feeds->status("synthetic atlas");
    std::printf("%s: fake panel %ux%u, HUD %ux%u, BC %s, map %s\n", profile.profile().car_code.c_str(),
                kPanelW, kPanelH, hud_w, hud_h, woc::bc_page_name(page), status.state.c_str());
    print_layers("panel", panel);
    print_layers("hud", hud);
    if (status.state != "showing" || !panel_map || !hud_bounds || bc_card != (page != woc::kBcOff) ||
        (f40 && (hud.size() != 1 || !f40_mask_bound(bench)))) {
        std::fprintf(stderr, "panel bench: the expected map, mask, BC card or HUD layout was not drawn\n");
        return false;
    }
    return out.empty() || (preview(out + "-panel.ppm", bench.gpu.graph("panel"), kPanelW, kPanelH) &&
                           preview(out + "-hud.ppm", bench.gpu.graph("hud"), hud_w, hud_h));
}

bool panel_refused(const woc::FullViewEngine &profile, const char *why, bool reject_mask = false)
{
    Bench bench;
    std::string err;
    if (!bench.start(profile, 480, 240, &err, reject_mask)) {
        std::fprintf(stderr, "panel bench: %s\n", err.c_str());
        return false;
    }
    bench.pump(1400);
    const auto status = bench.feeds->status("synthetic atlas");
    const auto panel = bench.visible("panel");
    const bool content = std::any_of(panel.begin(), panel.end(), [](const crs::Layer *layer) {
        return layer->params.klass == crs::Klass::Content;
    });
    const bool ok = !content && status.state == "error" && status.reason.find(why) != std::string::npos;
    std::fprintf(ok ? stdout : stderr, "required silhouette: %s (%s)\n", ok ? "panel held back" : "FAIL",
                 status.reason.c_str());
    return ok;
}

bool check_bad_mask()
{
    char temp[] = "/tmp/fullmap-panel-mask-XXXXXX";
    if (!mkdtemp(temp))
        return false;
    const std::string dir(temp), conf = dir + "/F40.conf", mask = dir + "/F40.r8";
    {
        std::ofstream out(conf);
        out << "base = vehicles/ID7.conf\ncar_code = F40\n"
            << "map_rect = 144,48,1632,672\nsafe_rect = 144,48,1632,672\n"
            << "shape_mask_required = 1\nshape_mask_overlay = 0\nshape_mask_size = 816x336\n"
            << "shape_mask = " << mask << '\n';
    }
    std::string err;
    woc::FullViewEngine profile;
    const bool missing = !profile.load_profile(conf, &err) && err.find("required silhouette mask") != std::string::npos;
    std::ofstream(mask) << "truncated";
    const bool truncated = !profile.load_profile(conf, &err) && err.find("required silhouette mask") != std::string::npos;
    {
        std::ifstream original("vehicles/masks/F40-816x336.r8", std::ios::binary);
        std::ofstream out(mask, std::ios::binary);
        out << original.rdbuf();
    }
    const bool valid = profile.load_profile(conf, &err) && profile.set_mode("panel-safe", &err);
    const bool rejected = valid && panel_refused(profile, "asset", true);
    std::remove(mask.c_str());
    const bool vanished = valid && panel_refused(profile, "required panel silhouette unavailable");
    std::remove(conf.c_str());
    rmdir(dir.c_str());
    if (!missing || !truncated || !valid)
        std::fprintf(stderr, "required silhouette: profile validation failed\n");
    return missing && truncated && valid && rejected && vanished;
}

} // namespace

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    cld::log_name = "panel-bench";
    if (argc == 2 && std::string(argv[1]) == "--check") {
        return run("vehicles/ID7.conf", "", woc::kBcTrip) &&
               run("vehicles/F40.conf", "", woc::kBcTrip) &&
               run("vehicles/F40.conf", "", woc::kBcOff, true) &&
               check_bad_mask() ? 0 : 1;
    }
    std::string profile = "vehicles/ID7.conf", out;
    int page = woc::kBcTrip;
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (i + 1 >= argc)
            return 2;
        const std::string value = argv[++i];
        if (option == "--profile")
            profile = value;
        else if (option == "--out")
            out = value;
        else if (option == "--page" && value == woc::bc_page_name(woc::bc_page_parse(value)))
            page = woc::bc_page_parse(value);
        else {
            std::fprintf(stderr, "usage: panel_bench --check | [--profile FILE] [--out PREFIX] [--page trip|tpms|media|energy|off]\n");
            return 2;
        }
    }
    return run(profile, out, page) ? 0 : 1;
}

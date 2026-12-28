// SPDX-License-Identifier: GPL-3.0-or-later
#include "stock_video_client.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "block_pack.h"
#include "log.h"
namespace woc {
// Some CarPlay maps reserve a solid right-hand pane even though the picture
// negotiated for the cluster spans the whole panel. Match a dark, neutral
// strip across the height, with a sharp transition back to real map pixels.
unsigned StockVideoClient::unpadded_map_width(const uint8_t *atlas, unsigned w, unsigned h)
{
    if (w < 64 || h < 32)
        return 0;
    const unsigned luma = atlas[(size_t)(h / 2) * w + w - 2];
    if (luma > 48)
        return 0;
    const auto is_padding = [&](unsigned x) {
        for (unsigned y = 0; y < h; y += std::max(1u, h / 48)) {
            const size_t y_row = (size_t)y * w, uv_row = (size_t)(h + y / 2) * w;
            if (std::abs((int)atlas[y_row + x] - (int)luma) > 4 ||
                std::abs((int)atlas[y_row + x + 1] - (int)luma) > 4 ||
                std::abs((int)atlas[uv_row + x / 2] - 128) > 4 ||
                std::abs((int)atlas[uv_row + (w + x) / 2] - 128) > 4)
                return false;
        }
        return true;
    };
    unsigned x = w;
    while (x > 2 && is_padding(x - 2)) {
        x -= 2;
        if (w - x > w * 30 / 100)
            return 0;
    }
    if (w - x < w * 8 / 100)
        return 0;
    // Ignore the few pixels of compression ringing at the frame boundary.
    return (x - 4) & ~3u;
}

StockVideoClient::StockVideoClient(const std::string &app, const std::string &socket)
    : cr::Client(app, socket)
{
    cr::Client::on_error = [this](const std::string &op, uint32_t ref, const std::string &why) {
        uint32_t mapped = ref;
        bool owned = false;
        for (auto &kv : videos_) if (kv.first == ref || kv.second.asset == ref || (kv.second.mask && kv.second.mask == ref)) {
            mapped = kv.first; owned = true; kv.second.failed = true; visibility(kv.first, kv.second); break;
        }
        if (on_error) on_error(owned ? "layer" : op, mapped, owned ? "FULLMAP stock effect " + op + ": " + why : why);
    };
}
bool StockVideoClient::needs_effect(const cr::LayerOptions &lo, const cr::VideoOptions &v)
{
    (void)lo;
    return v.external_mask || v.fit || v.corner_rx || v.corner_ry || v.shape_arch ||
        v.shape_trx || v.shape_try || v.shape_brx || v.shape_bry || v.shape_fade_top ||
        v.shape_fade_bottom || v.shape_feather_top || v.shape_fade_black || v.alert_strength;
}
std::vector<float> StockVideoClient::crop(const cr::LayerOptions &lo, const cr::VideoOptions &v,
                                         unsigned content_width, unsigned zoom_pct)
{
    std::vector<float> c{1, 1, 0, 0};
    if ((v.fit == 1 || content_width) && v.w && v.h && lo.w && lo.h) {
        const unsigned width = content_width ? content_width : v.w;
        const double fa = (double)width / v.h, qa = (double)lo.w / lo.h;
        c[0] = (float)width / v.w;
        if (fa > qa) {
            c[0] = (float)(qa * v.h / v.w);
            c[2] = ((float)width / v.w - c[0]) * 0.5f;
        } else {
            c[1] = (float)(fa / qa);
            // Preserve the low position marker while trimming the top of
            // the active picture to match the panel aspect ratio.
            c[3] = (1 - c[1]) * (content_width ? 1.0f : 0.5f);
        }
    }
    if (zoom_pct > 100) {
        const float scale = 100.0f / zoom_pct;
        // Zoom the active picture about its bottom centre. The quad and mask stay fixed.
        c[2] += (1 - scale) * c[0] * 0.5f;
        c[3] += (1 - scale) * c[1];
        c[0] *= scale;
        c[1] *= scale;
    }
    // The byte atlas is block-padded; sample only the original picture.
    const unsigned padded_h = (v.h + 3u) & ~3u;
    if (padded_h) { c[1] *= (float)v.h / padded_h; c[3] *= (float)v.h / padded_h; }
    return c;
}
uint32_t StockVideoClient::video(const cr::LayerOptions &lo, const cr::VideoOptions &vo, crk::PanelEdge edge,
                                 unsigned zoom_pct, bool static_edge)
{
    if (zoom_pct <= 100 && edge == crk::PanelEdge::None && !needs_effect(lo, vo)) return cr::Client::video(lo, vo);
    // Never truncate a non-block-aligned picture or lose its transparency.
    if (!vo.w || vo.h < 2 || vo.w > 1920 || vo.h > 720 || vo.w % 4 || vo.h % 2 ||
        !lo.w || !lo.h || lo.w > 1920 || lo.h > 720 || videos_.size() >= 16) return 0;
    cr::AssetOptions ao;
    ao.target = lo.target; ao.w = crk::block_texels_w(vo.w); ao.h = crk::block_texels_h((vo.h + 3u) & ~3u);
    // Packed bytes require nearest sampling, never bilinear color filtering.
    const uint32_t asset = cr::Client::asset(ao);
    if (!asset) return 0;
    cr::EffectOptions eo;
    eo.fs = crk::map_edge_block_shader(edge, static_edge);
    cr::LayerOptions hidden = lo; hidden.visible = false;
    const uint32_t ref = cr::Client::effect(hidden, eo);
    if (!ref) { cr::Client::drop(asset); return 0; }
    Video &v = videos_[ref]; v.asset = asset; v.lo = lo; v.vo = vo;
    v.zoom_pct = zoom_pct;
    cr::Client::bind(ref, "u_image", asset);
    // RAMSES19 requires a valid texture even for an inactive sampler.
    cr::Client::bind(ref, "u_mask", asset);
    cr::Client::uniform(ref, "u_mask_on", {0});
    if (edge == crk::PanelEdge::AuraContourAdjusted)
        cr::Client::uniform(ref, "u_aura_panel", {(float)lo.x, (float)lo.y, (float)lo.w, (float)lo.h});
    else if (edge != crk::PanelEdge::None && edge != crk::PanelEdge::AuraContour && !static_edge)
        cr::Client::uniform(ref, "u_panel_edge", {static_cast<float>(edge)});
    uniforms(ref, v);
    return ref;
}
void StockVideoClient::uniforms(uint32_t ref, Video &v)
{
    const auto &o = v.vo;
    cr::Client::uniform(ref, "u_size", {(float)o.w, (float)((o.h + 3u) & ~3u)});
    cr::Client::uniform(ref, "u_opacity", {v.lo.opacity});
    cr::Client::uniform(ref, "u_corners", {v.lo.w / 2.0f, v.lo.h / 2.0f, (float)o.corner_rx, (float)o.corner_ry});
    cr::Client::uniform(ref, "u_shape", {(float)o.shape_trx, (float)o.shape_try, (float)o.shape_brx, (float)o.shape_bry});
    cr::Client::uniform(ref, "u_arch", {(float)o.shape_arch});
    cr::Client::uniform(ref, "u_fade", {(float)o.shape_fade_top, (float)o.shape_fade_bottom,
                                     (float)o.shape_feather_top, o.shape_fade_black ? 1.0f : 0.0f});
    cr::Client::uniform(ref, "u_crop", crop(v.lo, o, v.content_width, v.zoom_pct));
    alert_uniform(ref, v);
}
void StockVideoClient::alert_uniform(uint32_t ref, Video &v)
{
    float s = 0;
    if (v.vo.alert_strength && v.vo.alert_band && v.vo.alert_hz_x10) {
        const double hz = v.vo.alert_hz_x10 / 10.0;
        const int64_t period = (int64_t)std::lround(1000.0 / hz);
        const double t = period > 0 ? (now_ms_ % period) / 1000.0 : 0;
        const double pulse = 0.5 - 0.5 * std::cos(6.283185307179586 * hz * t);
        s = (float)(v.vo.alert_strength / 255.0 * (0.55 + 0.45 * pulse));
    }
    cr::Client::uniform(ref, "u_alert", {s, (float)v.vo.alert_band, (float)v.vo.alert_bottom, 0});
    v.alert_ms = now_ms_;
}
void StockVideoClient::visibility(uint32_t ref, Video &v)
{
    const bool visible = !v.failed && v.lo.visible && v.have && now_ms_ - v.seen_ms < (int64_t)v.vo.stall_ms;
    if (visible != v.shown) {
        cr::LayerOptions lo = v.lo; lo.visible = visible;
        cr::Client::set(ref, lo); v.shown = visible;
    }
}
void StockVideoClient::poll(int64_t now_ms)
{
    now_ms_ = now_ms;
    if (!connected()) for (auto &kv : videos_) kv.second.failed = false;
    cr::Client::poll(now_ms);
    for (auto &kv : videos_) {
        if (kv.second.pending && connected()) upload(kv.first, kv.second);
        visibility(kv.first, kv.second);
        if (kv.second.vo.alert_strength && now_ms - kv.second.alert_ms >= 100) alert_uniform(kv.first, kv.second);
    }
}
void StockVideoClient::set(uint32_t ref, const cr::LayerOptions &lo)
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) { cr::Client::set(ref, lo); return; }
    Video &v = i->second;
    const bool moved = lo.w != v.lo.w || lo.h != v.lo.h;
    v.lo = lo;
    cr::LayerOptions shown = lo;
    shown.visible = !v.failed && lo.visible && v.have && now_ms_ - v.seen_ms < (int64_t)v.vo.stall_ms;
    v.shown = shown.visible; cr::Client::set(ref, shown);
    cr::Client::uniform(ref, "u_opacity", {lo.opacity});
    if (moved) uniforms(ref, v);
}
void StockVideoClient::drop(uint32_t ref)
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) { cr::Client::drop(ref); return; }
    const uint32_t asset = i->second.asset;
    cr::Client::drop(ref); // sampler owner first, then its backing texture
    cr::Client::drop(asset); videos_.erase(i);
}
void StockVideoClient::bind(uint32_t ref, const std::string &sampler, uint32_t asset, uint32_t part)
{
    cr::Client::bind(ref, sampler, asset, part);
    auto v = videos_.find(ref);
    if (v != videos_.end() && sampler == "u_mask") {
        v->second.mask = asset;
        cr::Client::uniform(ref, "u_mask_on", {1});
    }
}
void StockVideoClient::alert(uint32_t ref, uint32_t strength, uint32_t band, uint32_t hz_x10, uint32_t bottom)
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) { cr::Client::alert(ref, strength, band, hz_x10, bottom); return; }
    auto &v = i->second;
    v.vo.alert_strength = std::min(strength, 255u); v.vo.alert_band = std::min(band, 400u);
    v.vo.alert_hz_x10 = hz_x10; v.vo.alert_bottom = bottom; alert_uniform(ref, v);
}
bool StockVideoClient::frame(uint32_t ref, const uint8_t *atlas, size_t n, uint64_t id)
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) return cr::Client::frame(ref, atlas, n, id);
    return frame_effect(ref, i->second, atlas, n, nullptr);
}
bool StockVideoClient::frame_effect(uint32_t ref, Video &v, const uint8_t *atlas, size_t n,
                                    std::vector<uint8_t> *owned)
{
    if (!connected() || v.failed || !atlas || n != frame_bytes(ref)) return false;
    v.seen_ms = now_ms_;
    const bool same = v.raw.size() == n && !std::memcmp(atlas, v.raw.data(), n);
    // Observe before upload throttling so alternating edges cannot be
    // mistaken for a stable crop by sampling only one phase.
    if (auto_right_crop(v)) {
        if (!same || !v.right_padding.initialized())
            v.right_padding.observe(unpadded_map_width(atlas, v.vo.w, v.vo.h));
        else
            v.right_padding.repeat();
    }
    if (same) {
        if (!v.pending && v.right_padding.initialized())
            apply_right_crop(ref, v, v.right_padding.width());
        visibility(ref, v);
        return true;
    }
    if (owned) {
        v.raw.swap(*owned);
        owned->resize(n);
    } else {
        v.raw.assign(atlas, atlas + n);
    }
    v.pending = true;
    upload(ref, v); visibility(ref, v); return true;
}
bool StockVideoClient::auto_right_crop(const Video &v)
{
    return v.lo.target == "panel" && v.lo.klass == "content" && v.vo.shape_arch == 400;
}
void StockVideoClient::apply_right_crop(uint32_t ref, Video &v, unsigned width)
{
    if (width == v.content_width) return;
    v.content_width = width;
    cr::Client::uniform(ref, "u_crop", crop(v.lo, v.vo, width, v.zoom_pct));
    if (width)
        log_info("render: fullscreen map uses %u of %u columns (right-hand source padding)", width, v.vo.w);
    else
        log_info("render: fullscreen map is using its original source width");
}
void StockVideoClient::reset_right_padding(uint32_t ref)
{
    auto i = videos_.find(ref);
    if (i != videos_.end())
        i->second.right_padding = RightPadding();
}
bool StockVideoClient::upload(uint32_t ref, Video &v)
{
    // ~0.5MB fullscreen updates at <=10Hz share the stock 5.5MB/s budget
    // with cards/other clients. Keep only newest raw pixels between ticks;
    // never compress a 30Hz source merely to overwrite its unsent update.
    const unsigned fps = v.vo.fps ? std::min(v.vo.fps, 10u) : 10u;
    const int64_t interval = (1000 + fps - 1) / fps;
    if (v.failed || (v.pack_ms >= 0 && now_ms_ - v.pack_ms < interval)) return false;
    const unsigned ph = (v.vo.h + 3u) & ~3u;
    const uint8_t *source = v.raw.data();
    if (ph != v.vo.h) {
        const size_t w = v.vo.w, h = v.vo.h;
        v.padded.resize(w * ph * 3 / 2);
        for (size_t y = 0; y < ph; y++)
            std::memcpy(&v.padded[y * w], &v.raw[std::min(y, h - 1) * w], w);
        for (size_t y = 0; y < ph / 2; y++)
            std::memcpy(&v.padded[w * ph + y * w], &v.raw[w * h + std::min(y, h / 2 - 1) * w], w);
        source = v.padded.data();
    }
    v.scratch.resize(crk::block_bytes(v.vo.w, ph));
    auto &packed = v.scratch;
    crk::pack_blocks(source, v.vo.w, ph, packed.data(), 1);
    // Stock Asset::stage uses the shared UploadPacer. Client::pixels keeps
    // newest texture pixels and bounded dirty regions, never a frame queue.
    if (v.packed.size() == packed.size()) {
        const unsigned w = crk::block_texels_w(v.vo.w), h = crk::block_texels_h(ph);
        unsigned x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
            const size_t at = ((size_t)y * w + x) * 4;
            if (std::memcmp(&packed[at], &v.packed[at], 4)) {
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1);
            }
        }
        if (x1 > x0 && y1 > y0) {
            auto &rect = v.rect;
            rect.resize((size_t)(x1 - x0) * (y1 - y0) * 4);
            for (unsigned y = y0; y < y1; y++)
                std::memcpy(&rect[(size_t)(y - y0) * (x1 - x0) * 4], &packed[((size_t)y * w + x0) * 4], (x1 - x0) * 4);
            cr::FrameRect r{(uint16_t)x0, (uint16_t)y0, (uint16_t)(x1 - x0), (uint16_t)(y1 - y0)};
            if (!cr::Client::pixels(v.asset, {r}, rect.data(), rect.size())) return false;
        }
    } else if (!cr::Client::pixels(v.asset, {}, packed.data(), packed.size())) return false;
    if (v.right_padding.initialized())
        apply_right_crop(ref, v, v.right_padding.width());
    v.packed.swap(packed); v.have = true; v.pending = false; v.pack_ms = now_ms_;
    visibility(ref, v); return true;
}
bool StockVideoClient::frame(uint32_t ref, std::vector<uint8_t> *atlas, uint64_t id)
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) return cr::Client::frame(ref, atlas, id);
    return atlas && frame_effect(ref, i->second, atlas->data(), atlas->size(), atlas);
}
bool StockVideoClient::repeat(uint32_t ref, uint64_t id, bool decoded_repeat)
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) return cr::Client::repeat(ref, id);
    Video &v = i->second;
    if (!connected() || v.failed || !v.have) return false;
    if (decoded_repeat && v.right_padding.initialized()) {
        const unsigned width = v.right_padding.repeat();
        // If the newest picture is pending, its geometry goes with its upload.
        if (!v.pending)
            apply_right_crop(ref, v, width);
    }
    v.seen_ms = now_ms_; visibility(ref, v); return true;
}
bool StockVideoClient::latest(uint32_t ref, std::vector<uint8_t> *out) const
{
    auto i = videos_.find(ref);
    if (i == videos_.end()) return cr::Client::latest(ref, out);
    if (!out || i->second.raw.empty()) return false;
    *out = i->second.raw; return true;
}
const uint8_t *StockVideoClient::retained_atlas(uint32_t ref, size_t bytes) const
{
    auto i = videos_.find(ref);
    if (i == videos_.end() || !bytes || i->second.raw.size() != bytes) return nullptr;
    return i->second.raw.data();
}
bool StockVideoClient::frame_waiting(uint32_t ref) const
{ auto i = videos_.find(ref); return i == videos_.end() ? cr::Client::frame_waiting(ref) : i->second.pending; }
bool StockVideoClient::frame_submitted(uint32_t ref) const
{
    const auto video = videos_.find(ref);
    if (video == videos_.end())
        return cr::Client::frame_submitted(ref);
    // The effect submits frames as asset pixels, without a video frame message.
    return connected() && video->second.have && !video->second.failed;
}
size_t StockVideoClient::frame_bytes(uint32_t ref) const
{
    auto i = videos_.find(ref);
    return i == videos_.end() ? cr::Client::frame_bytes(ref) : (size_t)i->second.vo.w * i->second.vo.h * 3 / 2;
}
}

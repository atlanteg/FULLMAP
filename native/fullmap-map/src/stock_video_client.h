// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FULLMAP_STOCK_VIDEO_CLIENT_H
#define FULLMAP_STOCK_VIDEO_CLIENT_H
#include "cluster_render/client.h"
#include "block_pack.h"
#include "right_padding.h"
namespace woc {
// Producer-only adaptation: exact FULLMAP shaders on an unchanged stock
// protocol-1 renderer. Plain videos keep the ordinary renderer video route.
class StockVideoClient : public cr::Client {
public:
    explicit StockVideoClient(const std::string &, const std::string & = cr::kDefaultSocket);
    // Includes paired-asset errors, translated to their public effect ref.
    std::function<void(const std::string &, uint32_t, const std::string &)> on_error;
    uint32_t video(const cr::LayerOptions &, const cr::VideoOptions &, crk::PanelEdge edge = crk::PanelEdge::None,
                   unsigned zoom_pct = 100, bool static_edge = false);
    void poll(int64_t);
    void set(uint32_t, const cr::LayerOptions &);
    void drop(uint32_t);
    void bind(uint32_t, const std::string &, uint32_t, uint32_t part = 0);
    void alert(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t bottom = 0);
    bool frame(uint32_t, const uint8_t *, size_t, uint64_t);
    bool frame(uint32_t, std::vector<uint8_t> *, uint64_t);
    bool repeat(uint32_t, uint64_t, bool decoded_repeat = true);
    void reset_right_padding(uint32_t);
    bool latest(uint32_t, std::vector<uint8_t> *) const;
    // Retained input of an effect video. Valid until the layer takes another
    // frame or is dropped. Ordinary video frames still use latest().
    const uint8_t *retained_atlas(uint32_t ref, size_t bytes) const;
    bool frame_waiting(uint32_t) const;
    bool frame_submitted(uint32_t ref) const;
    size_t frame_bytes(uint32_t) const;
    static bool needs_effect(const cr::LayerOptions &, const cr::VideoOptions &);
    static std::vector<float> crop(const cr::LayerOptions &, const cr::VideoOptions &, unsigned content_width = 0,
                                   unsigned zoom_pct = 100);
    static unsigned unpadded_map_width(const uint8_t *atlas, unsigned width, unsigned height);
private:
    struct Video {
        uint32_t asset = 0, mask = 0;
        cr::LayerOptions lo;
        cr::VideoOptions vo;
        unsigned content_width = 0;
        unsigned zoom_pct = 100;
        RightPadding right_padding;
        std::vector<uint8_t> raw, packed, scratch, rect, padded;
        int64_t seen_ms = 0, alert_ms = -1, pack_ms = -1;
        bool have = false, shown = false, failed = false, pending = false;
    };
    std::map<uint32_t, Video> videos_;
    int64_t now_ms_ = 0;
    void uniforms(uint32_t, Video &);
    void visibility(uint32_t, Video &);
    void alert_uniform(uint32_t, Video &);
    static bool auto_right_crop(const Video &);
    void apply_right_crop(uint32_t, Video &, unsigned);
    bool frame_effect(uint32_t, Video &, const uint8_t *, size_t, std::vector<uint8_t> *);
    bool upload(uint32_t, Video &);
};
}
#endif

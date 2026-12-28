// SPDX-License-Identifier: GPL-3.0-or-later
#include "panel_renderer_history.h"
#include "map_transition.h"

#include <cassert>
#include <cstdlib>
#include <fstream>
#include <unistd.h>

using namespace woc;
using Renderer = Id7PanelRenderer;

static void expect(const PanelRendererHistory &history, Renderer renderer, const char *result)
{
    assert(history.result(renderer) == std::string(result));
}

int main()
{
    char dir[] = "/tmp/fullmap-panel-results-XXXXXX";
    assert(mkdtemp(dir));
    const std::string path = std::string(dir) + "/results";
    const std::string version = "3.1.23 versions/0.11.3";
    PanelRendererHistory normal(path, version, Renderer::Default);
    MapPresentation panel;
    panel.layer = 42;
    panel.connected = true;
    panel.target = "panel";
    panel.layer_state = "shown";
    panel.frame_submitted = true;
    panel.rendering = "unobservable";

    normal.guarded_link_loss(1, panel.layer);  // a stored lock is not an observation
    for (int64_t now = 1000; now <= 32000; now += 1000)
        normal.observe(now, panel.layer, panel, Dcsm2Link::Ready, now);
    normal.guarded_link_loss(32001, panel.layer);
    expect(normal, Renderer::Default, "untested");
    assert(access(path.c_str(), F_OK) != 0);

    panel.rendering = "verified";
    const auto present = [&](PanelRendererHistory &history, int64_t start, int64_t end) {
        // This phone sends a new (possibly identical) frame every ten seconds.
        for (int64_t now = start; now <= end; now += 1000)
            history.observe(now, panel.layer, panel, Dcsm2Link::Ready, now - (now - start) % 10000);
    };
    present(normal, 40000, 69000);
    expect(normal, Renderer::Default, "untested");
    normal.observe(70000, panel.layer, panel, Dcsm2Link::Ready, 70000);
    expect(normal, Renderer::Default, "worked");
    normal.guarded_link_loss(70001, 43);  // a different layer cannot overwrite the result
    expect(normal, Renderer::Default, "worked");
    normal.observe(71000, panel.layer, panel, Dcsm2Link::Ready, 71000);
    normal.guarded_link_loss(72000, panel.layer);
    expect(normal, Renderer::Default, "link-lost");

    PanelRendererHistory previous(path, version, Renderer::Compatibility);
    expect(previous, Renderer::Default, "link-lost");
    expect(previous, Renderer::Compatibility, "untested");
    present(previous, 80000, 101000);
    present(previous, 110000, 132000);  // the long gap starts the 30 seconds over
    expect(previous, Renderer::Compatibility, "untested");
    previous.observe(133000, panel.layer, panel, Dcsm2Link::Unknown, 133000);
    present(previous, 134000, 163000);
    expect(previous, Renderer::Compatibility, "untested");
    previous.observe(164000, panel.layer, panel, Dcsm2Link::Ready, 164000);
    expect(previous, Renderer::Compatibility, "worked");

    PanelRendererHistory aura(path, version, Renderer::AuraMap);
    expect(aura, Renderer::Default, "link-lost");
    expect(aura, Renderer::Compatibility, "worked");
    for (int64_t now = 170000; now <= 201000; now += 1000)
        aura.observe(now, panel.layer, panel, Dcsm2Link::Ready, 170000);
    aura.guarded_link_loss(201001, panel.layer);  // only a stale frame remains
    expect(aura, Renderer::AuraMap, "untested");
    panel.frame_submitted = false;
    present(aura, 210000, 241000);
    aura.guarded_link_loss(241001, panel.layer);
    expect(aura, Renderer::AuraMap, "untested");
    panel.frame_submitted = true;
    panel.target = "map";
    present(aura, 250000, 281000);
    expect(aura, Renderer::AuraMap, "untested");
    panel.target = "panel";
    aura.observe(282000, panel.layer, panel, Dcsm2Link::Ready, 282000);
    aura.observe(283000, 0, panel, Dcsm2Link::Ready, 283000);  // manual exit or Turn View
    aura.guarded_link_loss(283001, panel.layer);
    expect(aura, Renderer::AuraMap, "untested");

    PanelRendererHistory upgraded(path, "3.1.23 versions/0.11.4", Renderer::Default);
    expect(upgraded, Renderer::Default, "untested");
    std::ofstream(path) << "1 " << version << "\nLW?\n";
    PanelRendererHistory invalid(path, version, Renderer::Default);
    expect(invalid, Renderer::Default, "untested");
    expect(invalid, Renderer::Compatibility, "untested");
    assert(unlink(path.c_str()) == 0);
    assert(rmdir(dir) == 0);
}

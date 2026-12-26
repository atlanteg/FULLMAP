// SPDX-License-Identifier: GPL-3.0-or-later
#include "turnview_yield.h"
#include <cstdio>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
using woc::TurnViewYield;
using woc::Dcsm2Link;
static int failures;
static void ok(const char *n, bool yes) { std::printf("%s %s\n",yes?"ok":"FAIL",n); if(!yes)++failures; }
static std::string snapshot(const std::string &rows = "") {
 return "upload: cap 5500 KB/s (ceiling 5500): ceiling\ntarget map: slot 0x100: idle\ntarget panel: slot 0x203: idle\n"+rows;
}
int main() {
 bool hit=false;
 const std::string shown=snapshot("layer 7 video of turnview on map, content z 0: shown\n");
 const std::string wait=snapshot("layer 9 image of iteriodev-turnview on panel, overlay z 20: waiting - target waiting: scene id in use\n");
 const std::string clear=snapshot("layer 7 video of turnview on map, content z 0: hidden\n");
 ok("native camera client yields",TurnViewYield::parse(shown,&hit)&&hit);
 ok("visible overlay waiting for FULLMAP yields, no deadlock",TurnViewYield::parse(wait,&hit)&&hit);
 ok("TurnView on HUD leaves cluster alone",TurnViewYield::parse(snapshot("layer 1 video of turnview on hud, content z 0: shown\n"),&hit)&&!hit);
 ok("TurnView on the central screen leaves cluster alone",TurnViewYield::parse(snapshot("layer 1 video of turnview on cid, content z 0: shown\n"),&hit)&&!hit);
 ok("another client with a matching substring is ignored",TurnViewYield::parse(snapshot("layer 1 video of myturnview on map, content z 0: shown\n"),&hit)&&!hit);
 ok("hidden TurnView is inactive",TurnViewYield::parse(clear,&hit)&&!hit);
 ok("stalled/error TurnView does not blank working map",TurnViewYield::parse(snapshot("layer 1 video of turnview on map, content z 0: stalled\nlayer 2 image of iteriodev-turnview on map, overlay z 20: error - no video\n"),&hit)&&!hit);
 ok("settings JSON cannot masquerade as renderer state",!TurnViewYield::parse("{\"enabled\":true,\"picture\":\"cluster\"}\n",&hit));
 ok("truncated file rejected",!TurnViewYield::parse(shown.substr(0,shown.size()-1),&hit));
 ok("unknown relevant layer state rejected",!TurnViewYield::parse(snapshot("layer 7 video of turnview on map, content z 0: unknown\n"),&hit));
 TurnViewYield link(true);
 link.observe(snapshot("dcsm: Dcsm2 not available yet; subscription: no answer yet\n"), "boot", 0);
 ok("Dcsm2 not yet available is not a confirmed loss", link.dcsm2_link() == Dcsm2Link::Unknown);
 link.observe(snapshot("dcsm: Dcsm2 available for 1 s; subscription: no answer yet\n"), "early", 1000);
 ok("Dcsm2 must be stable before the fullscreen layer starts", link.dcsm2_link() == Dcsm2Link::Starting);
 link.observe(snapshot("dcsm: Dcsm2 available for 2 s; subscription: event 0x8007 accepted\n"), "ready", 2000);
 ok("a stable Dcsm2 link permits fullscreen", link.dcsm2_link() == Dcsm2Link::Ready);
 link.observe(snapshot("dcsm: Dcsm2 not available for 0 s; subscription: no answer yet\n"), "lost", 3000);
 ok("a fresh renderer snapshot identifies an explicit Dcsm2 loss", link.dcsm2_link() == Dcsm2Link::Lost);
 link.unavailable();
 ok("an unreadable snapshot cannot make a stale link loss authoritative", link.dcsm2_link() == Dcsm2Link::Unknown);
 TurnViewYield guard(true);
 guard.observe(snapshot("loss guard: other-fullmap-map quarantined until the next ignition cycle: other app\n"
                        "loss guard: the apps let back one at a time; let in last: another-app\n"),
               "queue", 0);
 ok("readmission is separate from FULLMAP quarantine", guard.renderer_recovering() && guard.renderer_quarantine().empty());
 guard.observe(snapshot("loss guard: fullmap-map quarantined until the next ignition cycle: repeated restarts\n"),
               "blocked", 1000);
 ok("the official guard is visible without a cluster client", !guard.renderer_recovering() &&
    guard.renderer_quarantine() == "repeated restarts");
 guard.unavailable();
 ok("a read error does not clear the shared guard", guard.renderer_quarantine() == "repeated restarts");
 guard.observe(clear, "free", 2000);
 ok("a fresh clear snapshot permits recovery including on old renderers", guard.renderer_quarantine().empty() &&
    !guard.renderer_recovering());
 TurnViewYield y(true);
 ok("no TurnView installed does not prevent normal map startup",y.cluster_enabled());
 y.observe(shown,"a",0);ok("yield immediate, requested switch kept",y.paused()&&y.cluster_requested()&&!y.cluster_enabled());
 y.unavailable();y.observe("bad","b",1000);ok("errors and malformed snapshots preserve yield",y.paused());
 y.observe(clear,"c",2000);y.observe(clear,"c",4000);ok("same snapshot cannot prematurely resume",y.paused());
 y.set_cluster(false);y.observe(clear,"d",5000);ok("manual off respected after TurnView ends",!y.paused()&&!y.cluster_enabled()&&!y.cluster_requested());
 y.observe(wait,"e",6000);y.set_cluster(true);ok("manual on during TurnView remembers desire without conflict",y.paused()&&y.cluster_requested()&&!y.cluster_enabled());
 y.observe(clear,"f",7000);y.unavailable();y.observe(clear,"g",8000);ok("read error resets clear hysteresis",y.paused());
 y.observe(clear,"h",9000);ok("two new clear snapshots restore latest user choice",!y.paused()&&y.cluster_enabled());
 const std::string p="/tmp/fullmap-turnview-yield-"+std::to_string(getpid());
 unlink(p.c_str());TurnViewYield f(true,p);f.poll(0);ok("missing status at startup remains optional",f.cluster_enabled());
 {std::ofstream out(p);out<<shown;}chmod(p.c_str(),0644);f.poll(300);ok("regular readable atomic-style snapshot observed",f.paused());
 const std::string other=p+".new";{std::ofstream out(other);out<<clear;}chmod(other.c_str(),0644);rename(other.c_str(),p.c_str());f.poll(600);ok("atomic replacement clear waits for confirmation",f.paused());
 unlink(p.c_str());
 const bool linked = symlink("/etc/passwd", p.c_str()) == 0;
 f.poll(1000);
 ok("symlink rejected without dropping prior yield", linked && f.paused());
 unlink(p.c_str());
 std::printf("%d failures\n",failures);return failures?1:0;
}

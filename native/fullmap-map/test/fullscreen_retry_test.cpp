// SPDX-License-Identifier: GPL-3.0-or-later
#include "fullscreen_retry.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <unistd.h>

using namespace woc;

int main()
{
    char dir[] = "/tmp/fullmap-fullscreen-retry-XXXXXX";
    assert(mkdtemp(dir));
    const std::string lock = std::string(dir) + "/panel_lock";
    const std::string request = lock + ".retry";
    const std::string first = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
    const std::string second = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeef";
    const std::string third = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeee0";
    using Action = FullscreenRetry::Action;
    std::string err;
    const MapPresentation blank;

    FullscreenRetry normal(lock, first, true);
    assert(!normal.locked() && !normal.arm(true, &err));
    assert(normal.record_lock(&err));
    assert(!normal.arm(false, &err));
    assert(normal.arm(true, &err) && normal.arm(true, &err));
    assert(normal.locked() && std::string(normal.status()) == "armed");
    assert(std::string(normal.outcome()).empty());
    assert(normal.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::None);

    FullscreenRetry same_boot(lock, first, true);
    assert(same_boot.locked() && std::string(same_boot.status()) == "armed");
    assert(same_boot.observe(1000, Dcsm2Link::Ready, true, true, blank) == Action::None);
    assert(access(request.c_str(), F_OK) == 0);

    FullscreenRetry next_boot(lock, second, true);
    assert(next_boot.locked() && std::string(next_boot.status()) == "waiting");
    assert(access(request.c_str(), F_OK) == 0);
    assert(next_boot.observe(1000, Dcsm2Link::Ready, true, true, blank, true) == Action::None);
    assert(next_boot.waiting() && access(request.c_str(), F_OK) == 0);

    FullscreenRetry resumed(lock, second, true);
    assert(resumed.waiting());
    assert(resumed.observe(2000, Dcsm2Link::Ready, true, true, blank, true) == Action::None);
    assert(next_boot.observe(2000, Dcsm2Link::Starting, true, true, blank) == Action::None);
    assert(next_boot.observe(3000, Dcsm2Link::Ready, false, true, blank) == Action::None);
    assert(next_boot.observe(4000, Dcsm2Link::Ready, true, false, blank) == Action::None);
    assert(next_boot.observe(5000, Dcsm2Link::Ready, true, true, blank) == Action::Start);
    assert(next_boot.trying() && access(lock.c_str(), F_OK) == 0 && access(request.c_str(), F_OK) != 0);

    FullscreenRetry interrupted(lock, second, true);
    assert(interrupted.locked() && std::string(interrupted.status()) == "locked");
    assert(interrupted.observe(6000, Dcsm2Link::Ready, true, true, blank) == Action::None);
    assert(next_boot.observe(6500, Dcsm2Link::Lost, true, true, blank) == Action::Relock);
    assert(next_boot.observe(7000, Dcsm2Link::Ready, true, true, blank) == Action::None);
    assert(next_boot.locked() && access(lock.c_str(), F_OK) == 0);
    assert(std::string(next_boot.outcome()) == "failed");

    assert(interrupted.arm(true, &err));
    FullscreenRetry success(lock, third, true);
    assert(success.observe(8000, Dcsm2Link::Ready, true, true, blank) == Action::Start);
    MapPresentation shown;
    shown.target = "panel";
    shown.layer = 12;
    shown.layer_state = "shown";
    shown.connected = shown.frame_submitted = true;
    assert(success.observe(9000, Dcsm2Link::Ready, true, true, shown) == Action::None);
    assert(success.observe(38999, Dcsm2Link::Ready, true, true, shown) == Action::None);
    assert(success.observe(39000, Dcsm2Link::Unknown, true, true, shown) == Action::None);
    assert(success.observe(40000, Dcsm2Link::Ready, true, true, shown) == Action::None);
    assert(success.observe(70000, Dcsm2Link::Ready, true, true, shown) == Action::Confirm);
    assert(!success.locked() && access(lock.c_str(), F_OK) != 0);
    assert(std::string(success.outcome()) == "confirmed");

    assert(success.record_lock(&err) && success.arm(true, &err));
    assert(std::string(success.outcome()).empty());
    FullscreenRetry verifying(lock, first, true);
    assert(verifying.observe(1000, Dcsm2Link::Ready, true, true, blank) == Action::Start);
    // A global guard can intervene between the clear snapshot and our hello.
    assert(verifying.observe(93000, Dcsm2Link::Ready, true, true, blank, true) == Action::None);
    assert(verifying.trying());
    shown.rendering = "checking";
    assert(verifying.observe(94000, Dcsm2Link::Ready, true, true, shown) == Action::None);
    assert(verifying.observe(124001, Dcsm2Link::Ready, true, true, shown) == Action::None);
    shown.rendering = "verified";
    assert(verifying.observe(125000, Dcsm2Link::Ready, true, true, shown) == Action::None);
    assert(verifying.observe(155000, Dcsm2Link::Ready, true, true, shown) == Action::Confirm);

    assert(verifying.record_lock(&err) && verifying.arm(true, &err));
    FullscreenRetry unobservable(lock, second, true);
    assert(unobservable.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::Start);
    shown.rendering = "unobservable";
    assert(unobservable.observe(1000, Dcsm2Link::Ready, true, true, shown) == Action::None);
    assert(unobservable.observe(31000, Dcsm2Link::Ready, true, true, shown) == Action::Confirm);

    assert(unobservable.record_lock(&err) && unobservable.arm(true, &err));
    FullscreenRetry held(lock, third, true);
    assert(held.waiting());
    FullscreenRetry following_boot(lock, first, true);
    assert(following_boot.locked() && !following_boot.waiting() && access(request.c_str(), F_OK) != 0);

    assert(following_boot.arm(true, &err));
    FullscreenRetry waiting_without_grant(lock, second, true);
    assert(waiting_without_grant.waiting() && unlink(request.c_str()) == 0);
    assert(waiting_without_grant.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::Relock);
    assert(waiting_without_grant.locked());

    assert(waiting_without_grant.arm(true, &err));
    FullscreenRetry standard(lock, first, false);
    assert(standard.locked() && access(request.c_str(), F_OK) != 0);
    assert(standard.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::None);

    { std::ofstream malformed(request); malformed << "not-a-boot-id\n"; }
    FullscreenRetry invalid(lock, second, true);
    assert(invalid.locked() && invalid.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::None);
    FullscreenRetry unreadable_boot(lock, "", true);
    assert(!unreadable_boot.arm(true, &err));
    assert(invalid.arm(true, &err));
    FullscreenRetry layer_changed(lock, third, true);
    assert(layer_changed.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::Start);
    assert(layer_changed.observe(1000, Dcsm2Link::Ready, true, true, shown) == Action::None);
    shown.layer++;
    assert(layer_changed.observe(2000, Dcsm2Link::Ready, true, true, shown) == Action::Relock);
    assert(layer_changed.arm(true, &err));
    FullscreenRetry no_frame(lock, first, true);
    assert(no_frame.observe(0, Dcsm2Link::Ready, true, true, blank) == Action::Start);
    assert(no_frame.observe(90000, Dcsm2Link::Ready, true, true, blank) == Action::Relock);
    assert(std::string(no_frame.outcome()) == "failed");
    assert(no_frame.arm(true, &err) && std::string(no_frame.outcome()).empty());
    assert(unlink(request.c_str()) == 0);

    assert(unlink(lock.c_str()) == 0);
    assert(rmdir(dir) == 0);
    std::puts("Fullscreen retry: persistent boot gate, single attempt, relock, and confirmation passed");
}

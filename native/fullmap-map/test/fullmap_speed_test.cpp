// SPDX-License-Identifier: GPL-3.0-or-later
#include "speed_overlay.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <queue>
#include <unistd.h>
#include <vector>
using namespace woc;
struct Box { int x0=10000,y0=10000,x1=-1,y1=-1; };
static bool white(const std::vector<uint8_t> &p,int i) {
    return p[i*4]>=245&&p[i*4+1]>=245&&p[i*4+2]>=245&&p[i*4+3]>=245;
}
static Box bounds(const std::vector<uint8_t> &p,int w,int h) {
    Box b;
    for(int y=0;y<h;y++)for(int x=0;x<w;x++)if(white(p,y*w+x)){
        b.x0=std::min(b.x0,x);b.x1=std::max(b.x1,x);b.y0=std::min(b.y0,y);b.y1=std::max(b.y1,y);
    }
    return b;
}
static void check_primary_speed()
{
    char file[] = "/tmp/fullmap-primary-speed-XXXXXX";
    const int fd = mkstemp(file);
    assert(fd >= 0);
    close(fd);
    const auto sample = [&](const char *value) {
        FILE *f = fopen(file, "w");
        assert(f);
        assert(fputs(value, f) >= 0);
        assert(fclose(f) == 0);
    };
    int kmh = -1;
    int64_t at = -1;
    SpeedStore &store = SpeedStore::instance();
    sample("1000 31.5\n");
    assert(speed_read_primary(&kmh, 1100, file, &at) && kmh == 32 && at == 1000);
    store.set(kmh, at, kPrimarySpeedStaleMs);
    sample("1150 0\n");
    assert(speed_read_primary(&kmh, 1150, file, &at) && kmh == 0 && at == 1150);
    store.set(kmh, at, kPrimarySpeedStaleMs);
    assert(!speed_read_primary(&kmh, 2651, file));
    assert(!speed_read_primary(&kmh, 1149, file));
    store.set(8, 1100);
    store.set(3, 1150);
    assert(store.get(2651) == 0); // neither an older fallback nor a tied sample can undo a stop
    store.set(6, 2700);
    assert(store.get(2701) == 6); // the fallback can report motion again
    store.set(12, 2800, kPrimarySpeedStaleMs);
    assert(store.get(4300) == 12 && store.get(4301) == -1);
    for (const char *bad : {"1150 -1\n", "1150 nan\n", "1150 301\n", "1150 31 garbage\n", "0 31\n"}) {
        sample(bad);
        assert(!speed_read_primary(&kmh, 1200, file));
    }
    assert(unlink(file) == 0);
    assert(!speed_read_primary(&kmh, 1200, file));
}
int main() {
    check_primary_speed();
    SpeedOverlaySpec s;s.w=320;s.h=156;s.font_pct=86;s.plate=false;s.unit=false;
    std::vector<uint8_t> zero,unknown;
    int minHeight=10000,maxHeight=0;
    for(int v:{0,1,8,9,10,60,88,99,100,120,240,999}){
        s.kmh=v;std::vector<uint8_t> rgba;assert(speed_overlay_draw_rgba(s,&rgba));
        Box b=bounds(rgba,s.w,s.h);assert(b.x0>=8&&b.x1<(int)s.w-8&&b.y0>=0&&b.y1<(int)s.h-5);
        const int height=b.y1-b.y0+1;minHeight=std::min(minHeight,height);maxHeight=std::max(maxHeight,height);
        for(size_t i=0;i<rgba.size();i+=4)assert(rgba[i]==rgba[i+1]&&rgba[i]==rgba[i+2]);
        assert(rgba[3]==0&&rgba[rgba.size()-1]==0);
        if(v==0)zero=rgba;
    }
    assert(maxHeight-minHeight<=3); // 99 -> 100 keeps the same type size.
    const Box b=bounds(zero,s.w,s.h);
    const double aspect=(double)(b.x1-b.x0+1)/(b.y1-b.y0+1);
    assert(aspect>0.84&&aspect<1.0);
    int counter=0;
    const int middle=(b.y0+b.y1)/2;
    for(int x=b.x0;x<=b.x1;x++) counter+=!white(zero,middle*s.w+x);
    assert(counter>(b.x1-b.x0+1)*40/100);
    // The zero is a connected glyph, not six disconnected LCD segments.
    std::vector<bool> seen(s.w*s.h,false);int components=0;
    for(int y=b.y0;y<=b.y1;y++)for(int x=b.x0;x<=b.x1;x++){
        const int index=y*s.w+x;if(seen[index]||!white(zero,index))continue;
        components++;std::queue<int> q;q.push(index);seen[index]=true;
        while(!q.empty()){
            const int at=q.front();q.pop();const int ax=at%s.w,ay=at/s.w;
            for(auto d:{-1,1,-(int)s.w,(int)s.w}){
                const int next=at+d,nx=next%(int)s.w,ny=next/(int)s.w;
                if(nx<b.x0||nx>b.x1||ny<b.y0||ny>b.y1||std::abs(nx-ax)+std::abs(ny-ay)!=1)continue;
                if(!seen[next]&&white(zero,next)){seen[next]=true;q.push(next);}
            }
        }
    }
    assert(components==1);
    bool rule=false;
    for(unsigned y=b.y1+3;y<s.h;y++){
        unsigned lit=0;for(unsigned x=0;x<s.w;x++)if(zero[(y*s.w+x)*4+3]>180)lit++;
        rule=rule||lit>s.w*8/10;
    }
    assert(rule);
    s.kmh=-1;assert(speed_overlay_draw_rgba(s,&unknown)&&unknown!=zero);
    s.kmh=100;s.unit=true;
    for(auto dims:{std::pair<unsigned,unsigned>{128,96},{240,96},{320,156},{480,200}}){
        s.w=dims.first;s.h=dims.second;std::vector<uint8_t> rgba;assert(speed_overlay_draw_rgba(s,&rgba));
        const Box fit=bounds(rgba,s.w,s.h);assert(fit.x0>=3&&fit.x1<(int)s.w-3);
    }
    s.w=320;s.h=156;s.adas.mode=2;s.adas.active=1;s.adas.set_kmh=80;s.adas.gap=2;
    std::vector<uint8_t> rgba;assert(speed_overlay_draw_rgba(s,&rgba));unsigned green=0;
    for(size_t i=0;i<rgba.size();i+=4)green+=rgba[i+1]>rgba[i]+30&&rgba[i+1]>rgba[i+2]+30&&rgba[i+3]>180;
    assert(green>20);
    puts("FULLMAP speed: connected upright zero, fixed 0..999 height, fitting, white unit, rule, unknown value and ADAS retained: PASS");
}

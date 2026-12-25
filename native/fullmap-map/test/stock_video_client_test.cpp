// SPDX-License-Identifier: GPL-3.0-or-later
// Actual UNIX-socket protocol test: a peer with no Aura video extensions.
#include "stock_video_client.h"
#include "block_pack.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
struct Peer {
    std::string dir, path, input;
    int listener = -1, fd = -1;
    std::vector<cr::Json> messages;
    struct Frame { uint32_t ref; std::vector<uint8_t> px; };
    std::vector<Frame> frames;
    Peer() {
        char tmp[] = "/tmp/fullmap-stock-XXXXXX"; const char *d = mkdtemp(tmp); assert(d);
        dir=d; path=dir+"/r.sock"; listener=socket(AF_UNIX,SOCK_STREAM,0); assert(listener>=0);
        sockaddr_un a{}; a.sun_family=AF_UNIX; std::strncpy(a.sun_path,path.c_str(),sizeof a.sun_path-1);
        assert(::bind(listener,reinterpret_cast<sockaddr *>(&a),sizeof a)==0);
        assert(listen(listener,2)==0); fcntl(listener,F_SETFL,O_NONBLOCK);
    }
    ~Peer() { if(fd>=0)close(fd); close(listener); unlink(path.c_str()); rmdir(dir.c_str()); }
    void pump(woc::StockVideoClient &c,int64_t now) {
        for(int loop=0;loop<12;loop++) {
            c.poll(now);
            if(fd<0) { fd=accept(listener,nullptr,nullptr); if(fd>=0)fcntl(fd,F_SETFL,O_NONBLOCK); }
            if(fd<0)continue;
            char buf[65536]; ssize_t n;
            while((n=recv(fd,buf,sizeof buf,0))>0)input.append(buf,(size_t)n);
            for(;;) {
                size_t used,size; uint8_t type; const char *body; bool bad=false;
                if(!cr::next_message(input.data(),input.size(),&used,&type,&body,&size,&bad)){assert(!bad);break;}
                if(type==cr::kJson) {
                    cr::Json j; assert(cr::parse_json(std::string(body,size),&j));
                    if(j.at("op")=="hello") {
                        auto h=cr::encode(cr::kJson,"{\"ev\":\"hello\",\"proto\":1,\"backend\":\"id7\",\"targets\":\"map:1088x480,panel:1920x720\",\"always_packed\":1}");
                        assert(send(fd,h.data(),h.size(),0)==(ssize_t)h.size());
                    }
                    messages.push_back(j);
                } else {
                    assert(type==cr::kFrame); cr::FrameHeader f; assert(cr::parse_frame(body,size,&f));
                    assert(f.pixel_bytes<=1920u*720u/2u);
                    frames.push_back({f.ref,std::vector<uint8_t>(f.pixels,f.pixels+f.pixel_bytes)});
                }
                input.erase(0,used);
            }
        }
    }
    cr::Json last(const std::string &op,uint32_t ref,const std::string &name="") const {
        for(auto i=messages.rbegin();i!=messages.rend();++i)
            if(i->at("op")==op&&i->count("ref")&&std::stoul(i->at("ref"))==ref&&
               (name.empty()||(i->count("name")&&i->at("name")==name)))return *i;
        return {};
    }
};

static void stable_right_padding()
{
    Peer p;
    woc::StockVideoClient c("fullmap-map",p.path);
    int64_t now = 100;
    p.pump(c,now);
    cr::LayerOptions lo;
    lo.target = "panel";
    lo.klass = "content";
    lo.w = 1632;
    lo.h = 720;
    cr::VideoOptions vo;
    vo.w = 1920;
    vo.h = 720;
    vo.fit = 1;
    vo.shape_arch = 400;
    uint32_t ref = c.video(lo,vo);
    assert(ref);
    const auto offer = [&](unsigned margin, int64_t interval = 100) {
        std::vector<uint8_t> raw(1920 * 1080, 128);
        for (unsigned y = 0; y < 720; y++) {
            std::memset(&raw[y * 1920], 76, 1920 - margin);
            std::memset(&raw[y * 1920 + 1920 - margin], 24, margin);
        }
        p.pump(c,now += interval);
        assert(c.frame(ref,raw.data(),raw.size(),(uint64_t)now));
        p.pump(c,now);
    };
    const auto crop = [&]() { return p.last("uniform",ref,"u_crop").at("v"); };
    const auto project_x = [&] (unsigned x) {
        float sx, sy, ox, oy;
        const auto transform = crop();
        assert(std::sscanf(transform.c_str(), "%f %f %f %f", &sx, &sy, &ox, &oy) == 4);
        return ((double)x / vo.w - ox) * lo.w / sx;
    };
    offer(152);
    const auto whole = crop();
    assert(std::abs(project_x(960) - lo.w / 2.0) < 0.01);
    for (unsigned i = 0; i < 6; i++) {
        offer(i % 2 ? 152 : 154);
        assert(crop() == whole);
    }
    // At 40Hz, packing at 10Hz can sample the same side of the threshold
    // every time. The intervening pictures still cancel the confirmation.
    for (unsigned i = 0; i < 16; i++) {
        offer(i % 2 ? 152 : 154, 25);
        assert(crop() == whole);
    }
    offer(260, 25);
    assert(c.frame_waiting(ref));
    // Replaying a layer during a state change is no source evidence.
    assert(c.repeat(ref, (uint64_t)++now, false));
    assert(c.repeat(ref, (uint64_t)++now, false));
    p.pump(c,now);
    assert(crop() == whole);
    assert(c.repeat(ref, (uint64_t)++now));
    p.pump(c,now);
    assert(crop() == whole);
    assert(c.repeat(ref, (uint64_t)++now));
    p.pump(c,now);
    assert(crop() == whole && c.frame_waiting(ref));
    p.pump(c,now += 100);
    const auto trimmed = crop();
    assert(trimmed != whole && std::abs(project_x(828) - lo.w / 2.0) < 0.01);
    for (unsigned i = 0; i < 3; i++) {
        offer(264);
        assert(crop() == trimmed);
    }
    c.reset_right_padding(ref);
    offer(152);
    assert(crop() == whole);
    std::puts("stock_video_client: stable 152/154 px threshold, repeat confirmation and stream reset PASS");
}

int main() {
    Peer p; woc::StockVideoClient c("fullmap-map",p.path); p.pump(c,100); assert(c.connected());
    cr::LayerOptions lo; lo.target="panel";lo.x=144;lo.y=32;lo.w=1632;lo.h=608;
    cr::VideoOptions v;v.w=64;v.h=32;v.fit=1;v.shape_arch=400;v.shape_trx=342;
    v.shape_try=354;v.shape_brx=384;v.shape_bry=130;v.shape_fade_top=108;v.shape_fade_bottom=64;v.stall_ms=1000;
    uint32_t ref=c.video(lo,v);assert(ref);p.pump(c,100);auto layer=p.last("layer",ref);
    assert(layer.at("kind")=="effect"&&layer.at("visible")=="0");
    assert(layer.at("fs")==crk::kBlockFragmentShader&&!layer.count("shape_arch")&&!layer.count("vw"));
    assert(layer.at("x")=="144"&&layer.at("y")=="32"&&layer.at("target")=="panel");
    assert(p.last("uniform",ref,"u_shape").at("v")=="342 354 384 130");
    uint32_t asset=0;
    for(const auto &j:p.messages)if(j.at("op")=="asset") {asset=(uint32_t)std::stoul(j.at("ref"));assert(j.at("w")=="32"&&j.at("h")=="8");}
    assert(asset&&p.frames.empty());std::vector<uint8_t> raw(64*32*3/2,128);
    for(unsigned y=0;y<32;y++)for(unsigned x=0;x<64;x++)raw[y*64+x]=(uint8_t)(32+(x>=32?60:0)+(y>=16?100:0));
    const auto first_picture = raw;
    const uint8_t *first_input = raw.data();
    assert(c.frame(ref,&raw,1));p.pump(c,100);assert(raw.size()==64*32*3/2);
    assert(c.retained_atlas(ref, raw.size()) == first_input && raw.data() != first_input);
    assert(!c.retained_atlas(ref, raw.size() - 1));
    assert(p.frames.size()==1&&p.frames[0].ref==asset&&p.frames[0].px.size()==crk::block_bytes(64,32));
    uint8_t a[3],b[3];crk::block_rgb(p.frames[0].px.data(),64,0,0,a);crk::block_rgb(p.frames[0].px.data(),64,63,31,b);assert(a[0]<b[0]);
    assert(p.last("set",ref).at("visible")=="1");std::vector<uint8_t> latest;assert(c.latest(ref,&latest)&&latest==first_picture);
    assert(c.repeat(ref,2));p.pump(c,500);assert(p.frames.size()==1);
    assert(c.retained_atlas(ref, raw.size()) == first_input);
    assert(!c.frame(ref,raw.data(),raw.size()-1,3)&&!c.frame(ref,nullptr,raw.size(),3));
    p.pump(c,1500);assert(p.last("set",ref).at("visible")=="0");assert(c.repeat(ref,4));p.pump(c,1500);assert(p.last("set",ref).at("visible")=="1");
    cr::AssetOptions mask;mask.target="panel";mask.w=8;mask.h=8;mask.r8=true;uint32_t m=c.asset(mask);c.bind(ref,"u_mask",m);p.pump(c,1500);
    assert(p.last("uniform",ref,"u_mask_on").at("v")=="1");
    auto crop=woc::StockVideoClient::crop(lo,v);assert(crop[0]==1&&crop[1]<1&&crop[3]>0);
    lo.w=32;lo.h=64;crop=woc::StockVideoClient::crop(lo,v);assert(crop[0]<1&&crop[1]==1&&crop[2]>0);
    c.set(ref,lo);p.pump(c,1500);assert(p.last("uniform",ref,"u_corners").at("v")=="16 32 0 0");
    c.alert(ref,255,80,10,90);p.pump(c,1600);assert(!p.last("uniform",ref,"u_alert").empty());
    // A burst of new raw pictures keeps only its newest one until the
    // 10Hz pack deadline. Pixel updates are dirty rectangles, not full RGB.
    raw = first_picture;raw[0]=220;assert(c.frame(ref,&raw,5));p.pump(c,1600);
    const size_t burst_start=p.frames.size();
    p.pump(c,1601);raw = first_picture;raw[0]=20;assert(c.frame(ref,&raw,6));
    p.pump(c,1650);raw = first_picture;raw[0]=240;
    const auto newest_picture = raw;
    const uint8_t *newest_input = raw.data(), *replaced = c.retained_atlas(ref, raw.size());
    assert(c.frame(ref,&raw,7));assert(raw.data()==replaced);
    assert(c.retained_atlas(ref, raw.size()) == newest_input);
    assert(c.frame_waiting(ref));assert(c.latest(ref,&latest)&&latest==newest_picture);
    p.pump(c,1699);assert(p.frames.size()==burst_start);
    p.pump(c,1700);assert(p.frames.size()==burst_start+1&&!c.frame_waiting(ref));
    assert(p.frames.back().px.size()<crk::block_bytes(64,32));
    // A 30px source height is padded to32 and sampled at30/32, preserving
    // the final rows of cards such as292x94 instead of refusing/truncating.
    auto padlo=lo;padlo.w=64;padlo.h=30;auto padvo=v;padvo.h=30;padvo.fit=0;
    uint32_t padded=c.video(padlo,padvo);assert(padded);p.pump(c,1700);
    assert(p.last("uniform",padded,"u_size").at("v")=="64 32");
    assert(woc::StockVideoClient::crop(padlo,padvo)[1]==30.0f/32);
    std::vector<uint8_t> short_frame(64*30*3/2,128);assert(c.frame(padded,&short_frame,8));p.pump(c,1700);
    c.drop(padded);
    cr::LayerOptions plain;plain.target="map";plain.w=64;plain.h=32;cr::VideoOptions simple;simple.w=64;simple.h=32;
    uint32_t ordinary=c.video(plain,simple);p.pump(c,1700);assert(p.last("layer",ordinary).at("kind")=="video");
    assert(!c.retained_atlas(ordinary, raw.size()));
    auto bad=v;bad.w=63;assert(c.video(lo,bad)==0);bad.w=1924;assert(c.video(lo,bad)==0);
    size_t before=p.frames.size();close(p.fd);p.fd=-1;p.input.clear();p.pump(c,1800);p.pump(c,3000);assert(c.connected()&&p.frames.size()>before);
    uint32_t rejected=0;std::string rejected_op;c.on_error=[&](const std::string &op,uint32_t r,const std::string &){rejected=r;rejected_op=op;};
    auto e=cr::encode(cr::kJson,"{\"ev\":\"error\",\"op\":\"frame\",\"ref\":"+std::to_string(asset)+",\"reason\":\"test asset refused\"}");
    assert(send(p.fd,e.data(),e.size(),0)==(ssize_t)e.size());p.pump(c,3000);
    assert(rejected==ref&&rejected_op=="layer"&&!c.frame(ref,&raw,9));assert(p.last("set",ref).at("visible")=="0");
    c.drop(ref);c.drop(m);p.pump(c,3000);size_t d1=0,d2=0;
    for(size_t i=0;i<p.messages.size();i++)if(p.messages[i].at("op")=="drop") {auto id=std::stoul(p.messages[i].at("ref"));if(id==ref)d1=i;if(id==asset)d2=i;}
    assert(d1&&d2>d1);
    cr::LayerOptions extended = lo;
    extended.w = 1632;
    extended.h = 608;
    const uint32_t extension = c.video(extended, v, crk::PanelEdge::Extended);
    assert(extension);
    p.pump(c, 3000);
    const auto extension_layer = p.last("layer", extension);
    assert(extension_layer.at("fs") == crk::map_edge_block_shader(crk::PanelEdge::Extended));
    assert(extension_layer.at("target") == "panel" && extension_layer.at("y") == "32");
    assert(extension_layer.at("fs").find("extend_map_edge(scene, u_remove_sign_shade < 0.5, c, mask);") != std::string::npos);
    const auto first_toggle = p.messages.size();
    const auto frames_before_toggle = p.frames.size();
    c.uniform(extension, "u_remove_sign_shade", {1.f});
    p.pump(c, 3000);
    assert(p.messages.size() == first_toggle + 1 && p.frames.size() == frames_before_toggle);
    assert(p.last("uniform", extension, "u_remove_sign_shade").at("v") == "1");
    c.uniform(extension, "u_remove_sign_shade", {0.f});
    p.pump(c, 3000);
    assert(p.messages.size() == first_toggle + 2 && p.frames.size() == frames_before_toggle);
    assert(p.last("uniform", extension, "u_remove_sign_shade").at("v") == "0");
    c.drop(extension);
    const uint32_t fullscreen = c.video(extended, v, crk::PanelEdge::Fullscreen);
    assert(fullscreen);
    p.pump(c, 3000);
    assert(p.last("layer", fullscreen).at("fs") == crk::map_edge_block_shader(crk::PanelEdge::Fullscreen));
    assert(p.last("layer", fullscreen).at("fs") == extension_layer.at("fs"));
    assert(p.last("uniform", fullscreen, "u_panel_edge").at("v") == "1");
    c.drop(fullscreen);
    const uint32_t soft = c.video(extended, v, crk::PanelEdge::Soft);
    assert(soft);
    p.pump(c, 3000);
    const std::string soft_shader = p.last("layer", soft).at("fs");
    assert(soft_shader == crk::map_edge_block_shader(crk::PanelEdge::Soft));
    assert(soft_shader.find("speedometer_clearance") != std::string::npos);
    assert(soft_shader == extension_layer.at("fs"));
    assert(p.last("uniform", soft, "u_panel_edge").at("v") == "2");
    c.drop(soft);
    stable_right_padding();
    std::puts("stock_video_client: protocol, orientation/crop, shape, bounds, stall/repeat, reconnect and cleanup PASS");
}

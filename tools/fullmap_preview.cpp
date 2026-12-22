// SPDX-License-Identifier: GPL-3.0-or-later
// Local pixels and temporary files only. No vehicle devices or sockets.
#include "bc_overlay.h"
#include "fullmap_locale.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const std::string dir = argv[1], file = dir + "/language-test";
    unlink(file.c_str());
    assert(woc::fullmap_set_language("en", "en", file.c_str()));
    assert(std::string(woc::fullmap_text("РУ", "EN")) == "EN");
    assert(woc::fullmap_set_language("ru", "", file.c_str()));
    assert(woc::fullmap_set_language("", "en", file.c_str()));
    assert(std::string(woc::fullmap_text("РУ", "EN")) == "РУ");
    assert(!woc::fullmap_set_language("zh", "", file.c_str()));
    assert(!woc::fullmap_set_language("en", "", "/nonexistent/fullmap-test"));
    assert(std::string(woc::fullmap_mode()) == "ru");
    assert(woc::fullmap_set_language("auto", "en", file.c_str()));
    assert(std::string(woc::fullmap_text("РУ", "EN")) == "EN");
    assert(woc::fullmap_set_language("", "ru", file.c_str()));
    woc::fullmap_locale().mode.store(2);
    assert(woc::fullmap_load_language(file.c_str()));
    assert(std::string(woc::fullmap_mode()) == "auto");
    assert(std::string(woc::fullmap_text("РУ", "EN")) == "РУ");
    const auto before = woc::BcStore::instance().get();
    assert(woc::fullmap_set_language("en", "", file.c_str()));
    assert(!before.same(woc::BcStore::instance().get()));
    unlink(file.c_str());
    assert(symlink("/etc/passwd", file.c_str()) == 0);
    assert(!woc::fullmap_load_language(file.c_str()));
    unlink(file.c_str());
    const char *letters[] = {"А","Б","В","Г","Д","Е","Ё","Ж","З","И","Й","К","Л","М","Н","О","П","Р","С","Т","У","Ф","Х","Ц","Ч","Ш","Щ","Ъ","Ы","Ь","Э","Ю","Я","а","б","в","г","д","е","ё","ж","з","и","й","к","л","м","н","о","п","р","с","т","у","ф","х","ц","ч","ш","щ","ъ","ы","ь","э","ю","я","°"};
    for (auto t: letters) {
        std::vector<uint8_t> ink(64*64, 0);
        woc::overlay_put_run_scaled(&ink,64,64,5,42,24,28,t);
        unsigned count = 0; for (auto v:ink) count += v > 0;
        assert(count >= 10);
    }
    woc::BcOverlaySpec s; s.w=536; s.h=520; s.plate=false;
    s.data.trip_km_x10=1370; s.data.drive_min=562; s.data.fuel_x10=127; s.data.range_km=372;
    const char *pages[]={"trip","tyres","media","energy"};
    for (auto language: {"ru","en"}) {
        assert(woc::fullmap_set_language(language,"",file.c_str()));
        for(int page=0; page<4; page++) {
            s.data.page=page+1;
            for(int i=0;i<4;i++) {s.data.press_kpa[i]=i==1?230:240; s.data.temp_c[i]=i==1?2:3; s.data.target_kpa[i]=240; s.data.warn[i]=false;}
            for(int sample=0; sample<(page==1?4:1); sample++) {
                if(sample==1) {s.data.press_kpa[0]=150;s.data.temp_c[0]=-12;}
                if(sample==2) for(int i=0;i<4;i++){s.data.press_kpa[i]=-1;s.data.temp_c[i]=-999;s.data.target_kpa[i]=-1;}
                if(sample==3) for(int i=0;i<4;i++){s.data.press_kpa[i]=240;s.data.temp_c[i]=105;}
                std::vector<uint8_t> rgba;
                assert(woc::bc_overlay_draw_rgba(s,&rgba));
                assert(rgba.size()==536*520*4);
                const std::string out=dir+"/"+language+"-"+pages[page]+"-"+std::to_string(sample)+".rgba";
                FILE *f=fopen(out.c_str(),"wb"); assert(f);
                assert(fwrite(rgba.data(),1,rgba.size(),f)==rgba.size());fclose(f);
            }
        }
    }
    unlink(file.c_str());
    puts("FULLMAP locale persistence, bad input/symlink, cache invalidation, 66 Cyrillic + degree glyph, RU/EN/negative/missing/hot TPMS previews: PASS");
}

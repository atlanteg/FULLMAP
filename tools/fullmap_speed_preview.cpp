// SPDX-License-Identifier: GPL-3.0-or-later
// Renders local raw RGBA files only, without connecting to vehicle services.
#include "speed_overlay.h"
#include <cstdio>
#include <string>
#include <vector>
int main(int argc,char **argv){
    if(argc!=2)return 2;
    for(int value:{-1,0,1,8,9,10,60,88,99,100,120,240,999}){
        woc::SpeedOverlaySpec s;s.w=320;s.h=156;s.font_pct=86;s.unit=true;s.plate=false;s.kmh=value;
        std::vector<unsigned char> rgba;if(!woc::speed_overlay_draw_rgba(s,&rgba))return 3;
        const std::string p=std::string(argv[1])+"-"+std::to_string(value)+".rgba";
        FILE*f=fopen(p.c_str(),"wb");if(!f)return 4;
        if(fwrite(rgba.data(),1,rgba.size(),f)!=rgba.size())return 5;fclose(f);
    }
}

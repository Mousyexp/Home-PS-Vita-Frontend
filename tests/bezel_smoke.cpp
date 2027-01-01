#include <cassert>
#include <cstring>
#include <strings.h>
#include <string>
#include <vector>
#include <cstdint>
#include <fstream>
struct ImageRGBA{int width=480,height=544;std::vector<uint8_t> pixels;};
std::string loaded;
bool load_png_rgba(std::string path,ImageRGBA& im){
 loaded=path.substr(5);
 if(!std::ifstream(loaded))return false;
 im.pixels.assign(480*544*4,255);return true;
}
struct vita2d_texture{uint16_t pixels[544][488];};
constexpr int SCE_GXM_TEXTURE_FORMAT_R5G6B5=0;
vita2d_texture* vita2d_create_empty_texture_format(int,int,int){return new vita2d_texture{};}
void* vita2d_texture_get_datap(vita2d_texture* t){return t->pixels;}
int vita2d_texture_get_stride(vita2d_texture*){return 976;}
int drawn;
void vita2d_draw_texture_part_scale(vita2d_texture*,int x,int,int u,int,int w,int h,int sx,int){
 assert(u+w<=480 && h==544 && x==drawn);drawn+=w*sx;
}
struct Rect{float x,y,w,h;};
struct IRenderer{void draw_rect(Rect r,Rect,int){assert(r.x+r.w/2==480 && r.y+r.h/2==272);}};
#include "gba/bezel.hpp"
int main(){
 IRenderer r;
 for(auto ext:{"gb","gbc","gba","nes","smc","sfc","gen","smd","md","sms","gg"}){
 auto t=load_bezel(std::string("sample.")+ext);assert(t);
 assert(t->pixels[543][479]==65535 && t->pixels[543][480]==0);
 drawn=0;draw_bezel(r,t,725,544);assert(drawn==960);delete t;
 }
 assert(!bezel_id("bad.zip") && !strcmp(bezel_id("AAA.GBC"),"gbc"));
 drawn=0;draw_bezel(r,nullptr,640,448);assert(!drawn);
}

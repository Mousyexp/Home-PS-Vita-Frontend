#include "gba/player.hpp"
#include <libretro.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <vector>
#include <strings.h>
#include <algorithm>
#ifdef __vita__
#include "render/renderer.hpp"
#include "render/image_loader.hpp"
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <vita2d.h>
#endif

#ifdef HOME_CONSOLE_PLAYER
namespace cocoon::console {
constexpr unsigned width=512,height=480;
static unsigned frameW,frameH;
static std::string folder;
static const char* systemName;
static double frameRate;
#elif defined(HOME_GB_PLAYER)
namespace cocoon::gb {
constexpr unsigned width=160,height=144;
#else
namespace cocoon::gba {
constexpr unsigned width=240,height=160;
#endif
namespace {
// One core instance. The Vita mixer only touches the fixed stereo queue.
std::atomic<bool> active{false};
std::atomic<unsigned> head{0}, tail{0};
constexpr unsigned capacity=8192;
int16_t samples[capacity];
unsigned rate, phase, buttons;
uint8_t* pixels;
size_t stride;
std::string prefix;
bool environment(unsigned cmd, void* data) {
#ifdef HOME_CONSOLE_PLAYER
    if(cmd==RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY || cmd==RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY){
        *static_cast<const char**>(data)=folder.c_str();return true;
    }
    if(cmd==RETRO_ENVIRONMENT_GET_INPUT_BITMASKS)return true;
    if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE){*static_cast<bool*>(data)=false;return true;}
    if(cmd==RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME || cmd==RETRO_ENVIRONMENT_SET_GEOMETRY)return true;
#endif
    if(cmd==RETRO_ENVIRONMENT_GET_CAN_DUPE){*static_cast<bool*>(data)=true;return true;}
    if(cmd==RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
        return *static_cast<retro_pixel_format*>(data)==RETRO_PIXEL_FORMAT_RGB565;
    if(cmd==RETRO_ENVIRONMENT_GET_VARIABLE){
        auto& v=*static_cast<retro_variable*>(data);
        v.value=!strcmp(v.key,"gpsp_bios")?"builtin":
                !strcmp(v.key,"gpsp_boot_mode")?"game":nullptr;
        return v.value!=nullptr;
    }
    return false;
}
void video(const void* p,unsigned w,unsigned h,size_t pitch){
    if(!pixels || !p || !w || !h || w>width || h>height || pitch<w*2)return;
#ifdef HOME_CONSOLE_PLAYER
    frameW=w;frameH=h;
#endif
    for(unsigned y=0;y<h;y++) memcpy(pixels+y*stride,(const char*)p+y*pitch,w*2);
}
size_t audio(const int16_t* p,size_t frames){
    unsigned write=head.load(), read=tail.load();
    if(!rate)return frames;
    for(size_t i=0;i<frames;i++){
        phase+=48000;
        while(phase>=rate){
            phase-=rate;
            if(write-read>=capacity)continue;
            samples[write++%capacity]=p[2*i];
            samples[write++%capacity]=p[2*i+1];
        }
    }
    head.store(write);
    return frames;
}
int16_t input(unsigned port,unsigned device,unsigned,unsigned id){
    if(!port && device==RETRO_DEVICE_JOYPAD && id==RETRO_DEVICE_ID_JOYPAD_MASK)return int16_t(buttons);
    return !port && device==RETRO_DEVICE_JOYPAD && id<16 && (buttons&(1u<<id));
}
bool write_file(const std::string& path,const void* bytes,size_t size){
    auto tmp=path+".tmp", bak=path+".bak";
    FILE* f=fopen(tmp.c_str(),"wb");
    if(!f)return false;
    bool ok=fwrite(bytes,1,size,f)==size;
    if(fclose(f)!=0 || !ok)return false;
    if((f=fopen(path.c_str(),"rb"))){
        fclose(f);
        remove(bak.c_str());
        if(rename(path.c_str(),bak.c_str()))return false;
    }else if(errno!=ENOENT)return false;
    if(!rename(tmp.c_str(),path.c_str()))return true;
    rename(bak.c_str(),path.c_str());
    return false;
}
bool read_file(std::string path,void* bytes,size_t size,bool optional=false){
    FILE* f=fopen(path.c_str(),"rb");
    if(!f && errno==ENOENT)f=fopen((path+".bak").c_str(),"rb");
    if(!f)return optional && errno==ENOENT;
    bool ok=fread(bytes,1,size,f)==size && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    return ok;
}
bool battery(bool save){
    auto p=retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    auto n=retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
#if defined(HOME_GB_PLAYER) || defined(HOME_CONSOLE_PLAYER)
    auto rtc=retro_get_memory_data(RETRO_MEMORY_RTC);
    auto bytes=retro_get_memory_size(RETRO_MEMORY_RTC);
    if(rtc && bytes && !(save?write_file(prefix+".rtc",rtc,bytes):read_file(prefix+".rtc",rtc,bytes,true)))return false;
    if(!n)return true;
#endif
    if(!p || !n)return false;
    return save?write_file(prefix+".sav",p,n):read_file(prefix+".sav",p,n,true);
}
bool state(bool save){
    auto n=retro_serialize_size();
    if(!n || n>4*1024*1024)return false;
    std::vector<uint8_t> buf(n);
    return save ? retro_serialize(buf.data(),n) && write_file(prefix+".state",buf.data(),n)
                : read_file(prefix+".state",buf.data(),n) && retro_unserialize(buf.data(),n);
}
void close_game(){
    active=false;
    retro_unload_game();
    retro_deinit();
    pixels=nullptr;
}
std::string open_game(const std::string& path,const std::string& root){
#ifdef HOME_CONSOLE_PLAYER
    auto dot=path.find_last_of('.');
    if(dot==std::string::npos)return "Use an extracted cartridge image";
    auto ext=path.substr(dot);
    for(char& c:ext)c=tolower((unsigned char)c);
    const char* tag;
    if(ext==".nes"){core=&nesCore;systemName="NES";tag="/nes-";}
    else if(ext==".sfc" || ext==".smc"){core=&snesCore;systemName="Super Nintendo";tag="/snes-";}
    else if(ext==".md" || ext==".gen" || ext==".smd"){core=&mdCore;systemName="Mega Drive  /  Genesis";tag="/md-";}
    else if(ext==".sms"){core=&mdCore;systemName="Master System";tag="/sms-";}
    else if(ext==".gg"){core=&mdCore;systemName="Game Gear";tag="/gg-";}
    else return "Extract a supported cartridge first";
    FILE* f=fopen(path.c_str(),"rb");
    if(!f)return "Cannot read cartridge";
    long size=fseek(f,0,SEEK_END)?-1:ftell(f);
    if(size<512 || size>8*1024*1024+512 || fseek(f,0,SEEK_SET)){fclose(f);return "Unsupported cartridge size";}
    frameW=256;frameH=224;folder=root;
    retro_system_info sys{};
    retro_get_system_info(&sys);
    std::vector<uint8_t> rom;
    if(!sys.need_fullpath){
        rom.resize(size);
        if(fread(rom.data(),1,size,f)!=size_t(size)){fclose(f);return "Incomplete cartridge";}
    }
    fclose(f);
#elif defined(HOME_GB_PLAYER)
    auto ext=path.substr(path.find_last_of('.')==std::string::npos?0:path.find_last_of('.'));
    if(strcasecmp(ext.c_str(),".gb") && strcasecmp(ext.c_str(),".gbc"))return "Extract a .gb or .gbc file first";
    FILE* f=fopen(path.c_str(),"rb");
    if(!f)return "Cannot read ROM";
    long size=fseek(f,0,SEEK_END)?-1:ftell(f);
    if(size<0x150 || size>8388608 || fseek(f,0,SEEK_SET)){fclose(f);return "Invalid GB file size";}
    std::vector<uint8_t> rom(size);
    bool ok=fread(rom.data(),1,size,f)==size_t(size);
    fclose(f);
    if(!ok)return "Incomplete GB file";
#else
    if(path.size()<5 || path.size()>500 || strcasecmp(path.c_str()+path.size()-4,".gba"))
        return "Home gpSP needs an extracted .gba file";
    FILE* f=fopen(path.c_str(),"rb");
    if(!f)return "Cannot read GBA file";
    long size=fseek(f,0,SEEK_END)?-1:ftell(f);
    fclose(f);
    if(size<192 || size>33554432)return "Invalid GBA file size";
#endif
    uint64_t hash=14695981039346656037ULL;
    for(unsigned char c:path)hash=(hash^c)*1099511628211ULL;
#ifdef HOME_CONSOLE_PLAYER
    prefix=root+tag+std::to_string(hash);
#else
    prefix=root+(width==160?"/gb-":"/gba-")+std::to_string(hash);
#endif
    rate=phase=buttons=0;
    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio);
    retro_set_audio_sample([](int16_t l,int16_t r){int16_t s[]={l,r}; audio(s,1);});
    retro_set_input_poll([](){});
    retro_set_input_state(input);
    retro_init();
    retro_game_info game{path.c_str(),nullptr,0,nullptr};
#if defined(HOME_GB_PLAYER) || defined(HOME_CONSOLE_PLAYER)
    if(!rom.empty()){game.data=rom.data();game.size=rom.size();}
#endif
    if(!retro_load_game(&game)){retro_deinit();return "Core could not load game";}
    retro_system_av_info info{};
    retro_get_system_av_info(&info);
#ifdef HOME_CONSOLE_PLAYER
    frameRate=std::clamp(info.timing.fps,45.,60.);
    retro_set_controller_port_device(0,RETRO_DEVICE_JOYPAD);
#endif
    rate=unsigned(info.timing.sample_rate+0.5);
    if(!battery(false)){close_game();return "Save unreadable - check backup";}
    active=true;
    return {};
}
}
bool playing(){return active.load();}
bool mix(int32_t* dst,unsigned count){
    auto read=tail.load(), end=head.load();
    if(!playing()){tail.store(end);return false;}
    unsigned n=std::min(count,end-read);
    for(unsigned i=0;i<n;i++)dst[i]=samples[read++%capacity];
    tail.store(read);
    return n!=0;
}

#ifdef __vita__
#include "bezel.hpp"
std::string play(IRenderer& r,const std::string& path,const std::string& root,int& seconds){
    auto tex=vita2d_create_empty_texture_format(width,height,SCE_GXM_TEXTURE_FORMAT_R5G6B5);
    if(!tex)return "No space for game video";
    stride=vita2d_texture_get_stride(tex);
    pixels=(uint8_t*)vita2d_texture_get_datap(tex);
    memset(pixels,0,height*stride);
    auto error=open_game(path,root);
    if(!error.empty()){pixels=nullptr;vita2d_free_texture(tex);return error;}
    uint8_t fit=0;
    read_file(prefix+".fit",&fit,1,true);
    uint8_t border=1;
    read_file(prefix+".bezel",&border,1,true);
    auto bezel=border?load_bezel(path):nullptr;
    float pause_row=0,entry_fade=1;
    bool paused=false;
    unsigned prev=~0u, row=0, frames=0;
#ifdef HOME_CONSOLE_PLAYER
    const char* message="Start + Select to resume";
#else
    const char* message="Triangle to resume";
#endif
#ifdef HOME_CONSOLE_PLAYER
    const unsigned keys[]={SCE_CTRL_CROSS,SCE_CTRL_SQUARE,SCE_CTRL_SELECT,SCE_CTRL_START,
        SCE_CTRL_UP,SCE_CTRL_DOWN,SCE_CTRL_LEFT,SCE_CTRL_RIGHT,SCE_CTRL_CIRCLE,
        SCE_CTRL_TRIANGLE,SCE_CTRL_LTRIGGER,SCE_CTRL_RTRIGGER};
    double cadence=60;
#else
    const unsigned keys[]={SCE_CTRL_CIRCLE,0,SCE_CTRL_SELECT,SCE_CTRL_START,
        SCE_CTRL_UP,SCE_CTRL_DOWN,SCE_CTRL_LEFT,SCE_CTRL_RIGHT,SCE_CTRL_CROSS,
        0,SCE_CTRL_LTRIGGER,SCE_CTRL_RTRIGGER};
#endif
    while(true){
        SceCtrlData pad{};
        sceCtrlPeekBufferPositive(0,&pad,1);
        unsigned press=pad.buttons & ~prev;
        prev=pad.buttons;
#ifdef HOME_CONSOLE_PLAYER
        constexpr unsigned chord=SCE_CTRL_START|SCE_CTRL_SELECT;
        if((pad.buttons&chord)==chord && (press&chord)){
#else
        if(press&SCE_CTRL_TRIANGLE){
#endif
            paused=!paused;
            row=0;
            if(paused)message=battery(true)?"Game save backed up":"Save failed - retry before leaving";
        }else if(paused){
            if(press&SCE_CTRL_UP)row=(row+6)%7;
            if(press&SCE_CTRL_DOWN)row=(row+1)%7;
            if(press&SCE_CTRL_CIRCLE)paused=false;
            if(press&SCE_CTRL_CROSS){
                if(row==0)paused=false;
                if(row==1)message=state(true)?"State saved":"State save failed";
                if(row==2)message=state(false)?"State loaded":"No compatible state";
                if(row==3){fit=!fit;message=write_file(prefix+".fit",&fit,1)?"Display saved":"Temporary display setting";}
                if(row==4){
                    if(bezel){
                        vita2d_wait_rendering_done();
                        vita2d_free_texture(bezel);bezel=nullptr;
                    }else{
                        bezel=load_bezel(path);
                        if(!bezel){message="Border unavailable";continue;}
                    }
                    border=bezel?1:0;
                    message=write_file(prefix+".bezel",&border,1)?"Border saved":"Temporary border setting";
                }
                if(row==5){retro_reset();paused=false;}
                if(row==6){
                    if(battery(true))break;
                    message="Save failed - check storage and retry";
                }
            }
        }
        if(!paused){
            buttons=0;
            for(unsigned i=0;i<12;i++)if(pad.buttons&keys[i])buttons|=1u<<i;
            vita2d_wait_rendering_done();
#ifdef HOME_CONSOLE_PLAYER
            if((pad.buttons&chord)==chord)buttons&=~12u;
            if(cadence>=60){retro_run();cadence-=60;}
            cadence+=frameRate;
#else
            retro_run();
#endif
            ++frames;
        }
        r.begin_frame({0,0,0,1});
#ifdef HOME_CONSOLE_PLAYER
        float scale=std::max(1u,std::min(960/frameW,544/frameH));
        float w=fit?(frameW==160 && frameH==144?604.f:725.f):frameW*scale,h=fit?544.f:frameH*scale;
        draw_bezel(r,bezel,w,h);
        vita2d_draw_texture_part_scale(tex,(960-w)*.5f,(544-h)*.5f,0,0,frameW,frameH,w/frameW,h/frameH);
#else
        const char* systemName=width==160?"Game Boy  /  Color":"Game Boy Advance";
        float scale=fit?544.f/height:3.f;
        draw_bezel(r,bezel,width*scale,height*scale);
        vita2d_draw_texture_scale(tex,480-width*.5f*scale,272-height*.5f*scale,scale,scale);
#endif
        if(entry_fade>0){r.draw_rect({0,0,960,544},{.05f,.06f,.11f,entry_fade},0);entry_fade-=.095f;}
        if(paused){
            const char* rows[]={"Resume","Save state","Load state",fit?"Display   Fit":"Display   Integer",bezel?"Border   On":"Border   Off","Reset","Save and return to Home"};
            r.draw_rect({0,0,960,544},{0,0,0,.53f},0);
            r.draw_rect({270,42,420,460},{.09f,.10f,.16f,.98f},28);
            auto white=Color::from_hex(0xffffff);
            r.draw_text(480,66,systemName,24,white,TextAlign::Center,true);
            pause_row+=(float(row)-pause_row)*.36f;
            r.draw_rect({290,114+pause_row*46,380,42},{.27f,.41f,.84f,1},21);
            for(unsigned i=0;i<7;i++){
                float y=114+i*46;

                r.draw_text(480,y+8,rows[i],19,white,TextAlign::Center,true);
            }
            r.draw_text(480,455,message,15,white,TextAlign::Center,false);
        }
        r.end_frame();
    }
    seconds=frames/60;
    close_game();
    vita2d_wait_rendering_done();
    if(bezel)vita2d_free_texture(bezel);
    vita2d_free_texture(tex);
    SceCtrlData pad{};
    do{sceDisplayWaitVblankStart();sceCtrlPeekBufferPositive(0,&pad,1);}while(pad.buttons&SCE_CTRL_CROSS);
    return {};
}
#endif
}

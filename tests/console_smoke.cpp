#include "gba/console_player.cpp"
#include <cassert>
using namespace cocoon::console;
// Small original test cartridges. Each CPU loops without accessing external data.
int main(){
    std::vector<uint8_t> n(16+16384+8192);
    memcpy(n.data(),"NES\x1a\x01\x01\x02",7);
    n[16]=0x4c;n[18]=0x80;n[16+0x3ffd]=0x80;
    assert(write_file("home.nes",n.data(),n.size()));
    std::vector<uint8_t> s(32768);
    s[0]=0x80;s[1]=0xfe;memset(s.data()+0x7fc0,' ',21);
    memcpy(s.data()+0x7fc0,"HOME PROBE",10);
    s[0x7fd5]=0x20;s[0x7fd6]=2;s[0x7fd7]=5;s[0x7fd8]=3;s[0x7fd9]=1;
    s[0x7fdc]=s[0x7fdd]=255;s[0x7ffd]=0x80;
    assert(write_file("home.sfc",s.data(),s.size()));
    std::vector<uint8_t> m(65536);
    m[1]=255;m[2]=254;m[6]=2;m[512]=0x60;m[513]=0xfe;
    memset(m.data()+256,' ',256);memcpy(m.data()+256,"SEGA MEGA DRIVE",15);m[0x1f0]='U';
    assert(write_file("home.md",m.data(),m.size()));
    std::vector<uint8_t> sega(32768);
    sega[0]=0x18;sega[1]=0xfe; // JR -2
    memcpy(sega.data()+0x7ff0,"TMR SEGA",8);
    sega[0x7fff]=0x4c;
    assert(write_file("home.sms",sega.data(),sega.size()));
    sega[0x7fff]=0x6c;
    assert(write_file("home.gg",sega.data(),sega.size()));
    static uint16_t screen[512*480];
    for(int pass=0;pass<2;pass++)for(auto file:{"./home.nes","./home.sfc","./home.md","./home.sms","./home.gg"}){
        pixels=(uint8_t*)screen;stride=1024;
        printf("Opening %s\n",file);fflush(stdout);
        auto result=open_game(file,".");
        if(!result.empty()){printf("%s\n",result.c_str());return 2;}
        frameW=frameH=0;
        buttons=(1u<<RETRO_DEVICE_ID_JOYPAD_B)|(1u<<RETRO_DEVICE_ID_JOYPAD_Y);
        assert(input(0,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_MASK)==3);
        assert(input(0,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_B));
        assert(!input(1,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_B));
        for(int i=0;i<15;i++)retro_run();
        assert(frameW>0 && frameH>0 && rate>0);
        auto ram=static_cast<uint8_t*>(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        if(ram && retro_get_memory_size(RETRO_MEMORY_SAVE_RAM)>32){
            if(pass)assert(ram[31]==0x53);
            ram[31]=0x53;
        }
        printf("%s %ux%u %u Hz %.2f fps\n",file,frameW,frameH,rate,frameRate);fflush(stdout);
        int32_t buf[512]{};
        assert(mix(buf,512));
        assert(state(true));retro_run();assert(state(false));assert(battery(true));close_game();
    }
}

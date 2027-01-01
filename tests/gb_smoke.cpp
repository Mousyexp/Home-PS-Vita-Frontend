#include "gba/gb_player.cpp"
#include <cassert>
using namespace cocoon::gb;
int main(){
    static uint16_t screen[160*144];
    for(int pass=0;pass<2;pass++){
        std::vector<unsigned char> rom(32768);
        rom[0x100]=0x18;rom[0x101]=0xfe; // JR -2
        rom[0x147]=0x03;rom[0x149]=2;
        for(int i=0x134;i<=0x14c;++i)rom[0x14d]-=rom[i]+1;
        assert(write_file("sample.gb",rom.data(),rom.size()));
        pixels=(uint8_t*)screen;stride=320;
        assert(open_game("sample.gb",".").empty());
        auto ram=(uint8_t*)gb_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        assert(ram && (!pass || ram[12]==41));
        for(int i=0;i<8;i++)gb_retro_run();
        int32_t audio_buf[512]{};
        assert(mix(audio_buf,512));
        assert(state(true));gb_retro_run();assert(state(false));
        ram[12]=41;
        assert(battery(true));
        printf("GB pass %d: video %04x, audio %u Hz\n",pass+1,screen[0],rate);
        close_game();
    }
}

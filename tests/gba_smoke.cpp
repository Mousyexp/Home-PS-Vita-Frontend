#include "gba/player.cpp"
#include <cassert>
using namespace cocoon::gba;
int main(){
    static uint16_t screen[240*160];
    assert(!open_game("probe.zip",".").empty());
    for(int pass=0;pass<2;pass++){
        pixels=(uint8_t*)screen;stride=480;
        assert(open_game("./probe.gba",".").empty());
        auto ram=(uint8_t*)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        if(pass)assert(ram[7]==42);
        for(int i=0;i<8;i++)retro_run();
        auto red=screen[0];
        int32_t buf[512]{};
        assert(mix(buf,512));
        assert(state(true));
        buttons=1<<RETRO_DEVICE_ID_JOYPAD_A;
        for(int i=0;i<8;i++)retro_run();
        printf("video %04x -> %04x, audio %u Hz\n",red,screen[0],rate);
        fflush(stdout);
        assert(red!=screen[0]);
        assert(state(false));
        ram[7]=42;
        assert(battery(true));
        close_game();
    }
}

#pragma once
#include <cstdio>
#include <cstdint>
#include <cstring>
namespace cocoon {
class MusicStream {
    FILE* file=nullptr;
    uint32_t remaining=0;
    static uint32_t le(const unsigned char* b){
        return b[0]|(b[1]<<8)|(b[2]<<16)|(uint32_t(b[3])<<24);
    }
public:
    ~MusicStream(){close();}
    void close(){if(file)std::fclose(file);file=nullptr;remaining=0;}
    bool open(const char* path){
        close();
        file=std::fopen(path,"rb");
        if(!file)return false;
        unsigned char b[16];
        bool pcm=false;
        if(std::fread(b,1,12,file)==12 && !std::memcmp(b,"RIFF",4) && !std::memcmp(b+8,"WAVE",4)){
            for(int i=0;i<64 && std::fread(b,1,8,file)==8;i++){
                uint32_t n=le(b+4);
                if(!std::memcmp(b,"data",4)){
                    if(pcm && n && n%4==0){remaining=n;return true;}
                    break;
                }
                if(n>16777216)break;
                if(!std::memcmp(b,"fmt ",4)){
                    if(n<16 || std::fread(b,1,16,file)!=16)break;
                    pcm=le(b)==0x20001 && le(b+4)==48000 && le(b+12)==0x100004;
                    n-=16;
                }
                if(std::fseek(file,n+(n&1),SEEK_CUR))break;
            }
        }
        close();return false;
    }
    bool ready()const{return file!=nullptr;}
    size_t read(int16_t* out,size_t count){
        if(!file)return 0;
        if(count>remaining/2)count=remaining/2;
        size_t got=std::fread(out,2,count,file);
        remaining-=2*got;
        if(got<count || !remaining)close();
        return got;
    }
};
}

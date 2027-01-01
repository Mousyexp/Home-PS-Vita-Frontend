#include "net/pairing.hpp"
#include <cstdio>
#include <algorithm>
#include <fstream>
#ifdef __vita__
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/kernel/rng.h>
#include "qrcodegen.hpp"
#include <chrono>
#endif
#if defined(__vita__) || defined(PAIR_TEST)
#include <openssl/evp.h>
#endif
namespace cocoon::pairing {
bool save(const std::string& root,const std::string& key){
    if(key.size()<8 || key.size()>512 || key.find_first_of(" \t\r\n")!=std::string::npos)return false;
    auto path=root+"/iidb.key",tmp=path+".new",bak=path+".old";
    std::ofstream out(tmp,std::ios::binary);
    out<<key;out.close();
    if(!out){remove(tmp.c_str());return false;}
    bool existed=bool(std::ifstream(path));
    if(existed && rename(path.c_str(),bak.c_str())){remove(tmp.c_str());return false;}
    if(rename(tmp.c_str(),path.c_str())){
        if(existed)rename(bak.c_str(),path.c_str());
        remove(tmp.c_str());return false;
    }
    remove(bak.c_str());return true;
}
#if defined(__vita__) || defined(PAIR_TEST)
static unsigned char secret[16];
static bool receive(const std::string& root,const std::string& hex){
    if(hex.size()<72||hex.size()>1080||hex.size()%2||hex.find_first_not_of("0123456789abcdef")!=std::string::npos)return false;
    unsigned char buf[540],plain[512];
    for(size_t i=0;i<hex.size();i+=2)buf[i/2]=strtoul(hex.substr(i,2).c_str(),nullptr,16);
    int n=int(hex.size()/2)-28,len=0;
    auto* c=EVP_CIPHER_CTX_new();
    bool ok=c && EVP_DecryptInit_ex(c,EVP_aes_128_ccm(),nullptr,nullptr,nullptr)==1 &&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_SET_IVLEN,12,nullptr)==1 &&
        EVP_CIPHER_CTX_ctrl(c,EVP_CTRL_CCM_SET_TAG,16,buf+12+n)==1 &&
        EVP_DecryptInit_ex(c,nullptr,nullptr,secret,buf)==1 &&
        EVP_DecryptUpdate(c,nullptr,&len,nullptr,n)==1 &&
        EVP_DecryptUpdate(c,plain,&len,buf+12,n)==1 && len==n &&
        std::all_of(plain,plain+n,[](unsigned char v){return v>=33 && v<127;}) &&
        save(root,std::string((char*)plain,n));
    EVP_CIPHER_CTX_free(c);OPENSSL_cleanse(plain,sizeof plain);return ok;
}
#endif
#ifdef __vita__
using Clock=std::chrono::steady_clock;
static Clock::time_point deadline,client_limit;
static int server=-1,client=-1;
static std::string request,response;
static bool saved=false;
static void drop(int& fd){if(fd>=0)sceNetSocketClose(fd);fd=-1;}
void stop(){
    drop(client);drop(server);request.clear();response.clear();
    OPENSSL_cleanse(secret,sizeof secret);
}
static bool nonblock(int fd){
    int one=1;
    return sceNetSetsockopt(fd,SCE_NET_SOL_SOCKET,SCE_NET_SO_NBIO,&one,sizeof one)>=0;
}
bool start(std::vector<unsigned char>& pixels,int& side){
    stop();saved=false;
    SceNetCtlInfo info{};
    if(sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS,&info)<0 ||
        !info.ip_address[0] || std::string(info.ip_address)=="0.0.0.0" ||
        sceKernelGetRandomNumber(secret,sizeof secret)<0)return false;
    SceNetSockaddrIn addr{};addr.sin_len=sizeof addr;addr.sin_family=SCE_NET_AF_INET;
    int port=15000+(int(Clock::now().time_since_epoch().count() % 10000));
    addr.sin_port=sceNetHtons(port);
    if(sceNetInetPton(SCE_NET_AF_INET,info.ip_address,&addr.sin_addr)<0 || !addr.sin_addr.s_addr)return false;
    server=sceNetSocket("HomeSetup",SCE_NET_AF_INET,SCE_NET_SOCK_STREAM,0);
    if(server<0 || !nonblock(server) || sceNetBind(server,(SceNetSockaddr*)&addr,sizeof addr)<0 ||
       sceNetListen(server,3)<0){stop();return false;}
    std::string url="http://"+std::string(info.ip_address)+":"+std::to_string(port)+"/#";
    for(auto byte:secret){char pair[3];snprintf(pair,3,"%02x",byte);url+=pair;}
    auto code=qrcodegen::QrCode::encodeText(url.c_str(),qrcodegen::QrCode::Ecc::MEDIUM);
    int unit=246/(code.getSize()+8);
    side=(code.getSize()+8)*unit;
    pixels.assign(side*side*4,255);
    for(int y=0;y<side;y++)for(int x=0;x<side;x++)
        if(code.getModule(x/unit-4,y/unit-4))std::fill_n(&pixels[4*(y*side+x)],3,0);
    deadline=Clock::now()+std::chrono::minutes(3);return true;
}
int tick(const std::string& root){
    if(server<0)return 0;
    if(Clock::now()>deadline){stop();return saved?1:-1;}
    if(client>=0 && Clock::now()>client_limit)drop(client);
    if(client<0){
        if(saved){stop();return 1;}
        SceNetSockaddrIn peer{};unsigned len=sizeof peer;
        client=sceNetAccept(server,(SceNetSockaddr*)&peer,&len);
        if(client<0)return 0;
        if(!nonblock(client)){drop(client);return 0;}
        client_limit=Clock::now()+std::chrono::seconds(5);
        request.clear();response.clear();
    }
    if(!response.empty()){
        int n=sceNetSend(client,response.data(),response.size(),0);
        if(n>0)response.erase(0,n);
        if(response.empty() || !n)drop(client);
        return 0;
    }
    char data[2048];
    int n=sceNetRecv(client,data,sizeof data,0);
    if(!n || request.size()>6000){drop(client);return 0;}
    if(n<0)return 0;
    request.append(data,n);
    size_t off=request.find("\r\n\r\n");
    if(off==std::string::npos)return 0;
    std::string body;
    bool ok=false;
    if(request.rfind("GET / HTTP/",0)==0){
        std::ifstream page("app0:assets/pair.html",std::ios::binary);
        body.assign(std::istreambuf_iterator<char>(page),{});ok=!body.empty();
    }else if(request.rfind("POST /pair HTTP/",0)==0){
        auto hdr=request.substr(0,off);
        for(char& c:hdr)c=tolower((unsigned char)c);
        auto pos=hdr.find("\r\ncontent-length:");
        if(pos!=std::string::npos){
            auto count=strtoul(hdr.c_str()+pos+17,nullptr,10);
            if(count<=1080 && request.size()-off-4<count)return 0;
            if(count<=1080 && request.size()-off-4==count)
                ok=saved=receive(root,request.substr(off+4));
        }
    }
    response=std::string("HTTP/1.1 ")+(ok?"200 OK":"400 Bad Request")+
        "\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
    return 0;
}
#endif
}

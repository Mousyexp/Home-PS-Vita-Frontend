// Included inside each built-in player namespace. Only the active game owns a texture.
static const char* bezel_id(const std::string& path){
    auto dot=path.find_last_of('.');
    if(dot==std::string::npos)return nullptr;
    auto ext=path.c_str()+dot;
    if(!strcasecmp(ext,".gba"))return "gba";
    if(!strcasecmp(ext,".gb"))return "gb";
    if(!strcasecmp(ext,".gbc"))return "gbc";
    if(!strcasecmp(ext,".nes"))return "nes";
    if(!strcasecmp(ext,".sfc")||!strcasecmp(ext,".smc"))return "snes";
    if(!strcasecmp(ext,".sms"))return "mastersystem";
    if(!strcasecmp(ext,".gg"))return "gamegear";
    if(!strcasecmp(ext,".gen")||!strcasecmp(ext,".md")||!strcasecmp(ext,".smd"))return "genesis";
    return nullptr;
}

static vita2d_texture* load_bezel(const std::string& path){
    auto id=bezel_id(path);
    if(!id)return nullptr;
    ImageRGBA img;
    if(!load_png_rgba(std::string("app0:assets/bezels/")+id+".png",img)
        || img.width!=480 || img.height!=544 || img.pixels.size()!=480*544*4)return nullptr;
    auto t=vita2d_create_empty_texture_format(480,544,SCE_GXM_TEXTURE_FORMAT_R5G6B5);
    if(!t)return nullptr;
    auto data=static_cast<uint8_t*>(vita2d_texture_get_datap(t));
    auto pitch=vita2d_texture_get_stride(t);
    for(int y=0;y<544;++y){
        auto row=reinterpret_cast<uint16_t*>(data+y*pitch);
        auto p=img.pixels.data()+y*480*4;
        for(int x=0;x<480;++x,p+=4)
            row[x]=uint16_t(((p[0]>>3)<<11)|((p[1]>>2)<<5)|(p[2]>>3));
    }
    return t;
}

static void draw_bezel(IRenderer& r,vita2d_texture* t,float w,float h){
    if(!t)return;
    const float x=(960-w)/2,y=(544-h)/2;
    // The texture stores two rails and a solid center strip. Never scale the badges.
    vita2d_draw_texture_part_scale(t,0,0,0,0,236,544,1,1);
    vita2d_draw_texture_part_scale(t,236,0,236,0,8,544,61,1);
    vita2d_draw_texture_part_scale(t,724,0,244,0,236,544,1,1);
    r.draw_rect({x-8,y-8,w+16,h+16},{1,1,1,.16f},7);
    r.draw_rect({x-7,y-7,w+14,h+14},{.045f,.048f,.07f,1},6);
    // The player draws the entire game last, at the same coordinates as with borders off.
}

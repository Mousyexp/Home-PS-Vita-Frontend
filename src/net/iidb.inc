using Json = picojson::value;
static std::string field(const Json& v,const std::string& k){
    if(!v.is<picojson::object>())return {};
    const auto& x=v.get(k);
    return x.is<std::string>()?x.get<std::string>():x.is<double>()?x.serialize():"";
}
static bool matched(const Json& doc,ScrapedMetadata& m){
    if(!doc.is<picojson::object>())return false;
    const auto& match=doc.get("match");
    if(field(match,"status")!="matched")return false;
    const auto& parent=match.get("parent");
    m.title=field(parent,"name");m.publisher=field(parent,"publisher");
    m.developer=field(parent,"developer");m.release_year=field(parent,"year");
    return !m.title.empty();
}
#ifdef __vita__
static bool webp_frames(const std::string& bytes,const std::string& dst,std::string* times){
    WebPData data{reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size()};
    int w,h;
    if(!WebPGetInfo(data.bytes,data.size,&w,&h)||w>2048||h>2048||w*h>2100000)return false;
    auto* decoder=WebPAnimDecoderNew(&data,nullptr);
    if(!decoder)return false;
    int stamp=0,last=-100,count=0;
    uint8_t* pixels=nullptr;
    while(count<36 && stamp<6000 && WebPAnimDecoderHasMoreFrames(decoder) &&
          WebPAnimDecoderGetNext(decoder,&pixels,&stamp)){
        if(times && stamp-last<90)continue;
        int step=1+(std::max(w,h)-1)/(times?192:960);
        int xw=(w+step-1)/step,yh=(h+step-1)/step;
        std::vector<uint8_t> small(xw*yh*4);
        for(int y=0;y<yh;y++)for(int x=0;x<xw;x++)
            memcpy(&small[(y*xw+x)*4],pixels+(y*step*w+x*step)*4,4);
        auto file=times?dst+std::to_string(count)+".png":dst;
        if(!save_png_rgba(file,xw,yh,small.data()))break;
        count++;
        if(!times)break;
        *times+=std::to_string(stamp)+",";
        last=stamp;
    }
    WebPAnimDecoderDelete(decoder);
    return count>0;
}
#endif
static ScrapedMetadata iidb_lookup(std::string& key,const std::string& title,PlatformKind platform,const std::string& base,
                                    std::atomic<bool>& cancel,bool overwrite){
    ScrapedMetadata m;
#ifdef __vita__
    auto resolve=[&](std::string body){
        Json doc;
        if(cancel.load()||key.empty())return doc;
        auto r=http_post_json("https://iidb-api.iisu.network/api/v1/resolve",body,{{"X-API-Key",key}},12000,256*1024);
        if(r.status_code==401||r.status_code==403||r.status_code==429)key.clear();
        if(!r.ok()||!picojson::parse(doc,r.body).empty())return Json{};
        return doc;
    };
    const Json doc=resolve("{\"title\":\""+json_escape(clean_game_title_for_scrape(title))+
        R"(","preferred_console":")"+platform_short_name(platform)+R"(","artwork":"recommended","slots":["icon","boxart","iisu_boxart","banner","hero","logo","screenshot","soundbite"],"include":["parent_metadata","asset_metadata"],"candidates_per_slot":4})");
    if(!matched(doc,m))return {};
    auto fetch=[&](const Json& response,std::string slot,int idx=0,std::string* times=nullptr)->std::string{
        if(cancel.load()||!response.is<picojson::object>())return {};
        const auto& art=response.get("artwork");
        if(!art.is<picojson::object>()||!art.get(slot).is<picojson::array>())return {};
        const auto& items=art.get(slot).get<picojson::array>();
        if(size_t(idx)>=items.size())return {};
        auto url=field(items[idx],"url");
        if(url.find("https://")!=0)return {};
        auto path=base+slot+std::to_string(idx)+(times?"-anim":slot=="soundbite"?".audio":".png");
        if(!times&&!overwrite&&file_nonempty(path))return path;
        auto r=http_get(url,{},16000,5*1024*1024);
        if(!r.ok()||r.body.size()<12)return {};
        auto& b=r.body;
        if(b.compare(8,4,"WEBP")==0)return webp_frames(b,path,times)?path:"";
        if(times || (slot!="soundbite" && b.compare(0,4,"\x89PNG") && b.compare(0,2,"\xff\xd8")))return {};
        std::ofstream out(path,std::ios::binary);
        out.write(b.data(),b.size());out.close();
        return out?path:"";
    };
    m.cover_path=fetch(doc,"icon");
    m.box=fetch(doc,"iisu_boxart");
    if(m.box.empty())m.box=fetch(doc,"boxart");
    if(m.cover_path.empty())m.cover_path=m.box;
    m.hero_path=fetch(doc,"hero");
    auto banner=fetch(doc,"banner");
    if(m.hero_path.empty())m.hero_path=banner;
    else if(!banner.empty())m.gallery=banner+"|";
    m.logo_path=fetch(doc,"logo");
    m.screenshot_path=fetch(doc,"screenshot");
    for(int i=1;i<4;i++){auto s=fetch(doc,"screenshot",i);if(!s.empty())m.gallery+=s+"|";}
    m.sound=fetch(doc,"soundbite");
    auto id=field(doc.get("match").get("parent"),"id");
    if(!id.empty() && id.find_first_not_of("0123456789")==std::string::npos){
        const auto motion=resolve("{\"parent_id\":"+id+R"(,"artwork":"recommended","slots":["icon","iisu_boxart","boxart"],"artwork_filters":{"animated":true}})");
        for(auto slot:{"icon","iisu_boxart","boxart"}){
            std::string times;
            auto path=fetch(motion,slot,0,&times);
            if(!path.empty()&&!times.empty()){m.frames=path+"|"+times;break;}
        }
    }
#endif
    return m;
}

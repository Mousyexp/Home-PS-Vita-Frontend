#pragma once
#include "data/library.hpp"
#include <array>
#include <fstream>
#include <map>
#include <set>
#include <cctype>

namespace cocoon {
struct Categories {
    std::set<std::string> singles,apps,games;
    static constexpr int count=74, retro=45, other=59;
    static constexpr const char* names[count]={
        "Action","Rhythm","Platformers","Sandbox","RPG","Racing","Sports",
        "Fighting","Shooter","Strategy","Puzzle","Casual / Board","Survival","Horror",
        "Adventure","Simulation","Arcade","Visual Novel","Tower Defense","Card Game","Roguelike",
        "Co-op","Open World","Indie","MMORPG","Hack & Slash","Bullet Hell","NSFW",
        "Metroidvania","Stealth","Party","MOBA","Crafting","Flight Sim","Space",
        "Beat 'em Up","Turn-based","City Builder","Tycoon","Trivia / Quiz","Soulslike","Detective",
        "Farming Sim","Dungeon Crawler","RTS","Retro","JRPG","Point & Click","Tactical",
        "Deckbuilder","Auto Battler","Dating Sim","Speedrunning","Text Adventure","Local Multi","Modded",
        "Story","Nintendo","Ecchi","Collections",
        "Nintendo DS","Game Boy Advance","Wii","GameCube","SNES","Nintendo 64","3DS",
        "Wii U","Switch","PlayStation","PS2","PSP","PS Vita","Other ports"
    };
    bool genres=false, configured=false, normal_roms=false;
    using Groups=std::map<int,std::set<std::string>>;
    Groups groups;
    bool hidden(const GameItem& g)const{return !normal_roms && old(g.platform);}
    static bool retro_system(const std::string& id){return id.rfind("retro/",0)==0;}
    static std::string retro_id(PlatformKind p){return "retro/"+std::to_string(int(p));}
    std::map<std::string,int> assignments, icons;
    std::map<std::string,std::set<int>> pinned;

    static bool old(PlatformKind p){
        using P=PlatformKind;
        switch(p){
            case P::Ps1: case P::Gba: case P::Snes: case P::Nes: case P::N64:
            case P::GbGbc: case P::Genesis: case P::Dreamcast:return true;
            default:return false;
        }
    }
    static std::string key(int i,const std::string& parent){
        return "cat:"+std::to_string(i)+":"+parent;
    }
    static int index(const std::string& id){
        if(id.rfind("cat:",0)!=0)return -1;
        int n=0;
        for(size_t i=4;i<id.size();++i){
            if(id[i]==':')return i>4?n:-1;
            if(id[i]<'0'||id[i]>'9')return -1;
            n=n*10+id[i]-'0';
            if(n>=count)return -1;
        }
        return -1;
    }
    static std::string parent(const std::string& id){
        return index(id)<0?id:id.substr(id.find(':',4)+1);
    }
    static std::string normalized(const std::string& text){
        std::string out;
        for(unsigned char c:text)if(std::isalnum(c))out+=char(std::tolower(c));
        return out;
    }
    static int detect(const std::string& genre){
        auto s=normalized(genre);
        if(s.empty())return other;
        static const std::map<std::string,int> exact=[]{
            std::map<std::string,int> m;
            for(int i=0;i<60;++i)m[normalized(names[i])]=i;
            return m;
        }();
        auto it=exact.find(s);
        if(it!=exact.end())return it->second;
        static const std::pair<const char*,int> aliases[]={
            {"visualnovel",17},{"roleplaying",4},{"jrpg",46},{"rpg",4},{"platform",2},
            {"racing",5},{"driving",5},{"rhythm",1},{"music",1},{"sports",6},{"fighting",7},
            {"shooter",8},{"shootemup",8},{"strategy",9},{"puzzle",10},{"board",11},
            {"survival",12},{"horror",13},{"simulation",15},{"arcade",16},{"action",0},{"adventure",14}};
        for(auto& a:aliases)if(s.find(a.first)!=std::string::npos)return a.second;
        return other;
    }
    int category(const GameItem& g,bool global)const{
        if(global && old(g.platform))return retro;
        auto it=assignments.find(g.id);
        return it==assignments.end()?detect(g.genre):it->second;
    }
    int icon(const std::string& id)const{
        auto it=icons.find(id);
        return it==icons.end()?index(id):it->second;
    }
    bool enabled(const std::string& scope,int i)const{
        auto it=pinned.find(scope);
        return it!=pinned.end() && it->second.count(i);
    }
    // Virtual folders never mutate the scanned library or its saved system order.
    void build(const LibraryData& lib,std::string& id,std::vector<GameItem>& out)const{
        out.clear();
        int filter=index(id);
        auto scope=parent(id);
        if(retro_system(id) && genres && !normal_roms){
            for(auto& g:lib.games)if(hidden(g) && retro_id(g.platform)==id)out.push_back(g);
            if(!out.empty())return;
        }
        if(!scope.empty() && !lib.find_folder(scope)){scope.clear();id.clear();filter=-1;}
        if(scope.empty() && !genres){id.clear();out=lib.home_items;return;}
        std::array<int,count> totals{};
        if(scope.empty()){
            if(filter==retro && !normal_roms){
                std::map<PlatformKind,int> systems;
                for(auto& g:lib.games)if(hidden(g))++systems[g.platform];
                for(auto& [platform,n]:systems){
                    GameItem f;f.id=f.folder_id=retro_id(platform);f.is_folder=true;
                    f.title=platform_short_name(platform);f.platform=platform;
                    f.subtitle=std::to_string(n)+" games";out.push_back(std::move(f));
                }
                if(!out.empty())return;
                id.clear();filter=-1;
            }
            if(filter>=0 && !enabled("",filter)){id.clear();filter=-1;}
            auto pins=pinned.find("");
            for(auto& g:lib.games){
                if(hidden(g)){++totals[retro];if(filter<0 && singles.count(g.id))out.push_back(g);continue;}

                if(pins!=pinned.end())for(int k:pins->second){
                    if(!normal_roms && k==retro)continue;
                    auto it=groups.find(k);
                    if(it==groups.end() || !it->second.count(g.id))continue;
                    ++totals[k];
                    if(k==filter)out.push_back(g);
                }
                if(filter<0 && singles.count(g.id))out.push_back(g);
            }
            if(filter>=0)return;
            std::vector<GameItem> folders;
            for(int k=0;k<count;++k){
                if(k==retro && !normal_roms ? !totals[k] : !enabled("",k))continue;
                GameItem f;f.id=f.folder_id=key(k,"");f.is_folder=true;
                f.title=names[k];f.subtitle=std::to_string(totals[k])+" games";
                f.platform=PlatformKind::Other;folders.push_back(std::move(f));
            }
            out.insert(out.begin(),folders.begin(),folders.end());
            return;
        }
        auto pins=pinned.find(scope);
        auto collect=[&](const GameItem& g){
            if(filter<0 && !scope.empty() && (pins==pinned.end() || pins->second.empty())){
                out.push_back(g);return;
            }
            auto match=assignments.find(g.id);
            int i=match==assignments.end()?-1:match->second;
            if(filter>=0){if(i==filter)out.push_back(g);}
            else if(scope.empty() || enabled(scope,i))++totals[i];
            else out.push_back(g);
        };
        if(scope.empty()){for(auto& g:lib.games)collect(g);}
        else for(auto* g:lib.items_in_folder(scope))collect(*g);
        if(filter>=0)return;
        for(int i=0;i<count;++i)if(totals[i] || enabled(scope,i)){
            GameItem folder;
            folder.is_folder=true;
            folder.id=folder.folder_id=key(i,scope);
            folder.title=names[i];
            folder.subtitle=std::to_string(totals[i])+" games";
            folder.platform=PlatformKind::Other;
            folder.accent_color=Color::from_hex(0x8770EA);
            out.push_back(std::move(folder));
        }
    }
    void load(const std::string& root){
        *this=Categories{};
        std::ifstream in(root+"/categories.tsv");
        char kind;int i;std::string id;
        while(in>>kind>>i && in.get()=='\t' && std::getline(in,id)){
            if(!id.empty() && id.back()=='\r')id.pop_back();
            if(i<0 || i>=count)continue;
            if(kind=='S')singles.insert(id);
            if(kind=='B')(i?games:apps).insert(id);
            if(kind=='M')genres=i==1;
            if(kind=='C')configured=i==1;
            if(kind=='R')normal_roms=i==1;
            if(kind=='G')groups[i].insert(id);
            if(kind=='A')assignments[id]=i;
            if(kind=='I')icons[id]=i;
            if(kind=='P')pinned[id].insert(i);
        }
    }
    bool save(const std::string& root)const{
        std::ofstream out(root+"/categories.tsv");
        out<<"M "<<genres<<"\t-\n";
        out<<"C "<<configured<<"\t-\nR "<<normal_roms<<"\t-\n";
        for(auto& group:groups)for(auto& game:group.second)out<<"G "<<group.first<<'\t'<<game<<'\n';
        for(auto& a:assignments)out<<"A "<<a.second<<'\t'<<a.first<<'\n';
        for(auto& a:icons)out<<"I "<<a.second<<'\t'<<a.first<<'\n';
        for(auto& p:pinned)for(int i:p.second)out<<"P "<<i<<'\t'<<p.first<<'\n';
        for(auto& id:singles)out<<"S 1\t"<<id<<'\n';
        for(auto& id:apps)out<<"B 0\t"<<id<<'\n';
        for(auto& id:games)out<<"B 1\t"<<id<<'\n';
        out.close();return bool(out);
    }
};
}

#pragma once
#include "game.h"
#include <algorithm>
#include <cmath>

namespace TFE_Outlaws
{
// The artwork is authored at 640x480. Keep all positions in those units
// until the Pinedra presentation pass, including the NWX frame pivots.
struct HudArt
{
    struct Item
    {
        std::string name;
        Sprite small,left,center,right;
    };
    std::map<int,Item> icons;
    std::vector<Sprite> digits,hearts,bar,badge;
    HudFont font;
    struct Line
    {
        std::string value;
        Sprite art{};
        void set(const HudFont& font,const std::string& text)
        {
            if (value==text) return;
            value=text;
            int width=2;
            for (unsigned char c:text) width+=font.letters[c].advance;
            art.width=std::min(width,632);
            art.height=font.height+2;
            art.pixels.assign(art.width*art.height,0);
            int pen=1;
            for (unsigned char c:text)
            {
                const auto& g=font.letters[c];
                for (int y=0;y<g.height;y++) for (int x=0;x<g.width;x++)
                {
                    if (!font.pixels[g.offset+y*g.width+x]) continue;
                    const int col=pen+g.x+x,row=font.baseline+g.y+y;
                    if (col<0 || col>=art.width-1 || row<0 || row>=art.height-1) continue;
                    const int pos=row*art.width+col;
                    art.pixels[pos]=255;
                    art.pixels[pos+art.width+1]=31;
                }
                pen+=g.advance;
                if (pen>=art.width) break;
            }
        }
    };
    std::array<Line,10> messages;
    Line description;

    void load(const std::string& dir)
    {
        if (!bar.empty()) return;
        font=readFont(dir,"INFO.LAF");
        digits=spriteBank(dir,"NUMBERS.NWX",20);
        hearts=spriteBank(dir,"INTHEART.NWX",3);
        badge=spriteBank(dir,"HBADGE.NWX",18);
        auto add=[&](int id,const std::string& file,const std::string& name){
            const bool special=id==80 || id==82;
            auto frames=spriteBank(dir,file+".NWX",special ? 5 : 4);
            icons[id]={name,std::move(frames[special ? 1 : 3]),std::move(frames[special ? 3 : 0]),
                       std::move(frames[special ? 2 : 1]),std::move(frames[special ? 4 : 2])};
        };
        add(80,"IBADGE","Badge");
        add(81,"IDOCBAG","Doctor bag");
        add(82,"IELIXER","Elixir");
        add(84,"ISCOPE","Rifle scope");
        add(100,"IIRONKEY","Iron key");
        add(101,"IBRSSKEY","Brass key");
        add(102,"ISTEEKEY","Steel key");
        for (int i=0;i<5;i++) add(103+i,std::string("ISQRKEY")+char('A'+i),std::string("Square key ")+char('A'+i));
        add(108,"IRKEY","Round key");
        add(109,"IINK","Ink");
        add(110,"ISHOVEL","Shovel");
        add(111,"ICROWBAR","Crowbar");
        add(112,"IGEAR1","Gear");
        add(115,"IDOC","Document");
        add(116,"ICHICK","Chicken");
        add(Lantern,"ILANTERN","Lantern");
        add(Oil,"IOIL","Oil");
        add(Armor,"IBPLATE","Armor");
        bar=spriteBank(dir,"INTERFAC.NWX",4);
    }

    template<class Draw>
    void panel(const Game& g,Draw draw)
    {
        const auto& state=g.hud;
        if (state.panel<=0) return;
        const int offset=int(std::round(92*(1-state.panel)));
        auto card=[&](const Sprite& image,int x,float amount){
            if (amount<=0) return;
            draw(image,x+image.pivotX,440+image.pivotY+offset+int((1-amount)*48),639,439+offset);
        };
        for (int i=0;i<10;i++)
        {
            const bool shadow=i<9 && state.hearts[i+1]>0;
            card(hearts[shadow],590-8*i,state.hearts[i]);
        }
        card(hearts[2],558,state.skull);
        const int weapon=state.weapon;
        const auto& slot=g.guns[weapon];
        const auto& poses=slot.poses;
        if (weapon!=Knife && weapon!=Fists && !poses.tracks[Poses::Card].empty())
        {
            const auto& face=poses.frames[poses.tracks[Poses::Card].front()];
            const auto& back=poses.tracks[Poses::Shadow];
            const auto& shadow=back.empty() ? face : poses.frames[back.front()];
            const int unit=slot.capacity>12 ? 10 : 1;
            const int count=std::min(12,(slot.capacity+unit-1)/unit);
            const int step=std::min(face.width*3/4,(128-face.width)/std::max(1,count-1));
            const int right=74+(face.width/2+step*(count-1))/2;
            for (int i=0;i<count;i++)
            {
                const bool overlap=i+1<count && state.cartridges[i+1]>0;
                card(overlap ? shadow : face,right-step*i,state.cartridges[i]*state.slide);
            }
            int value=std::min(999,state.reserve);
            for (int i=0;value;i++,value/=10)
                card(digits[2*(value%10)+(value<10)],229-25*i,state.digits*state.slide);
        }
        auto meter=[&](int id,int x){
            const int n=g.quantity(id);
            if (n>0) card(icons.at(id).small,x,.5f+std::min(150,n)/300.f);
        };
        if (g.lampOn()) meter(Oil,400);
        meter(Armor,470);
        auto it=icons.find(state.displayed);
        if (it!=icons.end()) card(it->second.small,435,state.item);
        draw(bar[0],0,480+bar[0].pivotY+offset,639,479);
        const auto& gauge=bar[g.submerged>0 ? 3 : 1];
        const float fraction=g.submerged>0 ? 1-g.submerged/30 : g.stamina/100;
        const int x=320+gauge.pivotX,y=480+gauge.pivotY+offset;
        draw(bar[2],x,y,639,479);
        draw(gauge,x,y,x+int(gauge.width*(.15f+.85f*fraction))-1,479);
    }

    template<class Draw>
    void browser(const Game& g,Draw draw)
    {
        const int id=g.hud.selected;
        int previous=0,next=0,first=0,last=0;
        for (const auto& entry:g.script.inventory)
        {
            const int key=entry.first;
            if (entry.second<=0 || key>Lantern || !icons.count(key)) continue;
            if (!first) first=key;
            last=key;
            if (key<id) previous=key;
            if (key>id && !next) next=key;
        }
        if (!previous) previous=last;
        if (!next) next=first;
        auto at=[&](const Sprite& s,int x){draw(s,x+s.pivotX,325+s.pivotY,639,479);};
        if (previous && previous!=id) at(icons.at(previous).left,282);
        if (next && next!=id && next!=previous) at(icons.at(next).right,358);
        std::string label="Inventory empty";
        if (id)
        {
            auto it=icons.find(id);
            if (it!=icons.end())
            {
                at(it->second.center,320);
                label=it->second.name;
            }
            else label=id==117 ? "Gold bar" : id==118 ? "Gold sack" : "Item";
            if (g.quantity(id)>1) label+=" x "+std::to_string(g.quantity(id));
        }
        description.set(font,label);
        draw(description.art,320-description.art.width/2,350,639,479);
    }
};
}

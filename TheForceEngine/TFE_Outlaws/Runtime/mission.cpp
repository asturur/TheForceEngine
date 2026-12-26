#include "game.h"
#include "effects.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace TFE_Outlaws
{
namespace
{
constexpr float radians=.01745329252f;
float number(const std::string& value)
{
    const float n=std::strtof(value.c_str(),nullptr);
    if (!std::isfinite(n) || std::abs(n)>1000000) throw std::runtime_error("Invalid INF number");
    return n;
}
bool morph(const std::string& type) { return type.find("MORPH_")==0; }
}
void Animation::advance(int target)
{
    if (target>=0)
    {
        if (size_t(target)>=program.size()) return;
        pc=target;
    }
    stopped=false;
    // A malformed branch must never hang the simulation.
    for (size_t i=0;i<program.size() && size_t(pc)<program.size();i++)
    {
        const auto& cmd=program[pc++];
        switch (cmd.op)
        {
            case Rate: rate=std::max(1,std::min(120,cmd.arg)); break;
            case Goto: pc=cmd.arg; break;
            case Sound: playMovementSound(cmd.sound,.55f); break;
            case Stop: stopped=true; return;
            case Frame:
                frame=cmd.arg;
                remaining=120/rate;
                if (size_t(pc)<program.size() && program[pc].op==Stop)
                {
                    ++pc;
                    stopped=true;
                }
                return;
        }
    }
    stopped=true;
}
void Animation::update()
{
    if (!stopped && --remaining<=0) advance();
}
void Mission::read(Level& level,const std::string& assets)
{
    const auto scriptFile=assets+level.mission+"/WORLD.INF";
    std::ifstream localized(assets+"LOCAL.MSG");
    for (std::string line;std::getline(localized,line);)
    {
        const auto first=line.find('"'),last=line.rfind('"');
        const int id=std::atoi(line.c_str());
        if (id>=100 && id<900 && first<last) messages[id]=line.substr(first+1,last-first-1);
    }
    std::ifstream file(scriptFile);
    if (!file) throw std::runtime_error("Missing "+scriptFile);
    for (size_t i=0;i<level.sectors.size();i++)
        if (!level.sectors[i].name.empty()) names[level.sectors[i].name]=i;
    std::string text,name;
    u32 wall=0;
    int sector=-1;
    Action* a=nullptr;
    std::string client;
    bool implicit=false;
    // A CLIENT with no MESSAGE sends a default trigger, including paired Train doors.
    auto finishClient=[&] {
        if (implicit) a->signals.push_back({-1,client,"NEXT_STOP",0});
        implicit=false;
        client="SYSTEM";
    };
    while (std::getline(file,text))
    {
        std::istringstream input(text);
        std::vector<std::string> f;
        for (std::string word;input>>word;)
        {
            if (word[0]=='#' && (f.empty() || f.back()!="NUM:")) break;
            for (char& c:word) c=std::toupper((unsigned char)c);
            f.push_back(word);
        }
        if (f.size()<2) continue;
        const auto& key=f[0];
        if (key=="ITEM:" || key=="CLASS:" || key=="CLIENT:") finishClient();
        if (key=="ITEM:")
        {
            name=f.at(3);
            wall=0;
            sector=names.count(name) ? names.at(name) : -1;
            if (f.size()>5 && f[4]=="NUM:")
            {
                if (f[5][0]=='#') wall=std::stoul(f[5].substr(1),nullptr,16);
                else if (sector>=0)
                {
                    const size_t j=std::stoul(f[5]);
                    if (j<level.sectors[sector].walls.size()) wall=level.sectors[sector].walls[j].id;
                }
            }
            a=nullptr;
        }
        else if (key=="CLASS:")
        {
            actions.emplace_back();
            a=&actions.back();
            a->name=name;
            a->sector=sector;
            a->line=wall;
            a->type=f.at(2);
            a->trigger=f[1]=="TRIGGER";
            a->single=a->type=="SINGLE";
            a->mask=a->type=="EXPLODE" ? 64|4096 : a->trigger ? (wall ? 3 : 48) : 0;
        }
        else if (a)
        {
            if (key=="EVENT_MASK:") a->mask=int(number(f[1]));
            else if (key=="OBJECT:") a->required=int(number(f[1]));
            else if (key=="OBJECT_EXCLUDE:") a->exclude=int(number(f[1]));
            else if (key=="MASTER:") a->enabled=f[1]!="OFF" && f[1]!="0FF";
            else if (key=="ANGLE:") a->angle=number(f[1])*radians;
            else if (key=="CENTER:") { a->cx=number(f[1]); a->cz=number(f.at(2)); }
            else if (key=="SPEED:") a->speed=number(f[1]);
            else if (key=="STOP:")
            {
                float wait=f.size()<3 ? 0 : f[2]=="HOLD" ? -1 : f[2]=="TERMINATE" ? -2 : number(f[2]);
                a->stops.push_back({number(f[1]),wait});
            }
            else if (key=="SLAVE:" && names.count(f[1])) a->slaves.push_back(names.at(f[1]));
            else if (key=="CLIENT:") { client=f[1]; implicit=true; }
            else if (key=="SOUND:" && f.size()>2)
            {
                const int slot=int(number(f[1]))-1;
                auto wav=f[2];
                if (wav=="TRAINDR2.WAV.WAV") wav="TRAINDR2.WAV";
                if (slot>=0 && slot<3 && wav.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.")==std::string::npos
                    && wav.size()>4 && wav.substr(wav.size()-4)==".WAV")
                {
                    a->sounds[slot]=assets+wav;
                    loadMovementSound(a->sounds[slot]);
                }
            }
            else if (key=="MESSAGE:")
            {
                const bool onStop=std::isdigit((unsigned char)f[1][0]);
                const size_t j=onStop ? 3 : 1;
                if (onStop && f.size()<3) continue;
                if (!onStop) implicit=false;
                a->signals.push_back({onStop ? int(number(f[1])) : -1,onStop ? f[2] : client,
                                      j<f.size() ? f[j] : "NEXT_STOP",
                                      f.size()>j+1 ? int(number(f[j+1])) : 0});
            }
        }
    }
    finishClient();

    // WORLD.LVT supplies hinged doors that have no corresponding INF item.
    // Append them in map order to preserve authored action indices in saves.
    authoredCount=actions.size();
    constexpr u32 hinged=0x100, reverseSwing=0x200;
    for (size_t i=0;i<level.sectors.size();++i)
    {
        const auto& room=level.sectors[i];
        if (!(room.flags&hinged) || room.shape.edge.empty()) continue;
        const auto pivot=room.shape.vtx[room.shape.edge.front().i0];
        actions.emplace_back();
        auto& door=actions.back();
        door.name=room.name;
        door.sector=i;
        door.type="MORPH_SPIN2";
        door.mask=48;
        door.cx=pivot.x;
        door.cz=pivot.z;
        door.speed=70;
        door.stops={{0,-1},{room.flags&reverseSwing ? -85.f : 85.f,-1}};
        door.sounds[0]=assets+"DOOR"+std::to_string(1+i%5)+".WAV";
        door.sounds[2]=assets+"DOORCLS.WAV";
        loadMovementSound(door.sounds[0]);
        loadMovementSound(door.sounds[2]);
    }
    for (auto& action:actions)
    {
        if (action.sector<0) continue;
        if (!action.stops.empty())
        {
            action.value=action.stops[0].value;
            action.wait=action.stops[0].wait;
        }
        if (!morph(action.type)) continue;
        auto& vertices=movers[action.sector];
        if (!vertices.empty()) continue;
        std::set<std::pair<int,int>> points;
        auto& s=level.sectors[action.sector];
        for (size_t j=0;j<s.walls.size();j++)
        {
            const auto& w=s.walls[j];
            if (!(s.flags&hinged) && !(w.flags&64)) continue;
            const auto edge=s.shape.edge[j];
            points.emplace(action.sector,edge.i0);
            points.emplace(action.sector,edge.i1);
            if (w.next>=0)
            {
                auto mirror=level.sectors[w.next].shape.edge.at(w.mirror);
                points.emplace(w.next,mirror.i0);
                points.emplace(w.next,mirror.i1);
            }
        }
        for (auto p:points) vertices.push_back({p.first,p.second,level.sectors[p.first].shape.vtx[p.second]});
    }
}
void Mission::notify(const std::string& text)
{
    if (text.empty()) return;
    if (notices.size()==10) notices.erase(notices.begin());
    notices.push_back({text,3.f});
}
void Mission::ageMessages(float seconds)
{
    for (auto& line:notices) line.remaining-=seconds;
    while (!notices.empty() && notices.front().remaining<=0) notices.erase(notices.begin());
}
void Mission::dispatch(Game& g,const Signal& s,int depth)
{
    if (depth>12) return;
    if (s.client=="SYSTEM")
    {
        if (s.verb=="END_LEVEL") g.finished=true;
        if (s.verb=="TRIGGER_MOVIE") movie="RAM";
        if (s.verb=="USER_MSG") notify(messages.count(s.arg) ? messages.at(s.arg) : "LOCKED");
        return;
    }
    const auto open=s.client.find('(');
    const auto name=s.client.substr(0,open);
    u32 wall=0;
    if (open!=std::string::npos)
    {
        if (!names.count(name)) return;
        const auto& walls=g.level.sectors[names.at(name)].walls;
        const auto ref=s.client.substr(open+1);
        if (ref.empty()) return;
        if (ref[0]=='#') wall=std::stoul(ref.substr(1),nullptr,16);
        else
        {
            const size_t index=std::stoul(ref);
            if (index>=walls.size()) return;
            wall=walls[index].id;
        }
    }
    if (wall && names.count(name) && (s.verb=="NEXT_STOP" || s.verb=="GOTO_STOP"))
    {
        for (auto& anim:g.level.animations)
            if (anim.sector==names.at(name) && anim.wall==wall)
            {
                if (s.verb=="GOTO_STOP") anim.advance(s.arg);
                else if (anim.stopped) anim.advance();
            }
    }
    for (auto& a:actions)
    {
        if (a.name!=name || a.line!=wall) continue;
        if (s.verb=="MASTER_ON") a.enabled=true;
        else if (s.verb=="MASTER_OFF") a.enabled=false;
        else if (s.verb=="NEXT_STOP" || s.verb=="GOTO_STOP")
        {
            if (!a.trigger) activate(g,a,s.verb=="GOTO_STOP" ? s.arg : -1,depth+1);
        }
    }
}
static bool movementSound(const Game& g,const Mission::Action& a,int slot)
{
    if (a.sounds[slot].empty()) return false;
    const auto& vertices=g.level.sectors[a.sector].shape.vtx;
    float distance=80;
    for (const auto& v:vertices)
        distance=std::min(distance,std::hypot(v.x-g.eye.x,v.z-g.eye.z));
    return playMovementSound(a.sounds[slot],.65f*(1-distance/80));
}
void Mission::activate(Game& g,Action& a,int target,int depth)
{
    if (!a.enabled || depth>12 || a.sector<0) return;
    if (a.required && !inventory[a.required]) return;
    if (a.exclude && inventory[a.exclude]) return;
    if (a.trigger)
    {
        if (a.single) a.enabled=false;
        for (const auto& s:a.signals) if (s.stop<0) dispatch(g,s,depth+1);
        return;
    }
    if (a.type=="EXPLODE")
    {
        auto& room=g.level.sectors[a.sector];
        for (auto& w:room.walls) if (w.next>=0)
        {
            const auto& adjacent=g.level.sectors[w.next];
            room.floor=std::min(room.floor,adjacent.floor);
            room.ceiling=std::max(room.ceiling,adjacent.ceiling);
        }
        a.enabled=false;
        return;
    }
    if (a.stops.empty() || (a.active && target<0)) return;
    if (target<0) target=(a.current+1)%a.stops.size();
    if (size_t(target)>=a.stops.size()) return;
    a.goal=target;
    a.active=true;
    a.wait=-1;
    if (!movementSound(g,a,0) && !movementSound(g,a,1) && a.mask && a.type!="CHANGE_LIGHT")
        g.effects|=1u<<Lift;
}
void Mission::event(Game& g,int sector,u32 line,int mask)
{
    if (actions.empty()) return;
    // Resolve both OBJECT and OBJECT_EXCLUDE against the inventory at
    // activation time. Only spend a gear when the Mill counter accepts it.
    bool spendGear=false;
    for (auto& a:actions)
    {
        if (a.sector!=sector || !(a.mask&mask) || a.line!=line) continue;
        if (a.required==112 && a.enabled && inventory[112]>0)
        {
            const auto counter=std::find_if(actions.begin(),actions.end(),[](const Action& c){
                return c.name=="GRDUMMY" && !c.trigger;
            });
            if (counter==actions.end() || counter->active || counter->current>=3) continue;
            activate(g,a);
            spendGear=counter->active;
        }
        else activate(g,a);
    }
    if (spendGear) --inventory[112];
}
void Mission::apply(Game& g,Action& a,float delta)
{
    auto& map=g.level;
    const auto change=[&](int i){
        auto& room=map.sectors[i];
        if (a.type=="VELOCITY_X") room.flowX=a.value;
        if (a.type=="VELOCITY_Y") room.flowY=a.value;
        if (a.type=="VELOCITY_Z") room.flowZ=a.value;
        if (a.type=="CHANGE_LIGHT") room.ambient=std::max(0,std::min(31,int(a.value)));
        if (a.type=="MOVE_FLOOR" || a.type=="MOVE_FC") room.floor+=delta;
        if (a.type=="MOVE_CEILING" || a.type=="MOVE_FC") room.ceiling+=delta;
        if (a.type=="SCROLL_FLOOR" || a.type=="SCROLL_WALL")
        {
            auto scroll=[&](Surface& surface){
                surface.u=std::fmod(surface.u+delta*std::sin(a.angle),1024.f);
                surface.v=std::fmod(surface.v+delta*std::cos(a.angle),1024.f);
            };
            if (a.type=="SCROLL_FLOOR") scroll(room.ground);
            else for (auto& w:room.walls)
            {
                if (a.line && w.id!=a.line) continue;
                if (w.flags&128) scroll(w.mid);
                if (w.flags&64) scroll(w.top);
                if (w.flags&256) scroll(w.bottom);
            }
            room.scrolled=true;
        }
    };
    change(a.sector);
    for (int i:a.slaves) change(i);
    if (!morph(a.type)) return;
    const float angle=a.value*radians;
    const float cs=std::cos(angle),sn=std::sin(angle);
    int last=-1;
    for (const auto& v:movers.at(a.sector))
    {
        auto& room=map.sectors[v.sector];
        auto& p=room.shape.vtx[v.index];
        if (a.type.find("SPIN")!=std::string::npos)
        {
            const float dx=v.base.x-a.cx,dz=v.base.z-a.cz;
            p={a.cx+cs*dx-sn*dz,a.cz+cs*dz+sn*dx};
        }
        else p={v.base.x+a.value*std::sin(a.angle),v.base.z+a.value*std::cos(a.angle)};
        room.moved=true;
        if (last>=0 && last!=v.sector) TFE_Polygon::computePolygonBounds(&map.sectors[last].shape);
        last=v.sector;
    }
    if (last>=0) TFE_Polygon::computePolygonBounds(&map.sectors[last].shape);
}
void Mission::step(Game& g,bool use)
{
    for (auto& anim:g.level.animations) anim.update();
    for (auto& t:g.targets)
    {
        if (t.sector!=g.sector || t.health<=0 || t.definition.kind!="PICKUP") continue;
        if (std::abs(g.eye.y-t.position.y)>7 || std::hypot(g.eye.x-t.position.x,g.eye.z-t.position.z)>3) continue;
        const auto& d=t.definition;
        if (d.heal && g.life>=100) continue;
        g.life=std::min(100,g.life+d.heal);
        if (d.use==80) g.hud.badgeTime=30;
        else if (d.use)
        {
            inventory[d.use]+=d.count;
            g.hud.selected=d.use;
        }
        auto give=[&](const std::string& item,int count) {
            if (item=="IBPLATE") inventory[Armor]=std::min(150,inventory[Armor]+count);
            if (item=="IOIL") inventory[Oil]=std::min(g.oilCapacity,inventory[Oil]+count);
            if (item=="ILANTERN") { inventory[Lantern]=1; g.hud.selected=Lantern; }
            const char* weapons[]={"IPISTOL","IRIFLE","ISGUN","IDBSGUN","ISAWGUN","IDYNAM","IKNIFE","IGATGUN"};
            for (int i=0;i<Fists;i++) if (item==weapons[i])
            {
                if (g.owned[i] && i!=Knife)
                {
                    if (g.gun==i) g.reserve+=count;
                    else g.guns[i].saved+=count;
                }
                g.owned[i]=true;
            }
            const int slot=item=="IBULLIT" ? 0 : item=="ICART" ? 1 : item=="ISHELLS" ? 2 : -1;
            if (slot==g.gun) g.reserve+=count;
            else if (slot>=0) g.guns[slot].saved+=count;
        };
        give(d.item,d.count);
        for (const auto& extra:d.bonus) give(extra.first,extra.second);
        auto msg=messages.find(d.pickupMessage);
        if (msg!=messages.end())
        {
            auto line=msg->second;
            auto at=line.find("%d");
            if (at!=std::string::npos) line.replace(at,2,std::to_string(d.count));
            notify(line);
        }
        else notify(d.heal ? "HEALTH" : d.anim.substr(0,d.anim.find('.')));
        t.health=0;
        g.effects|=1u<<Switch;
    }
    if (use && !usingDoor) g.use();
    usingDoor=use;
    for (auto& a:actions)
    {
        if (!a.enabled || a.trigger || a.sector<0) continue;
        if (a.stops.empty())
        {
            if (a.type=="SCROLL_WALL" || a.type=="SCROLL_FLOOR") apply(g,a,a.speed*Game::tick);
            continue;
        }
        if (!a.active && a.wait>=0)
        {
            a.wait-=Game::tick;
            if (a.wait<=0) activate(g,a);
        }
        if (!a.active) continue;
        const auto stop=a.stops[a.goal];
        const float distance=stop.value-a.value;
        const float limit=std::abs(a.speed)*Game::tick;
        const bool arrived=std::abs(distance)<=limit || !limit;
        const float delta=arrived ? distance : std::copysign(limit,distance);
        a.value+=delta;
        apply(g,a,delta);
        if (!arrived) continue;
        movementSound(g,a,2);
        a.current=a.goal;
        a.active=false;
        a.wait=stop.wait;
        if (a.wait==-2) a.enabled=false;
        for (const auto& s:a.signals) if (s.stop==a.current) dispatch(g,s,0);
    }
}
}

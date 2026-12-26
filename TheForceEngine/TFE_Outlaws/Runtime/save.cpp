#include "game.h"
#include <TFE_FileSystem/stream.h>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace TFE_Outlaws
{
namespace
{
// Keep the save independent of pointers, allocator layout and asset storage.
struct Archive
{
    Stream& stream;
    bool write;
    template<class T> void scalar(T& v)
    {
        static_assert(sizeof(T)==4,"Outlaws saves use 32-bit scalars");
        if (write) stream.writeBuffer(&v,4);
        else if (stream.readBuffer(&v,4)!=4) throw std::runtime_error("Truncated Outlaws save");
        if (std::is_floating_point<T>::value)
            if (!std::isfinite(v) || std::abs(double(v))>1000000) throw std::runtime_error("Invalid save coordinate");
    }
    void scalar(bool& b)
    {
        u32 value=b;
        scalar(value);
        if (value>1) throw std::runtime_error("Invalid save flag");
        b=value!=0;
    }
    void match(u32 n)
    {
        u32 read=n;
        scalar(read);
        if (read!=n) throw std::runtime_error("Outlaws data differs from save");
    }
    template<class... T> void operator()(T&... v) { int unused[]={0,(scalar(v),0)...}; (void)unused; }
    void camera(Camera& c) { (*this)(c.x,c.y,c.z,c.yaw,c.pitch); }
};
}
void Game::serialize(Stream& stream,bool write,u32 version)
{
    Archive ar{stream,write};
    ar.match(level.sectors.size());
    ar.match(targets.size());
    // Older saves end after the INF actions. The appended map doors
    // retain their initial closed state when loading those saves.
    const u32 actionCount=version<7 ? script.authoredCount : script.actions.size();
    ar.match(actionCount);
    ar.camera(eye);
    ar(sector,gun,rounds,reserve,life,hits,defeated);
    if (version==5)
    {
        // Old saves applied damage immediately. Resume idle to avoid replaying a shot.
        float cooldown=0,loading=0;
        ar(cooldown,loading);
        action=Ready;
        actionTick=pressDelay=lastButtons=0;
    }
    else
    {
        ar(action,actionTick,pressDelay,lastButtons,stamina);
        if (action<Ready || action>Dry || actionTick<0 || actionTick>1200 ||
            pressDelay<0 || pressDelay>30 || lastButtons<0 || lastButtons>7 || stamina<0 || stamina>100)
            throw std::runtime_error("Invalid weapon state");
    }
    ar(feedback,hurt,
       clock,feet,body,vertical,vx,vz,ticks,random,grounded,opened);
    if (size_t(sector)>=level.sectors.size() || size_t(gun)>=guns.size() || life<0 || life>100 ||
        rounds<0 || rounds>guns[gun].capacity || reserve<0 || reserve>100000)
        throw std::runtime_error("Invalid player state");
    capacity=guns[gun].capacity;
    for (auto& slot:owned) ar(slot);
    ar(stick.room,stick.x,stick.y,stick.z,stick.dx,stick.dy,stick.dz,stick.fuse);
    if (stick.room<-1 || stick.room>=int(level.sectors.size())) throw std::runtime_error("Invalid projectile sector");
    for (auto& g:guns)
    {
        ar(g.loaded,g.saved);
        if (g.loaded<0 || g.loaded>g.capacity || g.saved<0 || g.saved>100000) throw std::runtime_error("Invalid ammo");
    }
    for (auto& t:targets)
    {
        ar(t.sector);
        if (size_t(t.sector)>=level.sectors.size()) throw std::runtime_error("Invalid actor room");
        ar.camera(t.position);
        ar(t.health,t.scored,t.reaction,t.retreat,t.flash,t.strafe,t.sees);
        if (!write)
        {
            t.moving=false;
            t.gait=0;
            t.death=t.health<=0 ? 60.f : 0.f;
        }
    }
    for (auto& p:plates) { ar.match(p.first); ar(p.second.elapsed); }
    for (auto& s:level.sectors)
    {
        ar.match(s.id);
        ar(s.floor,s.ceiling,s.ambient,s.ground.u,s.ground.v,s.flowX,s.flowY,s.flowZ);
        if (s.ambient<0 || s.ambient>31) throw std::runtime_error("Invalid ambient");
        ar.match(s.shape.vtx.size());
        for (auto& v:s.shape.vtx) ar(v.x,v.z);
        ar.match(s.walls.size());
        for (auto& w:s.walls) ar(w.mid.u,w.mid.v,w.top.u,w.top.v,w.bottom.u,w.bottom.v);
        if (!write)
        {
            s.moved=s.scrolled=true;
            TFE_Polygon::computePolygonBounds(&s.shape);
        }
    }
    ar.match(level.animations.size());
    for (auto& a:level.animations)
    {
        ar(a.frame,a.pc,a.rate,a.remaining,a.stopped);
        if (size_t(a.frame)>=level.textures.size() || size_t(a.pc)>a.program.size() ||
            a.rate<1 || a.rate>120 || a.remaining>120 || a.remaining<0)
            throw std::runtime_error("Invalid animation state");
    }
    for (u32 i=0;i<actionCount;++i)
    {
        auto& a=script.actions[i];
        ar(a.current,a.goal,a.value,a.wait,a.enabled,a.active);
        if ((!a.stops.empty() && (size_t(a.current)>=a.stops.size() || size_t(a.goal)>=a.stops.size())) ||
            (a.stops.empty() && a.active)) throw std::runtime_error("Invalid INF stop");
    }
    if (!write) { script.inventory.clear(); impacts.clear(); }
    for (int id=0;id<256;id++)
    {
        int count=script.inventory.count(id) ? script.inventory.at(id) : 0;
        ar(count);
        if (count<0 || count>100000) throw std::runtime_error("Invalid item count");
        if (!write && count) script.inventory[id]=count;
    }
    ar.match(0x454e4421);
    if (!write)
    {
        // Pre-lamp saves never granted the starting equipment.
        if (!level.mission.empty() && !quantity(Lantern))
        {
            script.inventory[Lantern]=1;
            if (!quantity(Oil)) script.inventory[Oil]=initialOil;
        }
        burnTicks=0;
        lampBrightness=lampOn() ? 1.f : 0.f;
        hud={};
        bagOpen=false;
    }
}
}

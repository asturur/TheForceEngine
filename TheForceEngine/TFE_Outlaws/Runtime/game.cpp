#include "game.h"
#include "effects.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace TFE_Outlaws
{
namespace
{
constexpr float radians = 0.017453293f;
constexpr float epsilon = 0.0001f;
void check(bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error(message);
}

using Fields = std::map<std::string,float>;
Fields fields(const std::string& path)
{
    std::ifstream file(path);
    check(bool(file), "Missing " + path + " (rerun scripts/prepare.py)");
    Fields result;
    std::string line, key, type;
    while (std::getline(file,line))
    {
        std::istringstream row(line.substr(0,line.find('#')));
        if (!(row >> type)) continue;
        if (type == "FLOAT" || type == "INT") row >> key;
        else if (type == "ACCEL" || type == "DECEL") { row >> key; key = type; }
        else key = type;
        float n;
        if (row >> n)
        {
            check(std::isfinite(n) && std::abs(n) < 100000, "Bad parameter in " + path);
            result[key] = n;
        }
    }
    return result;
}

int named(const Level& level, const std::string& name)
{
    for (size_t i = 0; i < level.sectors.size(); ++i)
        if (!name.empty() && level.sectors[i].name == name) return int(i);
    throw std::runtime_error("Missing Gallery sector " + name);
}

float approach(float value, float goal, float amount)
{
    return value + std::max(-amount, std::min(amount, goal-value));
}

struct Point { float x,z; };
Point operator-(Point a, Point b) { return {a.x-b.x, a.z-b.z}; }
float dot(Point a, Point b) { return a.x*b.x+a.z*b.z; }
float cross(Point a, Point b) { return a.x*b.z-a.z*b.x; }

struct Segment
{
    Point a, b;
    Segment(const Sector& s, size_t i)
    {
        const auto e = s.shape.edge[i];
        const auto p = s.shape.vtx[e.i0], q = s.shape.vtx[e.i1];
        a = {p.x,p.z};
        b = {q.x,q.z};
    }
    Point nearest(Point p) const
    {
        const Point d = b-a;
        const float u = std::max(0.f,std::min(1.f,dot(p-a,d)/dot(d,d)));
        return {a.x+u*d.x,a.z+u*d.z};
    }
    // Gallery boundaries run clockwise. Only the outgoing side counts.
    float exit(Point origin, Point direction) const
    {
        const Point edge = b-a;
        const float denom = cross(edge,direction);
        if (denom <= 0) return -1;
        const float u = cross(origin-a,direction)/denom;
        return u < -epsilon || u > 1+epsilon ? -1 : cross(edge,a-origin)/denom;
    }
};
}

Game::Game(Level& map, const std::string& dir) : level(map)
{
    const auto motion = fields(dir+"/AIR.PHY"), james = fields(dir+"/CIDJAMES.ITM");
    loadMovementSound(dir+"/CASHOPEN.WAV");
    loadMovementSound(dir+"/LIGHT.WAV");
    // Acquiring IOIL grants the item's default quantity before James's
    // starting allowance is added.
    const auto oil=fields(dir+"/IOIL.ITM");
    oilCapacity=int(oil.at("MAX_COUNT"));
    check(oilCapacity>0 && oilCapacity<=100000,"Invalid oil capacity");
    initialOil=std::max(0,std::min(oilCapacity,int(oil.at("COUNT")+james.at("START_COUNT_5"))));
    const auto player = fields(dir+"/PLAYER.ITM");
    restEnergy=james.at("E_REST");
    moveEnergy=james.at("E_MOVE");
    jumpEnergy=james.at("E_JUMP");
    stanceSpeed=motion.at("STEP_SPEED:");
    height = player.at("HEIGHT");
    head = james.at("HEAD_HEIGHT")+.01f; // 5.49 eye height at the Hideout start
    radius = james.at("RADIUS");
    divisor = james.at("CROUCH_DIV");
    speed = motion.at("MAX_VEL:");
    jumpSpeed = motion.at("JUMP_VEL:");
    stepHeight = motion.at("STEP_HEIGHT:");
    airControl = motion.at("OFF_GROUND_ABILITY:");
    accel = motion.at("ACCEL");
    brake = motion.at("DECEL");
    turnRate = motion.at("BODY_YAW_RATE:");
    pitchRate = motion.at("PITCH_RATE:");
    const auto tnt=fields(dir+"/PDYNAM.ITM");
    blastRange=tnt.at("RADIUS");
    wallRange=tnt.at("WALL_RADIUS");
    blastDamage=tnt.at("DAMAGE");
    fuse=tnt.at("LIFE")*.001f;
    throwPitch=tnt.at("THROW_PITCH");
    throwSpeed=tnt.at("RATE")/20;
    const char* configs[]={"IPISTOL","IRIFLE","ISGUN","IDBSGUN","ISAWGUN","IDYNAM","IKNIFE","IGATGUN","IFIST"};
    const char* sprites[]={"IJPISTOL.NWX","IJRIFLE.NWX","IJSHTGUN.NWX","IJDBSGUN.NWX","IJSAWGUN.NWX",
                           "IJDYNAM.NWX","IJKNIFE.NWX","IGATGUN.NWX","IJFIST.NWX"};
    const int totals[]={int(player.at("ST_BULL")),int(player.at("ST_CART")),10,6,6,1,1,100,1};
    const float delays[]={.4f,.55f,.78f,.29f,.29f,1.f,.5f,.05f,.45f};
    for (int i=0;i<WeaponCount;++i)
    {
        auto cfg = fields(dir+"/"+configs[i]+".ITM");
        auto& g = guns[i];
        g.capacity = i==Fists ? 1 : int(cfg.at("SHOT_CAPACITY"));
        g.ammo = totals[i];
        g.range = cfg.at("RANGE_1");
        g.damage = cfg.at("DAMAGE_1");
        g.pellets = int(cfg.at("SHOT_MULTIPLES"));
        g.spread = cfg.at("SPREAD_1");
        g.altRange=cfg.at("RANGE_2");
        g.altDamage=cfg.at("DAMAGE_2");
        g.altSpread=cfg.at("SPREAD_2");
        g.altVariance=cfg.count("VARIANCE_2") ? cfg.at("VARIANCE_2") : 0;
        g.delay = delays[i];
        check(g.capacity > 0 && g.capacity <= 100 && g.ammo >= g.capacity &&
              g.pellets >= 1 && g.pellets <= 16 && (i==Dynamite || g.damage > 0) && g.range > 0, "Invalid weapon");
        g.poses=weaponPoses(dir,sprites[i],{int(cfg.at("REST_CHOR")),int(cfg.at("FIRE_CHOR_1")),
            int(cfg.at("FIRE_CHOR_2")),cfg.count("RELOAD_CHOR") ? int(cfg.at("RELOAD_CHOR")) : 0});
        if (i==Pistol || i==LongRifle)
            for (int j=Primary;j<=Load;j++)
            {
                const auto& markers=g.poses.timing[j].events;
                check(!markers.empty() && markers.back()<int(g.poses.tracks[j].size()),
                      "Invalid firearm timing track");
            }
    }
    check(radius >= .5f && radius <= 3 && height > head && divisor >= 1 && speed > 0 &&
          accel>brake && brake>0 && stanceSpeed>0 && 1.5f*speed*tick < radius,
          "Unsupported Gallery player settings");
    for (const Sector& s : map.sectors) initial.push_back({s.floor,s.ceiling,s.ambient});
    sector = map.start;
    eye = map.spawn;
    directory=dir;
    pending.resize(map.sectors.size());
    seen.resize(map.sectors.size());
    std::map<std::string,Sprite> poses;
    for (const auto& obj : map.objects)
    {
        check(!obj.name.empty() && obj.name.size() <= 16 &&
              obj.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos,
              "Invalid actor name");
        int room = -1;
        for (size_t j = 0; j < map.sectors.size(); ++j)
            if (map.sectors[j].id == obj.sectorId) room = int(j);
        check(room >= 0, "Invalid actor sector");
        const bool gallery=map.mission.empty();
        const auto& d=obj.definition;
        const auto item=gallery ? fields(dir+"/"+obj.name+".ITM") : Fields{};
        const float hp=obj.dormant ? 0.f : gallery ? (item.count("HEALTH") ? item.at("HEALTH") : 2.f) : std::max(1.f,d.health);
        targets.emplace_back();
        auto& target=targets.back();
        target.definition=d;
        target.homeSector=target.sector=room;
        target.dropIndex=obj.dropIndex;
        target.aggression=d.aggression;
        for (auto* sound:{&target.definition.shot,&target.definition.hurt,&target.definition.death})
        {
            if (sound->empty() || *sound=="-") { sound->clear(); continue; }
            *sound=dir+"/story/"+*sound;
            loadMovementSound(*sound);
        }
        target.position=target.home=obj.position;
        target.health=hp;
        target.scenery=obj.name=="HORSEND" || d.kind=="SCENERY" || d.kind=="PICKUP";
        const auto file=gallery ? obj.name+".NWX" : d.anim;
        const auto folder=gallery ? dir : dir+"/story/"+map.mission;
        if (file.find(".3DO")!=std::string::npos)
        {
            health.push_back(hp);
            continue;
        }
        const bool combatant=gallery ? obj.name.compare(0,3,"BGY")==0 :
            d.kind=="GUNMAN" || d.kind=="BOSS";
        // A horse's front view is too narrow to show its head past the
        // fence at Hideout. Select its authored view like an actor, but
        // keep scenery out of combat and perception.
        const bool horse=d.kind=="SCENERY" && (file=="HOR1.NWX" || file=="HOR2.NWX" || file=="HOR3.NWX");
        if (horse || (combatant && file!="MAX.NWX" && file!="POODLE.NWX" && file!="SQUIRREL.NWX"))
        {
            if (!actorBanks.count(file)) actorBanks.emplace(file,actorPoses(folder,file));
            target.bank=&actorBanks.at(file);
            if (item.count("AGGRESSIVENESS")) target.aggression=item.at("AGGRESSIVENESS");
        }
        else
        {
            if (!poses.count(file)) poses[file]=sprite(folder,file);
            target.art=poses.at(file);
            if (combatant) target.scenery=true;
        }
        health.push_back(hp);
        if (obj.name == "HORSEND") horseRadius = item.at("RADIUS");
    }
    if (level.mission.empty()) readScript(dir+"/GALLERY.INF");
    reset(map.spawn);
}

// Only the line triggers and mover classes used by the CD 2 shooting range.
void Game::readScript(const std::string& path)
{
    std::ifstream in(path);
    check(bool(in), "Missing Gallery script");
    gate = named(level,"CRITTERS");
    flicker = named(level,"FLICKER");
    slave = -1;
    std::string line, command, type, token, name;
    int room = -1;
    Plate* plate = nullptr;
    Motion* motion = nullptr;
    while (std::getline(in,line))
    {
        std::istringstream row(line);
        if (!(row >> command)) continue;
        if (command == "ITEM:")
        {
            check(bool(row >> type >> token >> name), "Bad Gallery item");
            room = named(level,name);
            plate = nullptr;
            motion = nullptr;
            if (type == "LINE")
            {
                char hash;
                u32 id;
                check(bool(row >> token >> hash >> std::hex >> id) && hash == '#', "Bad line ID");
                const auto& walls = level.sectors[room].walls;
                check(std::any_of(walls.begin(),walls.end(),[&](const Wall& w){ return w.id == id; }),
                      "Trigger wall does not belong to sector");
                plate = &plates[id];
            }
        }
        else if (command == "CLASS:" && row >> type && type == "ELEVATOR")
        {
            check(room >= 0, "Missing elevator sector");
            motion = &motions[room];
            motion->sector = room;
            row >> motion->kind;
        }
        else if (command == "CLIENT:" && plate && row >> name) plate->clients.push_back(named(level,name));
        else if (motion && command == "SPEED:") row >> motion->speed;
        else if (motion && command == "STOP:")
        {
            float value;
            check(bool(row >> value) && std::abs(value) < 1000, "Bad Gallery stop");
            motion->stops.push_back(value);
        }
        else if (motion && command == "MESSAGE:" && row >> token >> name && name == "CRITTERS")
            motion->advancesGate = true;
        else if (motion && command == "SLAVE:" && row >> name) slave = named(level,name);
    }
    check(plates.size() == 12 && motions.size() == 38 && slave >= 0, "Incomplete Gallery script");
    for (const auto& p : plates)
    {
        check(p.second.clients.size() == 3, "Incomplete plate");
        for (int id : p.second.clients) check(motions.count(id), "Missing plate action");
    }
    for (const auto& m : motions)
        check(m.second.stops.size() >= 2 && std::isfinite(m.second.speed), "Incomplete mover");
}

void Game::reset(const Camera& start)
{
    if (!level.mission.empty())
    {
        script=Mission{};
        script.read(level,directory+"/story/");
        // James starts with portable light and the oil listed in CIDJAMES.
        script.inventory[Lantern]=1;
        script.inventory[Oil]=initialOil;
    }
    eye = start;
    sector = -1;
    for (size_t i = 0; i < initial.size(); ++i)
    {
        auto& s = level.sectors[i];
        s.floor = initial[i].floor;
        s.ceiling = initial[i].ceiling;
        s.ambient = initial[i].ambient;
        if (TFE_Polygon::pointInsidePolygon(&s.shape,{eye.x,eye.z})) sector = int(i);
    }
    if (start.x == level.spawn.x && start.z == level.spawn.z) sector = level.start;
    check(sector >= 0, "Start outside map");
    for (auto& p : plates) p.second.elapsed = -1;
    for (size_t i = 0; i < targets.size(); ++i)
    {
        targets[i].health = health[i];
        auto& t = targets[i];
        t.scored = t.sees = false;
        t.position = t.home;
        t.sector=t.homeSector;
        t.moving=false;
        t.gait=t.death=0;
        t.flash = t.retreat = 0;
        t.reaction = 1.15f+.22f*(i%4);
        t.strafe = i%2 ? -1.f : 1.f;
    }
    for (auto& m : motions)
    {
        auto& s = level.sectors[m.first];
        const auto& action = m.second;
        if (action.kind == "MOVE_FLOOR") s.floor = action.stops.front();
        if (action.kind == "MOVE_CEILING") s.ceiling = action.stops.front();
    }
    feet = level.sectors[sector].groundY(eye.x,eye.z);
    body = height;
    eye.y = feet + body - head;
    vx = vz = vertical = feedback = clock = 0;
    grounded = changed = true;
    paused = finished = false;
    effects = 0;
    hits = opened = 0;
    life = 100;
    ticks = defeated = 0;
    impacts.clear();
    random = 17;
    hurt = 0;
    gun = -1;
    for (auto& g : guns) { g.loaded = g.capacity; g.saved = g.ammo-g.capacity; }
    stick={};
    owned.fill(level.mission.empty());
    owned[Fists]=true;
    if (level.mission!="RANCH") owned[Pistol]=owned[LongRifle]=true;
    select(owned[Pistol] ? Pistol : Fists);
    hud={};
    stamina=100;
    submerged=0;
    burnTicks=0;
    lampBrightness=0;
    bagOpen=false;
}

void Game::animate()
{
    clock += tick;
    if (!level.mission.empty()) return;
    auto light = [&](int id, int value) {
        auto& s = level.sectors[id];
        changed |= s.ambient != value;
        s.ambient = value;
    };
    const auto& cycle = motions.at(flicker).stops;
    const int value = int(cycle[int(clock*10)%cycle.size()]);
    light(flicker,value);
    light(slave,value);
    for (auto& pair : plates)
    {
        Plate& plate = pair.second;
        if (plate.elapsed < 0 || plate.elapsed >= 2) continue;
        plate.elapsed += tick;
        for (int id : plate.clients)
        {
            auto& s = level.sectors[id];
            const auto& m = motions.at(id);
            if (m.kind == "CHANGE_LIGHT")
            {
                const size_t index = std::min(m.stops.size()-1, size_t(1+plate.elapsed*10));
                light(id,int(m.stops[index]));
                continue;
            }
            float& plane = m.kind == "MOVE_FLOOR" ? s.floor : s.ceiling;
            if (plane != m.stops.back())
            {
                plane = approach(plane,m.stops.back(),m.speed*tick);
                if (plane == m.stops.back() && m.kind == "MOVE_CEILING")
                {
                    if (m.advancesGate) ++opened;
                    effects |= 1u<<Stop;
                }
                changed = true;
            }
        }
    }
    const auto& door = motions.at(gate);
    auto& ceiling = level.sectors[gate].ceiling;
    if (opened >= int(door.stops.size())-1 && ceiling < door.stops.back())
    {
        ceiling = approach(ceiling,door.stops.back(),door.speed*tick);
        changed = true;
    }
}

// A VADJOIN joins two sectors at the water surface. The camera chooses
// which sector to render, while the hull can straddle the surface.
float Game::bottom(const Sector& s,float x,float z) const
{
    const auto& lower=s.verticalLink>=0 && !(s.flags&128) ? level.sectors[s.verticalLink] : s;
    return lower.groundY(x,z);
}
float Game::top(const Sector& s,float x,float z) const
{
    const auto& upper=s.verticalLink>=0 && (s.flags&128) ? level.sectors[s.verticalLink] : s;
    return upper.roofY(x,z);
}
void Game::waterTransition()
{
    const auto& room=level.sectors[sector];
    if (room.verticalLink<0) return;
    if (room.flags&128 ? eye.y<room.roofY(eye.x,eye.z) : eye.y>=room.groundY(eye.x,eye.z)) return;
    script.event(*this,sector,0,8);
    sector=room.verticalLink;
    script.event(*this,sector,0,4);
}
int Game::opening(const Wall& wall,float x,float y,float z) const
{
    for (int id:{wall.next,wall.alternate}) if (id>=0)
    {
        const auto& to=level.sectors[id];
        if (y>to.groundY(x,z) && y<to.roofY(x,z)) return id;
    }
    return -1;
}
int Game::passage(const Sector& from,const Wall& wall,float size,float x,float z) const
{
    if (wall.flags&0x800) return -1;
    int best=-1;
    for (int id:{wall.next,wall.alternate}) if (id>=0)
    {
        const auto& to=level.sectors[id];
        const float ground=bottom(to,x,z);
        const float step=grounded ? stepHeight : from.verticalLink>=0 ? height : .01f;
        if (ground>feet+step || std::min(top(from,x,z),top(to,x,z))<std::max(feet,ground)+size) continue;
        if (eye.y>=to.groundY(x,z) && eye.y<to.roofY(x,z)) return id;
        if (best<0) best=id;
    }
    return best;
}

void Game::move(float dx, float dz)
{
    const Point origin{eye.x,eye.z};
    Point p{eye.x+dx,eye.z+dz};
    // The hull can overlap both ends of a short doorway. Include adjacent
    // walls reached through openings, without colliding with disconnected rooms.
    for (int pass = 0; pass < 4; ++pass)
    {
        pending[0]=sector;
        std::fill(seen.begin(),seen.end(),0);
        seen[sector] = true;
        bool pushed = false;
        int n = 1;
        for (int k = 0; k < n; ++k)
        {
            const auto& s = level.sectors[pending[k]];
            for (size_t j = 0; j < s.walls.size(); ++j)
            {
                const auto& w = s.walls[j];
                const Segment edge(s,j);
                const Point d = p-edge.nearest(p);
                const float squared = dot(d,d);
                if (squared >= radius*radius) continue;
                const int next=passage(s,w,body,p.x-d.x,p.z-d.z);
                if (next>=0)
                {
                    if (!seen[next]) { pending[n++] = next; seen[next] = true; }
                    continue;
                }
                if (squared < epsilon*epsilon) return;
                const float distance = std::sqrt(squared);
                const Point normal{d.x/distance,d.z/distance};
                p.x += (radius-distance)*normal.x;
                p.z += (radius-distance)*normal.z;
                const float inward = std::min(0.f,dot({vx,vz},normal));
                vx -= normal.x*inward;
                vz -= normal.z*inward;
                pushed = true;
            }
        }
        if (!pushed) break;
    }
    const Point delta = p-origin;
    const Sector& room = level.sectors[sector];
    for (size_t j = 0; j < room.walls.size(); ++j)
    {
        const float t = Segment(room,j).exit(origin,delta);
        if (t < 0 || t > 1) continue;
        const auto& w = room.walls[j];
        const int next=passage(room,w,body,origin.x+t*delta.x,origin.z+t*delta.z);
        if (next<0) return;
        const auto& adjacent = level.sectors[next];
        const auto reverse=adjacent.walls[w.reverse(next)].id;
        for (u32 id : {w.id,reverse})
        {
            auto trigger = plates.find(id);
            if (trigger != plates.end() && trigger->second.elapsed < 0)
            {
                trigger->second.elapsed = 0;
                effects |= (1u<<Switch) | (1u<<Lift);
            }
        }
        script.event(*this,sector,0,8);
        script.event(*this,sector,w.id,2);
        script.event(*this,next,reverse,1);
        sector = next;
        script.event(*this,sector,0,4);
        break;
    }
    eye.x = p.x;
    eye.z = p.z;
}

int Game::quantity(int id) const
{
    const auto it=script.inventory.find(id);
    return it==script.inventory.end() ? 0 : it->second;
}

void Game::useBag()
{
    if (quantity(81)>0 && life>0 && life<100)
    {
        life=std::min(100,life+25);
        --script.inventory[81];
        script.notify("DOCTOR BAG");
    }
}

void Game::toggleLamp()
{
    if (level.sectors[sector].flags&128) script.notify("UNDERWATER");
    else if (!quantity(Lantern)) script.notify("LANTERN REQUIRED");
    else if (!quantity(Oil)) script.notify("OUT OF OIL");
    else
    {
        script.inventory[Lit]=!lampOn();
        if (lampOn()) playMovementSound(directory+"/LIGHT.WAV",.7f);
        hud.selected=Lantern;
        script.notify(lampOn() ? "LANTERN ON" : "LANTERN OFF");
    }
}

void Game::browse(int direction)
{
    int first=0,last=0,previous=0,next=0;
    for (const auto& entry:script.inventory)
    {
        const int id=entry.first;
        if (entry.second<=0 || id<=0 || id>Lantern) continue;
        if (!first) first=id;
        last=id;
        if (id<hud.selected) previous=id;
        if (!next && id>hud.selected) next=id;
    }
    hud.selected=direction<0 ? (previous ? previous : last) : (next ? next : first);
}

// Presentation runs even while the player is dead. Freeze it while paused.
// The simulation can switch guns immediately so a shot always takes priority.
void Game::updateHud(float seconds)
{
    auto& h=hud;
    const bool init=h.weapon<0;
    h.badgeTime=std::max(0.f,h.badgeTime-seconds);
    if (life==0 && !h.skull) playMovementSound(directory+"/CASHOPEN.WAV",.45f);
    const float dt=init && paused ? 1.f : std::min(.1f,seconds);
    script.ageMessages(seconds);
    if (!quantity(h.selected)) browse(1);
    const float shortStep=dt/.15f;
    h.panel=approach(h.panel,hudVisible ? 1 : 0,dt/.25f);
    h.skull=approach(h.skull,life ? 0 : 1,shortStep);
    // An exact whole heart closes the stack. A fractional value also shows
    // the front card over the nearest whole number of backs.
    const int cards=life%10 ? (life+5)/10+1 : life/10;
    for (int i=0;i<10;i++) h.hearts[i]=approach(h.hearts[i],i<cards ? 1 : 0,shortStep);
    if (h.displayed!=h.selected)
    {
        h.item=approach(h.item,0,dt*2);
        if (!h.item) h.displayed=h.selected;
    }
    if (h.displayed==h.selected) h.item=approach(h.item,h.displayed ? 1 : 0,dt*2);

    if (init)
    {
        h.weapon=gun;
        h.slide=0;
        h.reserve=reserve;
    }
    if (action==Primary || action==Secondary || scoped)
    {
        if (h.weapon!=gun) { h.reserve=reserve; h.digits=1; }
        h.weapon=gun;
        h.slide=1;
    }
    if (h.weapon!=gun)
    {
        h.slide=approach(h.slide,0,dt*2);
        if (h.slide>0) return;
        h.weapon=gun;
    }
    else h.slide=approach(h.slide,1,dt*2);
    const int unit=capacity>12 ? 10 : 1;
    for (int i=0;i<12;i++)
    {
        const float target=rounds>i*unit ? 1.f : 0.f;
        h.cartridges[i]=h.slide==0 ? target : approach(h.cartridges[i],target,shortStep);
    }
    if (init || !h.slide) { h.reserve=reserve; h.digits=1; }
    // Retail waits for the last inserted round before changing the reserve cards.
    if (action==Load && (gun==Pistol || gun==LongRifle)) return;
    h.digits=approach(h.digits,h.reserve==reserve ? 1 : 0,shortStep);
    if (!h.digits) h.reserve=reserve;
}

void Game::select(int slot)
{
    if (slot < 0 || slot >= WeaponCount || !owned[slot] || gun == slot || life <= 0) return;
    if (gun>=0) { guns[gun].loaded = rounds; guns[gun].saved = reserve; }
    scoped=false;
    gun = slot;
    action=Ready;
    actionTick=pressDelay=lastButtons=0;
    capacity = guns[gun].capacity;
    rounds = guns[gun].loaded;
    reserve = guns[gun].saved;
}

// Only the revolver and rifle have been measured against their CD action
// tracks. Keep the existing durations for weapons with special mechanics.
static int fallbackTicks(int gun,int action,float delay)
{
    if (action==Game::Dry) return 48;
    if (action==Game::Load) return gun==SingleBarrel ? 72 : 36;
    return int(std::round(delay/Game::tick));
}

int Game::weaponFrame() const
{
    const auto& g=guns[gun];
    const bool scope=scoped && gun==LongRifle && action!=Load;
    const bool idle=action==Ready || action==Dry;
    const int pose=scope ? (idle ? Poses::Scope : Poses::ScopeFire) : idle ? 0 : action;
    const auto& track=g.poses.tracks[pose];
    if (idle) return track.front();
    if (gun==Pistol || gun==LongRifle)
    {
        const int frame=actionTick*g.poses.timing[action].fps/120;
        return track[std::min(int(track.size())-1,frame)];
    }
    const int start=track.size()>1 && track[0]==g.poses.tracks[0][0] ? 1 : 0;
    const int frame=start+actionTick*int(track.size()-start)/fallbackTicks(gun,action,g.delay);
    return track[std::min(int(track.size())-1,frame)];
}
void Game::cycle(int direction)
{
    for (int i=1;i<WeaponCount;i++)
    {
        int slot=(gun+WeaponCount+direction*i)%WeaponCount;
        if (owned[slot]) { select(slot); break; }
    }
}
void Game::fire(bool alternate)
{
    if (gun==Dynamite && stick.room>=0) return;
    const Effect sounds[]={Shot,Rifle,Shotgun,DoubleShot,SawShot,Throw,Jab,GatlingShot,Punch};
    const bool both=alternate && (gun==DoubleBarrel || gun==SawedOff) && rounds>=2;
    const auto effect=both ? DoubleShot : gun==Knife && alternate ? Jab : sounds[gun];
    effects |= 1u<<effect;
    if (gun!=Fists && gun!=Knife) rounds-=both ? 2 : 1;
    const auto& g = guns[gun];
    if (gun==Dynamite)
    {
        const float a=eye.yaw*radians,p=(eye.pitch+throwPitch)*radians;
        const float speed=alternate ? 0 : throwSpeed;
        stick={sector,eye.x,eye.y,eye.z,speed*std::sin(a)*std::cos(p),speed*std::sin(p),
               speed*std::cos(a)*std::cos(p),fuse};
        return;
    }
    const int pellets=g.pellets*(both ? 2 : 1);
    for (int i=0;i<pellets;++i)
    {
        const float angle = 6.283185f*i/pellets;
        const float spread = i ? (alternate ? g.altSpread : g.spread)*.5f : 0;
        float variance=0;
        if (alternate && gun==Pistol)
        {
            random=1664525u*random+1013904223u;
            variance=(float(random>>16)/32768.f-1)*g.altVariance;
        }
        pellet(eye.yaw+variance+spread*std::cos(angle),eye.pitch+spread*std::sin(angle),alternate);
    }
}

void Game::damage(Target& target,float amount)
{
    if (target.health<=0) return;
    target.health-=amount;
    playMovementSound(target.health>0 ? target.definition.hurt : target.definition.death,.58f);
    target.retreat=.28f;
    if (target.health<=0)
    {
        ++defeated;
        if (target.dropIndex>=0)
        {
            auto& item=targets.at(target.dropIndex);
            item.position=target.position;
            item.sector=target.sector;
            item.position.y=level.sectors[item.sector].groundY(item.position.x,item.position.z);
            item.health=1;
        }
        if (target.definition.kind=="BOSS")
        {
            const auto& anim=target.definition.anim;
            script.notify(anim.substr(0,anim.find('.'))+" DOWN");
            if (anim!="TIMBLOOD.NWX" && anim!="MARY.NWX" && anim!="BILLMORG.NWX") finished=true;
        }
    }
    feedback=.17f;
    if (!target.scored) ++hits;
    target.scored=true;
}

void Game::updateStick()
{
    auto& p=stick;
    if (p.room<0) return;
    const auto& s=level.sectors[p.room];
    Point start{p.x,p.z}, step{p.dx*tick,p.dz*tick};
    float nearest=1;
    int wall=-1;
    for (size_t j=0;j<s.walls.size();j++)
    {
        const float t=Segment(s,j).exit(start,step);
        if (t>=0 && t<nearest) { nearest=t; wall=j; }
    }
    if (wall>=0)
    {
        const auto& w=s.walls[wall];
        const int next=opening(w,p.x+nearest*step.x,p.y,p.z+nearest*step.z);
        if (next>=0 && !(w.flags&0x800)) p.room=next;
        else
        {
            const Segment line(s,wall);
            Point tangent=line.b-line.a;
            const float k=dot(tangent,{p.dx,p.dz})/std::max(.00001f,dot(tangent,tangent));
            p.dx=(2*k*tangent.x-p.dx)*.4f;
            p.dz=(2*k*tangent.z-p.dz)*.4f;
            step={0,0};
        }
    }
    p.x+=step.x; p.z+=step.z;
    auto& dest=level.sectors[p.room];
    p.dy+=dest.gravity*tick;
    p.y+=p.dy*tick;
    float floor=dest.groundY(p.x,p.z)+.4f,ceil=dest.roofY(p.x,p.z)-.4f;
    if (p.y<floor || p.y>ceil)
    {
        p.y=std::max(floor,std::min(p.y,ceil));
        p.dy*=-.35f; p.dx*=.7f; p.dz*=.7f;
    }
    p.fuse-=tick;
    if (p.fuse>0) return;
    effects|=1u<<Blast;
    auto power=[&](Camera pos){
        float dist=std::hypot(std::hypot(pos.x-p.x,pos.z-p.z),pos.y-p.y);
        return blastDamage*std::max(0.f,1-dist/blastRange);
    };
    for (auto& t:targets)
        if (!t.scenery && t.health>0 && power(t.position)>0) damage(t,power(t.position));
    life=std::max(0,life-int(power(eye)*10));
    for (size_t j=0;j<dest.walls.size();j++)
    {
        Point d=Segment(dest,j).nearest({p.x,p.z})-Point{p.x,p.z};
        if (dot(d,d)>wallRange*wallRange) continue;
        const auto& w=dest.walls[j];
        script.event(*this,p.room,w.id,64|4096);
        if (w.next>=0) script.event(*this,w.next,0,64|4096);
    }
    p.room=-1;
}
// Match the indexed middle panel in Gpu3D. A portal can be passable
// for the camera ray while a picket, door or shutter covers this texel.
static bool covered(const Level& map,const Sector& from,const Wall& wall,int next,float x,float y,float z)
{
    if (map.mission.empty() || !(wall.flags&1) || wall.mid.texture<0) return false;
    int id=wall.mid.texture;
    if (id>=int(map.textures.size())) id=map.animations.at(id-map.textures.size()).frame;
    const auto& image=map.textures.at(id);
    const auto a=Segment(from,&wall-from.walls.data()).a;
    const float u=(std::hypot(x-a.x,z-a.z)+wall.mid.u)*8;
    const float v=(y-std::max(from.floor,map.sectors[next].floor)+wall.mid.v)*8;
    auto wrap=[](float f,int n){ return (int(std::floor(f))%n+n)%n; };
    const int column=wrap(wall.flags&4 ? -u : u,image.width);
    const int row=image.height-1-wrap(v,image.height);
    return image.pixels[row*image.width+column]!=0;
}

void Game::pellet(float yaw, float pitch,bool alternate)
{
    const float a = yaw*radians, slope = std::tan(pitch*radians);
    const auto& g = guns[gun];
    const Point origin{eye.x,eye.z}, direction{std::sin(a),std::cos(a)};
    float near = 0, far = (alternate ? g.altRange : g.range)*std::cos(pitch*radians);
    int room = sector;
    for (size_t hop = 0; hop < level.sectors.size(); ++hop)
    {
        const Sector& s = level.sectors[room];
        const Wall* exit = nullptr;
        float limit = far;
        for (size_t i = 0; i < s.walls.size(); ++i)
        {
            const float distance = Segment(s,i).exit(origin,direction);
            if (distance >= near && distance < limit)
            {
                limit = distance;
                exit = &s.walls[i];
            }
        }
        Target* struck = nullptr;
        float closest = limit;
        for (auto& target : targets)
        {
            if (target.scenery || target.health <= 0 || target.sector != room) continue;
            const auto& pos = target.position;
            const Point offset{pos.x-eye.x,pos.z-eye.z};
            const float distance = dot(direction,offset);
            if (distance < near || distance >= closest) continue;
            const auto& art = target.pose(eye);
            const int x = int(std::floor(-cross(direction,offset)*16))-art.pivotX;
            const int y = int(std::floor((pos.y-eye.y-slope*distance)*16))-art.pivotY;
            if (x < 0 || x >= art.width || y < 0 || y >= art.height || !art.pixels[y*art.width+x]) continue;
            closest = distance;
            struck = &target;
        }
        if (struck)
        {
            damage(*struck,alternate ? g.altDamage : g.damage);
            return;
        }
        if (!exit) return;
        const float y=eye.y+slope*limit;
        const float x=eye.x+direction.x*limit,z=eye.z+direction.z*limit;
        // The ray may have already left this room through a floor or roof.
        if (y<=s.groundY(x,z) || y>=s.roofY(x,z)) return;
        const int next=opening(*exit,x,y,z);
        script.event(*this,room,exit->id,256);
        // Closed switches still receive a shot on their far side.
        const int other=next>=0 ? next : exit->next;
        if (other>=0)
            script.event(*this,other,level.sectors[other].walls[exit->reverse(other)].id,512);
        if (next<0 || covered(level,s,*exit,next,x,y,z))
        {
            if (gun!=Knife && gun!=Fists)
            {
                const int wall=int(exit-s.walls.data());
                const Point start=Segment(s,wall).a;
                if (impacts.size()==maxImpacts) impacts.erase(impacts.begin());
                impacts.push_back({room,wall,std::hypot(x-start.x,z-start.z),y,ticks});
            }
            return;
        }
        near=limit+epsilon;
        room=next;
    }
}

void Game::use()
{
    // A doorway can include a narrow threshold sector before the leaf.
    // Notify the far side even for a closed door, but never reach through it.
    const Point origin{eye.x,eye.z};
    const Point ray{std::sin(eye.yaw*radians),std::cos(eye.yaw*radians)};
    const float y=feet+.75f*body;
    int room=sector;
    float start=0;
    std::fill(seen.begin(),seen.end(),0);
    seen[room]=true;
    script.event(*this,room,0,16|16384);
    for (size_t hop=0;hop<level.sectors.size();++hop)
    {
        const auto& from=level.sectors[room];
        const Wall* hit=nullptr;
        float limit=5;
        for (size_t j=0;j<from.walls.size();++j)
        {
            const float t=Segment(from,j).exit(origin,ray);
            if (t>=start && t<=limit) { limit=t; hit=&from.walls[j]; }
        }
        if (!hit) break;
        script.event(*this,room,hit->id,16);
        if (hit->next<0) break;
        const float x=eye.x+limit*ray.x,z=eye.z+limit*ray.z;
        const int open=opening(*hit,x,y,z);
        const int next=open<0 ? hit->next : open;
        const auto& to=level.sectors[next];
        script.event(*this,next,to.walls[hit->reverse(next)].id,32);
        if (!seen[next]) script.event(*this,next,0,32|16384);
        seen[next]=true;
        if (open<0) break;
        room=next;
        start=limit+.00001f;
    }
}

void Game::step(const Input& input)
{
    if (paused || finished || life<=0) return;
    hurt = std::max(0.f,hurt-tick);
    ++ticks;
    updateStick();
    think();
    if (life<=0) return;
    if (!level.mission.empty()) script.step(*this,input.use);
    if (input.use && level.mission.empty())
    {
        for (const Target& t : targets)
        {
            if (t.scenery && sector == t.sector &&
                std::hypot(t.position.x-eye.x,t.position.z-eye.z) <= horseRadius+radius)
            {
                finished = true;
                return;
            }
        }
    }
    animate();
    eye.yaw = std::fmod(eye.yaw+input.turn*turnRate*tick,360.f);
    eye.pitch = std::max(-85.f,std::min(85.f,eye.pitch+input.look*pitchRate*tick));
    const auto& room = level.sectors[sector];
    const bool wet=room.verticalLink>=0 && ((room.flags&128) || feet<=room.groundY(eye.x,eye.z)+.01f);
    // When crouched the configured height is the eye level. Allow headroom above it.
    const float wanted = wet ? height*.45f : input.crouch ? height/divisor+head : height;
    float ceiling = top(room,eye.x,eye.z);
    for (size_t i = 0; i < room.walls.size(); ++i)
    {
        const auto& w = room.walls[i];
        if (w.next < 0 || (w.flags & 0x800)) continue;
        const Point p{eye.x,eye.z};
        const Point delta = p-Segment(room,i).nearest(p);
        if (dot(delta,delta) < radius*radius-.001f)
        {
            const int next=passage(room,w,body,p.x,p.z);
            if (next>=0) ceiling=std::min(ceiling,top(level.sectors[next],p.x,p.z));
        }
    }
    body = approach(body,std::min(ceiling-feet,wanted),tick*stanceSpeed);
    if (!wet && input.jump && grounded && !input.crouch)
    {
        effects |= 1u<<Jump;
        stamina=std::max(0.f,stamina+jumpEnergy);
        vertical = jumpSpeed;
        grounded = false;
    }
    const float a = eye.yaw*radians;
    const bool running=input.run && !wet && !input.crouch;
    const float effort=std::hypot(input.forward,input.right);
    // AIR.PHY gives the walking limit. Only the extra running speed fades with energy.
    const float pace=speed*(wet ? .4f : input.crouch ? .5f : running ? 1+stamina*.005f : 1);
    const float scale = pace/std::max(1.f,effort);
    const float goalX = scale*(std::sin(a)*input.forward+std::cos(a)*input.right);
    const float goalZ = scale*(std::cos(a)*input.forward-std::sin(a)*input.right);
    // Drag also acts under power. Preserve the old water acceleration.
    const float drive=wet ? accel : accel*(running ? 1.5f : 1.f)-brake;
    const float force = (effort>0 ? drive : brake)*(grounded || wet ? 1 : airControl);
    const float d = std::hypot(goalX-vx,goalZ-vz);
    const float fraction = d > 0 ? std::min(force*tick/d,1.f) : 0;
    vx += (goalX-vx)*fraction;
    vz += (goalZ-vz)*fraction;
    const bool current=grounded || !(room.flags&64);
    move((vx+(current ? room.flowX : 0))*tick,(vz+(current ? room.flowZ : 0))*tick);

    const auto& dest = level.sectors[sector];
    if (wet && dest.verticalLink>=0)
    {
        const float surface=dest.flags&128 ? dest.roofY(eye.x,eye.z) : dest.groundY(eye.x,eye.z);
        const float rise=std::max(-8.f,std::min(8.f,5*(surface+.65f-eye.y)));
        vertical=approach(vertical,input.crouch ? -9.f : input.jump ? 12.f : rise,70*tick);
    }
    else vertical+=dest.gravity*tick;
    feet += (vertical+(current ? room.flowY : 0))*tick;
    const float roof=std::min(ceiling,top(dest,eye.x,eye.z));
    const float ground=bottom(dest,eye.x,eye.z);
    if (feet+body>roof) { feet=roof-body; vertical=0; }
    grounded = feet <= ground+(grounded && vertical<=0 ? .4f : epsilon);
    if (grounded)
    {
        if (vertical < -9) effects |= 1u<<Land;
        feet = ground;
        vertical = 0;
    }
    eye.y = feet+body-head;
    waterTransition();
    const float motion=std::min(1.f,std::hypot(vx,vz)/speed);
    const float rate=restEnergy+moveEnergy*std::min(effort,1.f)*(running ? 1.5f : 1.f);
    stamina=std::max(0.f,std::min(100.f,stamina+rate*tick));
    submerged=(level.sectors[sector].flags&128) ? std::min(30.f,submerged+tick) : 0;
    hud.bob=std::fmod(hud.bob+motion*tick*13.f,6.2831853f);
    hud.sway=approach(hud.sway,grounded ? motion : 0.f,tick*5);
    if (submerged>0 && lampOn()) script.inventory[Lit]=0;
    lampBrightness=approach(lampBrightness,lampOn() ? 1.f : 0.f,tick);
    if (lampOn() && ++burnTicks>=120)
    {
        burnTicks=0;
        if (--script.inventory[Oil]==0)
        {
            script.inventory[Lit]=0;
            script.notify("OUT OF OIL");
        }
    }
    if (ticks%120==0 && !level.mission.empty())
    {
        const u32 hazard=((dest.flags>>18)&7) | (grounded ? (dest.flags>>21)&7 : 0);
        if (hazard)
        {
            life=std::max(0,life-(hazard&4 ? 20 : hazard&2 ? 10 : 5));
            hurt=.27f;
        }
    }
    feedback = std::max(0.f,feedback-tick);
    updateWeapon(input);
}

void Game::updateWeapon(const Input& input)
{
    const auto& g=guns[gun];
    const bool timed=gun==Pistol || gun==LongRifle;
    const int buttons=(input.fire ? 1 : 0)|(input.alternate ? 2 : 0)|(input.reload ? 4 : 0);
    const int pressed=buttons & ~lastButtons;
    const int previous=lastButtons;
    lastButtons=buttons;
    if (pressDelay) --pressDelay;
    if (gun==Dynamite && !rounds && reserve) { ++rounds; --reserve; }

    auto insert=[&]() {
        effects |= 1u<<(gun==Pistol ? Reload : gun==LongRifle ? Cartridge : Shell);
        const int count=gun==Gatling ? std::min(capacity-rounds,reserve) : 1;
        rounds+=count;
        reserve-=count;
    };
    if (action!=Ready)
    {
        ++actionTick;
        if (timed && action!=Dry)
        {
            // Use the animation clock for the muzzle, hitscan and sounds.
            // A released tap still completes its first marked event.
            const auto& timing=g.poses.timing[action];
            const int frame=actionTick*timing.fps/120;
            if (frame!=(actionTick-1)*timing.fps/120 &&
                std::binary_search(timing.events.begin(),timing.events.end(),frame))
            {
                if (action==Load)
                {
                    if (rounds<capacity && reserve) insert();
                    if (!input.reload || rounds==capacity || !reserve) action=Ready;
                }
                else if (rounds) fire(action==Secondary);
            }
            if (action!=Ready && frame>=int(g.poses.tracks[action].size()))
            {
                // On an exact boundary the previous tick's trigger finishes
                // the cycle before the release is sampled.
                if (action!=Load && (previous&3) && !buttons && rounds)
                {
                    actionTick=0;
                    return;
                }
                action=Ready;
            }
            // A reload during the wind-up may start on the muzzle tick,
            // never cancel a shot that the held trigger has already begun.
            const bool reload=input.reload && rounds<capacity && reserve;
            if (action!=Load && (pressed || reload) && !pressDelay &&
                frame>=timing.events.front()) action=Ready;
        }
        else if (action==Load && (buttons&3) && rounds) action=Ready;
        else if (actionTick>=fallbackTicks(gun,action,g.delay))
        {
            if (action==Load && rounds<capacity && reserve)
            {
                insert();
                if (rounds<capacity && reserve) { actionTick=0; return; }
            }
            action=Ready;
        }
    }
    if (action!=Ready) return;
    actionTick=0;
    // The press guard applies to fresh inputs, never to the automatic repeat
    // of a held trigger (the revolver fan cycle is shorter than the guard).
    if (!buttons || (timed && pressDelay && (pressed || !input.alternate))) return;
    if (input.reload && rounds<capacity && reserve) action=Load;
    else if (buttons&3)
    {
        if (!rounds)
        {
            effects|=1u<<Empty;
            action=Dry;
        }
        else
        {
            if (gun==Dynamite && stick.room>=0) return;
            action=input.alternate && gun!=LongRifle ? Secondary : Primary;
            if (!timed) fire(action==Secondary);
        }
    }
    if (timed && pressed && action!=Ready) pressDelay=30;
}
}

namespace TFE_Outlaws
{
void Game::test()
{
    auto advance = [&](Input in, int ticks) {
        while (ticks-- > 0) step(in);
    };
    Input forward, idle, jump, crouch, shoot, load;
    forward.forward = 1;
    jump.jump = true;
    crouch.crouch = true;
    shoot.fire = true;
    load.reload = true;
    reset(level.spawn);
    check(sector == level.start, "Incorrect start sector");
    const float start = eye.y;
    step(jump);
    advance(idle,40);
    check(eye.y > start+2, "Jump failed");
    advance(idle,60);
    check(grounded && eye.y == start, "Landing failed");
    advance(crouch,25);
    check(std::abs(eye.y-feet-1.5f)<.01f, "Crouch eye height");
    advance(idle,25);
    check(eye.y == start, "Stand failed");
    Input run=forward;
    run.run=true;
    advance(run,60);
    check(std::abs(stamina-98)<.01f && std::hypot(vx,vz)>44,"Running speed or energy");
    reset(level.spawn);
    advance(forward,60);
    check(std::abs(std::hypot(vx,vz)-30)<.01f && stamina==100,"Walking pace or energy");
    advance(forward,300);
    check(sector == level.start && eye.z < -16 && eye.z > -22, "Canyon wall collision failed");
    reset({-461,0,-22,0,0});
    advance(forward,120);
    check(eye.z > -10 && sector == 70, "Doorway traversal failed");
    // Continuous route through the entrance, maze, black corridors and center
    // shooting lane. Only movement inputs change between successive waypoints.
    reset(level.spawn);
    auto walkTo = [&](float x, float z) {
        for (int i = 0; i < 1600; ++i)
        {
            const float dx = x-eye.x, dz = z-eye.z;
            const float distance = std::hypot(dx,dz);
            if (distance < .05f) return;
            eye.yaw = std::atan2(dx,dz)/radians;
            Input walk;
            walk.forward = std::min(distance*.6f,1.f);
            step(walk);
        }
        throw std::runtime_error("Blocked walk at sector " + std::to_string(sector) +
                                 " near " + std::to_string(eye.x) + ", " + std::to_string(eye.z));
    };
    walkTo(-461,-31);
    walkTo(-461,12);
    walkTo(-492,12);
    walkTo(-492,38);
    walkTo(-464,38);
    walkTo(-464,61);
    walkTo(-451,61);
    walkTo(-451,77);
    walkTo(-474,77);
    walkTo(-476,96);
    walkTo(-476,116.5f);
    walkTo(-489.5f,116.5f);
    walkTo(-489.5f,139.5f);
    walkTo(-468,139.5f);
    walkTo(-468,264);
    eye.yaw = 0;
    check(sector == named(level,"BGY456T"), "Failed to reach center range from spawn");
    std::puts("Gallery route: spawn to center range passed");
    step(shoot);
    check(rounds==capacity && !(effects & (1u<<Shot)), "Pistol fired on the trigger tick");
    advance(idle,11);
    check(rounds==capacity,"Early shot before muzzle frame");
    step(idle);
    check(rounds == capacity-1 && feedback == 0, "Closed shutter failed");
    advance(forward,160);
    advance(idle,120);
    check(sector == named(level,"BGY5T") && eye.z <= 274.501f && eye.z >= 274.49f,
          "Grate did not stop movement at the player radius");
    check(opened == 1 && level.sectors[named(level,"BGY5D")].ceiling == 15 &&
          level.sectors[named(level,"BGY5")].ambient == 31, "Plate did not open the lane");
    step(shoot);
    advance(idle,12);
    check(feedback > 0 && hits == 1 && (effects & (1u<<Shot)), "First shot missed BGY5");
    advance(idle,55);
    step(shoot);
    advance(idle,12);
    const int center = named(level,"BGY5");
    const auto dead=std::find_if(targets.begin(),targets.end(),[&](const Target& t){
        return t.sector==center && t.health<=0;
    });
    check(hits==1 && dead!=targets.end(),"Second shot failed to clear BGY5");
    const auto& fallen=*dead;
    const auto* collapse=&fallen.pose(eye);
    advance(idle,120);
    const auto* bodyPose=&fallen.pose(eye);
    check(fallen.bank && bodyPose!=collapse && !bodyPose->pixels.empty(),"Death sequence missing");
    const int total = rounds+reserve;
    step(load);
    advance(idle,60);
    check(rounds==capacity-2 && action==Ready,"A reload tap must insert exactly one round");
    advance(load,36);
    check(rounds==capacity-1 && action==Load,"Incorrect revolver insert interval");
    step(load);
    check(rounds == capacity && rounds+reserve == total && action==Ready, "Reload accounting failed");
    check(&fallen.pose(eye)==bodyPose,"Corpse did not settle");
    paused = true;
    const Camera before = eye;
    advance(forward,60);
    check(eye.z == before.z && rounds == capacity, "Pause failed");
    reset(level.spawn);
    check(!hits && !opened && !paused && level.sectors[gate].ceiling < 0, "Reset failed");
    // Approach every named trigger from the authored side of its line.
    int count = 0;
    for (size_t i = 0; i < level.sectors.size(); ++i)
    {
        const auto& s = level.sectors[i];
        for (size_t j = 0; j < s.walls.size(); ++j)
        {
            auto plate = plates.find(s.walls[j].id);
            if (plate == plates.end()) continue;
            const Segment line(s,j);
            Point d = line.b-line.a;
            const float length = std::hypot(d.x,d.z);
            const float x = -d.z/length, z = d.x/length;
            sector = int(i);
            eye = {(line.a.x+line.b.x)*.5f-4*x,0,(line.a.z+line.b.z)*.5f-4*z,std::atan2(x,z)/radians,0};
            vx = vz = vertical = 0;
            feet = s.floor;
            advance(forward,26); // Cross the plate, then coast to a stop inside the lane.
            advance(idle,210);
            check(plate->second.elapsed > 1 && sector == s.walls[j].next,
                  "Lane trigger failed in " + s.name);
            for (int id : plate->second.clients)
            {
                const auto& m = motions.at(id);
                const Sector& client = level.sectors[id];
                const float end = m.kind == "MOVE_FLOOR" ? client.floor :
                                  m.kind == "MOVE_CEILING" ? client.ceiling : float(client.ambient);
                check(end == m.stops.back(), "Incorrect final state in " + client.name);
            }
            ++count;
        }
    }
    check(count == 12 && opened == 9 && level.sectors[gate].ceiling == 16,
          "Bonus passage did not open after the main lanes");
    reset(level.spawn);
    Input use;
    use.use = true;
    step(use);
    check(!finished, "Exit triggered from too far away");
    Input left;
    left.right = -1;
    advance(left,50);
    step(use);
    check(finished, "Horse exit failed");
    reset(level.spawn);
    std::puts("Gallery scripts: 12 plates, 36 actions and bonus gate passed");
    std::puts("Gallery gameplay: movement, doorway, plate, grate, shooting, reload and reset passed");
}
}

namespace TFE_Outlaws
{
// Trace from the player through the same horizontal portals used by shots.
// The shooter must have an unobstructed line to the player's current eye.
bool Game::sight(const Target& enemy) const
{
    const Point origin{eye.x,eye.z};
    const Point ray{enemy.position.x-eye.x,enemy.position.z-eye.z};
    const auto& pos=enemy.position;
    const auto& roomAtGun=level.sectors[enemy.sector];
    const float muzzle=pos.y+(enemy.bank && enemy.bank->melee ? .35f : 4.25f);
    if (muzzle<=roomAtGun.groundY(pos.x,pos.z) || muzzle>=roomAtGun.roofY(pos.x,pos.z)) return false;
    int room = sector;
    float start = 0;
    for (size_t hop=0; hop<level.sectors.size(); ++hop)
    {
        float limit = 1;
        const Wall* gate = nullptr;
        const auto& s = level.sectors[room];
        for (size_t j=0;j<s.walls.size();++j)
        {
            const float t = Segment(s,j).exit(origin,ray);
            if (t >= start && t < limit) { limit = t; gate = &s.walls[j]; }
        }
        if (!gate) return room==enemy.sector;
        const float y = eye.y+(muzzle-eye.y)*limit;
        const float x=eye.x+ray.x*limit,z=eye.z+ray.z*limit;
        room=opening(*gate,x,y,z);
        if (room<0 || y<=s.groundY(x,z) || y>=s.roofY(x,z) ||
            covered(level,s,*gate,room,x,y,z)) return false;
        start = limit+.00001f;
    }
    return false;
}

namespace
{
int walkRoom(const Level& map,const Target& actor,Point dest)
{
    const auto& from=map.sectors[actor.sector];
    const Point origin{actor.position.x,actor.position.z};
    const float ground=from.groundY(origin.x,origin.z);
    const auto crossing=[&](const Wall& w,Point p) {
        if (!(w.flags&0x800)) for (int id:{w.next,w.alternate}) if (id>=0)
        {
            const auto& room=map.sectors[id];
            const float floor=room.groundY(p.x,p.z);
            if (!(room.flags&128) && std::abs(floor-ground)<=2.5f &&
                std::min(room.roofY(p.x,p.z),from.roofY(p.x,p.z))>=std::max(floor,ground)+5.5f)
                return id;
        }
        return -1;
    };
    int id=actor.sector;
    if (!TFE_Polygon::pointInsidePolygon(&from.shape,{dest.x,dest.z}))
    {
        id=-1;
        for (size_t i=0;i<from.walls.size();i++)
        {
            const float t=Segment(from,i).exit(origin,dest-origin);
            if (t>=0 && t<=1) { id=crossing(from.walls[i],dest); break; }
        }
        if (id<0 || !TFE_Polygon::pointInsidePolygon(&map.sectors[id].shape,{dest.x,dest.z})) return -1;
    }
    const auto& s=map.sectors[id];
    for (size_t i=0;i<s.walls.size();++i)
    {
        const Point near=Segment(s,i).nearest(dest);
        const Point v=dest-near;
        if (dot(v,v)<1.21f && crossing(s.walls[i],near)<0) return -1;
    }
    return id;
}
}

const Sprite& Target::pose(const Camera& viewer) const
{
    if (!bank) return art;
    // NWX view 8 faces screen-left and view 24 faces screen-right.
    const float relative=position.yaw*radians-std::atan2(viewer.x-position.x,viewer.z-position.z);
    const int view=int(std::round(relative*(16.f/3.14159265f)))&31;
    const auto& shot=bank->clips[ActorBank::Shoot];
    const int marker=std::max(0,shot.event);
    ActorBank::Action action=ActorBank::Idle;
    int index=0;
    if (health<=0)
    {
        action=ActorBank::Die;
        index=int(death*bank->clips[action].fps);
    }
    else if (retreat>0)
    {
        action=ActorBank::Hurt;
        index=int((.28f-retreat)*bank->clips[action].fps);
    }
    else if (flash>0 || (sees && !moving && reaction*shot.fps<marker))
    {
        action=ActorBank::Shoot;
        index=marker+int(std::floor((flash>0 ? .21f-flash : -reaction)*shot.fps));
    }
    else if (moving)
    {
        action=ActorBank::Walk;
        index=int(gait)%int(bank->clips[action].views[view].size());
    }
    const auto& track=bank->clips[action].views[view];
    return bank->frames[track[std::max(0,std::min(index,int(track.size())-1))]];
}

void Game::think()
{
    // Refresh perception and steering at 15 Hz. Recheck cover at shot time.
    for (auto& t : targets)
    {
        if (!t.bank || t.scenery) continue;
        if (t.health<=0)
        {
            t.death=std::min(60.f,t.death+tick);
            continue;
        }
        t.flash = std::max(0.f,t.flash-tick);
        t.retreat = std::max(0.f,t.retreat-tick);
        if (ticks%8) continue;
        constexpr float dt = 8*tick;
        const float dx = eye.x-t.position.x, dz = eye.z-t.position.z;
        const float dist = std::hypot(dx,dz);
        t.moving=false;
        const bool melee=t.bank->melee;
        t.sees = dist>epsilon && dist<(melee ? 32 : 105) && sight(t);
        if (!t.sees)
        {
            t.reaction = std::max(.65f,t.reaction);
            continue;
        }
        t.position.yaw = std::atan2(dx,dz)/radians;
        const auto& walk=t.bank->clips[ActorBank::Walk];
        const auto& shot=t.bank->clips[ActorBank::Shoot];
        const bool inRange=!melee || (dist<3 && std::abs(eye.y-body-t.position.y)<2);
        const bool aiming=inRange && t.reaction*shot.fps<=std::max(0,shot.event);
        if (!level.mission.empty() && walk.views[0].size()>1 && !aiming && !t.flash && !t.retreat)
        {
            const float approach = melee ? (dist>2 ? 5 : 0) : dist<10 ? -4 : dist>28 ? 5 : 0;
            const float lateral = melee ? 0 : t.strafe*2;
            const Point dest{t.position.x+(dx*approach-dz*lateral)*dt/dist,
                             t.position.z+(dz*approach+dx*lateral)*dt/dist};
            const int next=walkRoom(level,t,dest);
            bool free=next>=0;
            if (free) for (const auto& other:targets)
            {
                if (&other==&t || other.health<=0 || other.sector!=next || other.definition.kind=="PICKUP") continue;
                const float x=other.position.x-dest.x,z=other.position.z-dest.z;
                if (x*x+z*z<9) { free=false; break; }
            }
            if (free)
            {
                const auto old = t.position;
                const int oldRoom=t.sector;
                t.sector=next;
                t.position.x=dest.x;
                t.position.z=dest.z;
                t.position.y=level.sectors[next].groundY(dest.x,dest.z);
                if (!sight(t)) { t.position=old; t.sector=oldRoom; free=false; }
                else
                {
                    const float distance=std::hypot(dest.x-old.x,dest.z-old.z);
                    t.gait+=distance*walk.fps/4.f;
                    t.moving=distance>epsilon;
                    if (t.moving) t.position.yaw=std::atan2(dest.x-old.x,dest.z-old.z)/radians;
                }
            }
            if (!free || (ticks%240)==0) t.strafe = -t.strafe;
        }
        if (t.retreat>0 || !inRange || (!melee && dist<1.5f)) continue;
        t.reaction -= dt;
        if (t.reaction>0) continue;
        t.position.yaw = std::atan2(eye.x-t.position.x,eye.z-t.position.z)/radians;
        t.flash = .21f;
        if (!playMovementSound(t.definition.shot,.56f) && !melee) effects |= 1u<<Shot;
        random = 1664525u*random+1013904223u;
        t.reaction = t.definition.delay>0 ? t.definition.delay :
            2.9f-.12f*std::min(t.aggression,8.f)+float(random%45)/50;
        const int accuracy = int(82-dist*.4f-(std::hypot(vx,vz)>8 ? 25 : 0)-(body<height ? 15 : 0));
        if (int((random>>16)%100)<accuracy)
        {
            const int hit=level.mission.empty() ? 6 : std::max(1,int(t.definition.damage*4));
            const int absorbed=std::min(quantity(Armor),hit);
            if (absorbed) script.inventory[Armor]-=absorbed;
            life=std::max(0,life-hit+absorbed);
            hurt = .27f;
            if (!life) { effects |= 1u<<Death; return; }
        }
        else effects |= 1u<<Miss;
    }
}
}

namespace TFE_Outlaws
{
void Game::combatTest()
{
    auto idle = [&](int n) { while (n-- > 0) step({}); };
    if (level.mission.empty())
    {
        reset(level.spawn);
        updateHud(0);
        check(hud.slide==0,"Weapon should enter from below");
        for (int i=0;i<5;i++) updateHud(.1f);
        check(hud.slide==1 && hud.hearts.back()==1 && hud.cartridges[5]==1 && hud.cartridges[6]==0 &&
              hud.reserve==18,"Bad starting HUD");
        life=54;
        rounds=2;
        reserve=0;
        updateHud(.075f);
        check(hud.hearts[6]>0 && hud.hearts[6]<1 && hud.cartridges[3]<1,"Cards did not slide");
        for (int i=0;i<5;i++) updateHud(.1f);
        check(hud.hearts[5]==1 && !hud.hearts[6] && !hud.cartridges[2] && !hud.reserve,
              "Incorrect health or ammo");
        life=58;
        updateHud(.1f);
        updateHud(.1f);
        check(hud.hearts[6]==1 && !hud.hearts[7],"Fractional health card");
        life=54;
        select(Gatling);
        rounds=61;
        for (int i=0;i<12;i++) updateHud(.1f);
        check(hud.weapon==Gatling && hud.slide==1 && hud.cartridges[6] && !hud.cartridges[7],
              "Gatling belt display");
        select(LongRifle);
        scoped=true;
        updateHud(.01f);
        check(weaponFrame()==guns[LongRifle].poses.tracks[Poses::Scope].front(),"Missing scope");
        for (int i=0;i<11;i++) script.notify(std::to_string(i));
        check(script.notices.size()==10 && script.notices.front().text=="1","Message queue");
        script.ageMessages(4);
        check(script.notices.empty(),"Stale HUD message");
        script.inventory={{81,1},{101,1},{Lantern,1},{Oil,5}};
        browse(1);
        check(hud.selected==81,"Missing doctor bag");
        useBag();
        check(life==79 && !quantity(81),"Medical bag count");
        browse(-1);
        check(hud.selected==Lantern,"Inventory wrap");
        toggleLamp();
        check(lampOn(),"Lamp failed to light");
        script.inventory[Oil]=2;
        for (int i=0;i<119;i++) step({});
        check(quantity(Oil)==2 && lampBrightness>.9f,"Incorrect lantern fade or early burn");
        toggleLamp();
        for (int i=0;i<120;i++) step({});
        check(quantity(Oil)==2 && lampBrightness<.01f,"Unlit lantern burned oil");
        toggleLamp();
        step({});
        check(quantity(Oil)==1,"Burn time lost after toggle");
        for (int i=0;i<120;i++) step({});
        check(!lampOn() && !quantity(Oil) && !quantity(Lit),"Empty lamp stayed lit");
        script=Mission{};
        reset({-468,0,264,0,0});
        Input trigger,load;
        trigger.fire=true;
        load.reload=true;
        auto hold=[&](Input in,int count){ while (count-- > 0) step(in); };
        hold(trigger,72);
        check(rounds==5,"Held revolver trigger repeated early");
        step(trigger);
        check(rounds==4,"Held revolver missed second shot");
        hold(trigger,47);
        idle(10);
        hold(load,4);
        check(rounds==3 && action==Load,"Reload cancelled the pending muzzle event");
        idle(12);
        check(rounds==4 && reserve==17,"Reload after pending shot");
        reset({-468,0,264,0,0});
        trigger.fire=false;
        trigger.alternate=true;
        hold(trigger,36);
        check(rounds==5,"Fan fired early");
        step(trigger);
        check(rounds==4,"Fan missed second shot");
        hold(trigger,96);
        check(!rounds && reserve==18,"Fan should empty exactly six chambers");
        idle(60);
        step(load);
        idle(60);
        check(rounds==1 && reserve==17,"Empty revolver tap reload");
        reset({-468,0,264,0,0});
        trigger.alternate=false;
        trigger.fire=true;
        step(trigger);
        idle(5);
        select(LongRifle);
        idle(30);
        check(guns[Pistol].loaded==6 && rounds==12,"Weapon switch leaked pending shot");
        hold(trigger,73);
        check(rounds==10,"Rifle cadence");
        idle(60);
        hold(load,24);
        check(rounds==10,"Rifle reload fired early");
        step(load);
        check(rounds==11 && reserve==3,"Rifle first insert");
        hold(load,35);
        check(rounds==11,"Rifle inserted twice too soon");
        step(load);
        check(rounds==12 && reserve==2,"Rifle second insert");
        reset({-468,0,264,0,0});
        select(DoubleBarrel);
        Input alternate;
        alternate.alternate=true;
        step(alternate);
        check(!rounds,"Both barrels must consume two shells");
        reset({-468,0,264,0,0});
        idle(700);
        check(life==100,"Incoming fire through closed shutter");
        select(1);
        Input fire;
        fire.fire = true;
        step(fire);
        idle(12);
        check(rounds==11 && !hits,"Rifle fired through cover");
        select(2);
        idle(90);
        step(fire);
        check(!rounds && !hits,"Shotgun capacity or cover");
        Input reload;
        reload.reload = true;
        idle(105);
        step(reload);
        idle(90);
        check(rounds==1 && reserve==8,"Shotgun reload");
        select(1);
        check(rounds==11,"Lost rifle state");
        Input walk;
        walk.forward=1;
        for (int i=0;i<100;++i) step(walk);
        idle(600);
        check(life<100 && life>0,"No return fire in open lane");
        idle(18000);
        check(!life,"Player death failed");
        reset(level.spawn);
        check(life==100 && gun==0 && !defeated,"Respawn failed");
        std::puts("Combat: cover, return fire, damage, death, respawn and weapon inventory passed");
        return;
    }
}
}

namespace TFE_Outlaws
{
void Game::storyTest()
{
    for (const auto& a:script.actions)
    {
        check(a.sector>=0,"Unbound sector "+a.name);
        if (!a.line) continue;
        const auto& walls=level.sectors[a.sector].walls;
        check(std::any_of(walls.begin(),walls.end(),[&](const Wall& w){return w.id==a.line;}),
              "Unbound wall "+a.name+" "+std::to_string(a.line));
    }
    if (level.mission=="HIDEOUT")
    {
        const auto horse=std::find_if(targets.begin(),targets.end(),[](const Target& t){
            return t.definition.anim=="HOR1.NWX";
        });
        check(horse!=targets.end() && horse->scenery && horse->bank,"Missing directional horse");
        const auto& idle=horse->bank->clips[ActorBank::Idle];
        check(idle.views[8].front()!=idle.views[0].front() &&
              &horse->pose(level.spawn)==&horse->bank->frames[idle.views[8].front()],
              "Wrong horse facing at Hideout spawn");
        for (const auto& entry:actorBanks)
        {
            if (entry.first.compare(0,3,"BGY")) continue;
            const auto& walk=entry.second.clips[ActorBank::Walk];
            const auto& fire=entry.second.clips[ActorBank::Shoot];
            for (const auto& track:walk.views)
                check(track.size()>=4 && track[0]!=track[2],"Missing walk cycle");
            check(fire.event>=0 && size_t(fire.event)<fire.views[0].size(),"Missing firearm event");
        }
        // Even a target in the player's sector cannot fire from above
        // its ceiling. With no crossings the portal loop alone would pass.
        Target hidden{};
        hidden.position=eye;
        hidden.sector=sector;
        hidden.position.y=level.sectors[sector].roofY(eye.x,eye.z);
        check(!sight(hidden),"Shooter beyond the ceiling");
        // Exercise both solid and transparent texels in a masked opening.
        Level masked;
        masked.mission="TEST";
        masked.sectors.resize(2);
        auto& from=masked.sectors[0];
        from.shape.vtx={{0,0},{1,0}};
        from.shape.edge={{0,1}};
        from.walls.resize(1);
        auto& gate=from.walls[0];
        gate.flags=1;
        masked.textures.push_back({2,1,{8,0},{}});
        check(covered(masked,from,gate,1,0,0,0) && !covered(masked,from,gate,1,.15f,0,0),
              "Masked wall did not distinguish cover from holes");
        // The player can light the lamp before finding any ground items.
        check(quantity(Lantern) && quantity(Oil)==60,"Missing starting lamp or oil");
        toggleLamp();
        check(lampOn(),"No starting lamp");
        toggleLamp();

        // Hideout 49 is an unnamed LVT door. From the far side the ray
        // crosses 358 -> 88 -> 348 before it touches the panel.
        const auto originalEye=eye;
        const int originalSector=sector;
        const float originalFeet=feet;
        const auto& leaf=level.sectors[49];
        const auto& edge=leaf.shape.edge.front();
        const auto& tip=leaf.shape.vtx[edge.i1];
        const auto closed=tip;
        sector=358;
        feet=-2;
        eye={634,3.49f,230,-90,0};
        for (int i=0;i<320;++i) script.step(*this,true);
        const auto& neighbor=level.sectors[348].shape;
        const auto& mirror=neighbor.vtx[neighbor.edge[leaf.walls[0].mirror].i0];
        check(tip.x<624 && std::hypot(tip.x-mirror.x,tip.z-mirror.z)<.001f,
              "Use through threshold failed to swing both door faces");
        script.step(*this,false);
        sector=348;
        eye={627,3.49f,230,0,0};
        script.step(*this,true);
        for (int i=0;i<160;++i) script.step(*this,false);
        check(std::hypot(tip.x-closed.x,tip.z-closed.z)<.001f,"Use failed to close hinged door");
        eye=originalEye;
        sector=originalSector;
        feet=originalFeet;
        // Use the actual door geometry and pickups, including the differing
        // order of pickup and "key required" message numbers in LOCAL.MSG.
        auto lockTest=[&](const std::string& name,int keyId,int denied,int from,float x,float z,float yaw) {
            const int room=script.names.at(name);
            const auto& vertices=script.movers.at(room);
            check(!vertices.empty(),"Missing moving geometry "+name);
            auto moved=[&]() {
                for (const auto& v:vertices)
                {
                    const auto p=level.sectors[v.sector].shape.vtx[v.index];
                    if (std::hypot(p.x-v.base.x,p.z-v.base.z)>.1f) return true;
                }
                return false;
            };
            auto interact=[&]() {
                sector=from;
                feet=level.sectors[from].groundY(x,z);
                eye={x,feet+body-head,z,yaw,0};
                script.notices.clear();
                script.step(*this,true);
                for (int i=0;i<190;++i) script.step(*this,false);
            };
            for (int test:{0,100,101,102})
            {
                if (test==keyId) continue;
                for (int id=100;id<=102;++id) script.inventory.erase(id);
                if (test) script.inventory[test]=1;
                interact();
                check(!moved() && !script.notices.empty() && script.notices.back().text==script.messages.at(denied),
                      "Missing or wrong key bypassed lock or gave wrong feedback "+name);
            }
            auto key=std::find_if(targets.begin(),targets.end(),[&](const Target& t){
                return t.health>0 && t.definition.use==keyId;
            });
            check(key!=targets.end(),"Missing pickup for "+name);
            sector=key->sector;
            eye=key->position;
            eye.y+=4;
            script.step(*this,false);
            check(quantity(keyId)>0 && key->health==0 && hud.selected==keyId &&
                  !script.notices.empty() && script.notices.back().text==script.messages.at(200+keyId),
                  "Key pickup, inventory card or message failed "+name);
            interact();
            check(moved() && quantity(keyId)>0 && script.notices.empty(),"Correct key failed "+name);
        };
        // A bullet crosses the open threshold and hits the closed panel.
        sector=358;
        eye={634,3.49f,230,-90,0};
        pellet(-90,0,false);
        check(impacts.size()==1 && impacts.back().sector==348 &&
              level.sectors[348].walls[impacts.back().wall].next==49,
              "Impact on threshold instead of door");
        pellet(-90,75,false);
        check(impacts.size()==1,"Wall mark above ceiling");
        for (int i=0;i<maxImpacts+1;++i) pellet(-90,0,false);
        check(impacts.size()==maxImpacts,"Unbounded impact history");
        impacts.clear();
        lockTest("BIRON",100,802,355,564,284,180);
        lockTest("MHBRASS",101,801,374,437,405,0);
        lockTest("RHSTEEL",102,800,400,465,139,0);
        eye=originalEye;
        sector=originalSector;
        feet=originalFeet;
        const int window=script.names.at("AWINTRIG");
        script.event(*this,window,0x31815,32);
        for (int i=0;i<60;i++) script.step(*this,false);
        bool reached=false;
        for (const auto& a:script.actions) if (a.name=="AWINDOW" && a.current==1) reached=true;
        check(reached,"One-shot window failed");
        for (int i=0;i<180;i++) script.step(*this,false);
        for (const auto& a:script.actions)
        {
            if (a.name=="AWINDOW") check(a.current==2,"Window did not finish its timed stop");
            if (a.name=="AWINTRIG") check(!a.enabled,"One-shot trigger still enabled");
        }
        std::puts("Hideout: iron, brass and steel key pickups, wrong-key denial, door movement and window passed");
    }
    for (auto& carrier:targets)
    {
        if (carrier.dropIndex<0) continue;
        auto& item=targets[carrier.dropIndex];
        if (item.definition.use<100 || item.definition.use>102) continue;
        check(item.health==0,"Drop present before enemy death");
        damage(carrier,carrier.health);
        check(item.health>0 && item.sector==carrier.sector,"Key drop missing");
        sector=item.sector;
        eye=item.position;
        eye.y+=4;
        script.step(*this,false);
        check(!item.health && script.inventory[item.definition.use],"Enemy key not collected");
    }
    const int originalSector=sector;
    const Camera originalEye=eye;
    for (size_t i=0;i<level.sectors.size();++i)
    {
        const auto& air=level.sectors[i];
        if (air.verticalLink<0 || (air.flags&128)) continue;
        sector=int(i);
        eye.x=air.shape.vtx[0].x;
        eye.z=air.shape.vtx[0].z;
        eye.y=air.groundY(eye.x,eye.z)-.1f;
        waterTransition();
        check(sector==air.verticalLink,"Dive failed");
        eye.y=air.groundY(eye.x,eye.z)+.1f;
        waterTransition();
        check(sector==int(i),"Resurface failed");
    }
    eye=originalEye;
    sector=originalSector;
    auto wait=[&](int ticks) { while (ticks-->0) script.step(*this,false); };
    auto action=[&](const std::string& name) -> const Mission::Action& {
        for (const auto& a:script.actions) if (a.name==name && !a.trigger) return a;
        throw std::runtime_error("Missing controller "+name);
    };
    if (level.mission=="TOWN")
    {
        const int guestbook=script.names.at("GUESTBOOK");
        const int coffin=script.names.at("COFFIN2");
        const float initial=level.sectors[coffin].floor;
        script.event(*this,guestbook,0,32);
        check(!action("COFFIN1").active,"Guestbook accepted without ink");
        script.inventory[109]=1;
        script.event(*this,guestbook,0,32);
        wait(130);
        check(action("COFFIN1").current==1 && level.sectors[coffin].floor<initial-7,
              "Guestbook failed to lower linked coffins");
        const int dig=script.names.at("DIG_ME");
        script.inventory[110]=1;
        script.event(*this,dig,0,16);
        wait(5);
        check(action("DIG_ME").current==1,"Shovel failed");
    }
    if (level.mission=="MILL")
    {
        const int gear=script.names.at("GEAR");
        script.inventory[112]=1;
        script.event(*this,gear,0x1aed8,32);
        wait(24);
        script.event(*this,gear,0x1aed8,32);
        wait(24);
        check(action("GRDUMMY").current==1 && !script.inventory[112],"Gear reused");
        script.inventory[112]=2;
        for (int i=0;i<2;++i)
        {
            script.event(*this,gear,0x1aed8,32);
            wait(24);
        }
        wait(100);
        check(action("WPGATE2").current==1 && !script.inventory[112],"Three gears failed to lift gate");
    }
    if (level.mission=="RANCH")
    {
        const int room=script.names.at("CRASH1");
        auto window=std::find_if(level.animations.begin(),level.animations.end(),[&](const Animation& a){
            return a.sector==room && a.wall==0x1f587ae3;
        });
        check(window!=level.animations.end(),"Missing Ranch window");
        const int initial=window->frame;
        script.event(*this,room,window->wall,256);
        wait(72);
        check(window->frame!=initial && window->stopped,"Shot failed to break Ranch window");
    }
    if (level.mission=="CLIFF")
    {
        const int keycode=script.names.at("KEYCODE");
        for (int i=0;i<3;i++)
        {
            script.inventory[103+2*i]=1;
            script.event(*this,keycode,0x8e65+i,32);
            wait(8);
            if (i<2) check(!action("KEYDOOR").active,"Incomplete keycode opened door");
        }
        wait(420);
        check(action("KEYDOOR").current==1,"Three keycode triggers did not open Cliff door");
    }
    if (level.mission=="TRAIN")
    {
        script.event(*this,script.names.at("LOADED03"),0,32);
        for (int i=0;i<120;i++) script.step(*this,false);
        int pair=0;
        for (const auto& a:script.actions)
            if ((a.name=="LOADED03" || a.name=="LOADED04") && !a.trigger && a.current==1) pair++;
        check(pair==2,"Train paired door trigger failed");
        const int exit=script.names.at("LAST_DOOR");
        script.event(*this,exit,0,4);
        check(!finished,"Train ended on entering LAST_DOOR");
        script.event(*this,exit,0,32);
        check(finished,"Train END_LEVEL failed");
        std::puts("Train: LAST_DOOR use delivered END_LEVEL");
    }
    else
    {
        for (auto& t:targets)
            if (t.definition.kind=="BOSS" && t.health>0)
            {
                damage(t,t.health);
                if (finished) break;
            }
        check(finished,"Missing mission target in "+level.mission);
    }
}
}

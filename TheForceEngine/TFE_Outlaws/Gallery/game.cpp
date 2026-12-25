#include "game.h"
#include "effects.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace Gallery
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
    const auto player = fields(dir+"/PLAYER.ITM"), weapon = fields(dir+"/IPISTOL.ITM");
    height = player.at("HEIGHT");
    head = james.at("HEAD_HEIGHT");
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
    ammo = int(player.at("ST_BULL"));
    capacity = int(weapon.at("SHOT_CAPACITY"));
    range = weapon.at("RANGE_1");
    damage = weapon.at("DAMAGE_1");
    check(radius >= .5f && radius <= 3 && height > head && divisor >= 1 && speed > 0 &&
          speed*tick < radius && capacity > 0 && capacity <= 20 && ammo >= capacity,
          "Unsupported Gallery player settings");
    for (const Sector& s : map.sectors) initial.push_back({s.floor,s.ceiling,s.ambient});
    for (const auto& obj : map.objects)
    {
        check(!obj.name.empty() && obj.name.size() <= 16 &&
              obj.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos,
              "Invalid actor name");
        int room = -1;
        for (size_t j = 0; j < map.sectors.size(); ++j)
            if (map.sectors[j].id == obj.sectorId) room = int(j);
        check(room >= 0, "Invalid actor sector");
        const auto item = fields(dir+"/"+obj.name+".ITM");
        const float hp = item.count("HEALTH") ? item.at("HEALTH") : damage;
        targets.push_back({room,obj.position,hp,obj.name == "HORSEND",sprite(dir,obj.name+".NWX")});
        health.push_back(hp);
        if (obj.name == "HORSEND") horseRadius = item.at("RADIUS");
    }
    for (int i = 2; i <= 7; ++i) pistol.push_back(sprite(dir,"IJPISTOL.NWX",i));
    readScript(dir+"/GALLERY.INF");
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
    check(sector >= 0, "Start outside Gallery");
    for (auto& p : plates) p.second.elapsed = -1;
    for (size_t i = 0; i < targets.size(); ++i)
    {
        targets[i].health = health[i];
        targets[i].scored = false;
    }
    for (auto& m : motions)
    {
        auto& s = level.sectors[m.first];
        const auto& action = m.second;
        if (action.kind == "MOVE_FLOOR") s.floor = action.stops.front();
        if (action.kind == "MOVE_CEILING") s.ceiling = action.stops.front();
    }
    feet = level.sectors[sector].floor;
    body = height;
    eye.y = feet + body - head;
    vx = vz = vertical = cooldown = loading = feedback = clock = 0;
    grounded = changed = true;
    paused = finished = false;
    effects = 0;
    hits = opened = 0;
    rounds = capacity;
    reserve = ammo-rounds;
}

void Game::animate()
{
    clock += tick;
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

bool Game::passable(const Sector& from, const Wall& wall, float size) const
{
    if (wall.next < 0 || (wall.flags & 0x800)) return false;
    const auto& to = level.sectors[wall.next];
    return to.floor <= feet + (grounded ? stepHeight : .01f) &&
           std::min(from.ceiling,to.ceiling) >= std::max(feet,to.floor)+size;
}

void Game::move(float dx, float dz)
{
    const Point origin{eye.x,eye.z};
    Point p{eye.x+dx,eye.z+dz};
    // The hull can overlap both ends of a short doorway. Include adjacent
    // walls reached through openings, without colliding with disconnected rooms.
    for (int pass = 0; pass < 4; ++pass)
    {
        int pending[256] = {sector};
        bool seen[256] = {};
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
                if (passable(s,w,body))
                {
                    if (!seen[w.next]) { pending[n++] = w.next; seen[w.next] = true; }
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
        if (!passable(room,w,body)) return;
        const auto& adjacent = level.sectors[w.next];
        for (u32 id : {w.id,adjacent.walls[w.mirror].id})
        {
            auto trigger = plates.find(id);
            if (trigger != plates.end() && trigger->second.elapsed < 0)
            {
                trigger->second.elapsed = 0;
                effects |= (1u<<Switch) | (1u<<Lift);
            }
        }
        sector = w.next;
        break;
    }
    eye.x = p.x;
    eye.z = p.z;
}

void Game::fire()
{
    effects |= 1u<<Shot;
    --rounds;
    cooldown = .4f;
    const float a = eye.yaw*radians, slope = std::tan(eye.pitch*radians);
    const Point origin{eye.x,eye.z}, direction{std::sin(a),std::cos(a)};
    float near = 0, far = range*std::cos(eye.pitch*radians);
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
        for (auto& target : targets)
        {
            if (target.scenery || target.health <= 0 || target.sector != room) continue;
            const auto& pos = target.position;
            const Point offset{pos.x-eye.x,pos.z-eye.z};
            const float distance = dot(direction,offset);
            if (distance < near || distance >= limit) continue;
            const auto& art = target.art;
            const int x = int(std::floor(cross(direction,offset)*16))-art.pivotX;
            const int y = int(std::floor((pos.y-eye.y-slope*distance)*16))-art.pivotY;
            if (x < 0 || x >= art.width || y < 0 || y >= art.height || !art.pixels[y*art.width+x]) continue;
            target.health -= damage;
            feedback = .17f;
            if (!target.scored) ++hits;
            target.scored = true;
            return;
        }
        if (!exit || exit->next < 0) return;
        const auto& next = level.sectors[exit->next];
        const float y = eye.y+slope*limit;
        // The range grates block the player, but bullets pass through them.
        if (y <= std::max(s.floor,next.floor) || y >= std::min(s.ceiling,next.ceiling)) return;
        near = limit+epsilon;
        room = exit->next;
    }
}

void Game::step(const Input& input)
{
    if (paused || finished) return;
    if (input.use)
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
    float wanted = input.crouch ? height/divisor : height;
    float ceiling = room.ceiling;
    for (size_t i = 0; i < room.walls.size(); ++i)
    {
        const auto& w = room.walls[i];
        if (w.next < 0 || (w.flags & 0x800)) continue;
        const Point p{eye.x,eye.z};
        const Point delta = p-Segment(room,i).nearest(p);
        if (dot(delta,delta) < radius*radius-.001f)
            ceiling = std::min(ceiling,level.sectors[w.next].ceiling);
    }
    body = approach(body,std::min(ceiling-feet,wanted),tick*30);
    if (input.jump && grounded && !input.crouch)
    {
        effects |= 1u<<Jump;
        vertical = jumpSpeed;
        grounded = false;
    }
    const float a = eye.yaw*radians;
    const float pace = speed*(input.crouch ? .24f : input.run ? 1.f : .55f);
    const float scale = pace/std::max(1.f,std::hypot(input.forward,input.right));
    const float goalX = scale*(std::sin(a)*input.forward+std::cos(a)*input.right);
    const float goalZ = scale*(std::cos(a)*input.forward-std::sin(a)*input.right);
    const float force = ((input.forward || input.right) ? accel : brake)*(grounded ? 1 : airControl);
    const float d = std::hypot(goalX-vx,goalZ-vz);
    const float fraction = d > 0 ? std::min(force*tick/d,1.f) : 0;
    vx += (goalX-vx)*fraction;
    vz += (goalZ-vz)*fraction;
    move(vx*tick,vz*tick);

    const auto& dest = level.sectors[sector];
    vertical += dest.gravity*tick;
    feet += vertical*tick;
    const float top = std::min(ceiling,dest.ceiling);
    if (feet+body > top) { feet = top-body; vertical = 0; }
    grounded = feet <= dest.floor+epsilon;
    if (grounded)
    {
        if (vertical < -9) effects |= 1u<<Land;
        feet = dest.floor;
        vertical = 0;
    }
    eye.y = feet+body-head;
    feedback = std::max(0.f,feedback-tick);
    cooldown = std::max(0.f,cooldown-tick);
    if (input.fire && rounds > 0) loading = 0;
    if (loading > 0)
    {
        loading = std::max(0.f,loading-tick);
        if (!loading)
        {
            effects |= 1u<<Reload;
            ++rounds;
            --reserve;
            if (rounds < capacity && reserve > 0) loading = .3f;
        }
    }
    if (!cooldown && !loading)
    {
        if (input.reload && rounds < capacity && reserve) loading = .3f;
        else if (input.fire && rounds > 0) fire();
        else if (input.fire) { effects |= 1u<<Empty; cooldown = .4f; }
    }
}
}

namespace Gallery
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
    check(eye.y < start-2, "Crouch failed");
    advance(idle,25);
    check(eye.y == start, "Stand failed");
    advance(forward,360);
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
    check(rounds == capacity-1 && feedback == 0, "Closed shutter failed");
    advance(forward,160);
    advance(idle,120);
    check(sector == named(level,"BGY5T") && eye.z <= 274.501f && eye.z >= 274.49f,
          "Grate did not stop movement at the player radius");
    check(opened == 1 && level.sectors[named(level,"BGY5D")].ceiling == 15 &&
          level.sectors[named(level,"BGY5")].ambient == 31, "Plate did not open the lane");
    step(shoot);
    check(feedback > 0 && hits == 1 && (effects & (1u<<Shot)), "First shot missed BGY5");
    advance(idle,55);
    step(shoot);
    const int center = named(level,"BGY5");
    check(hits == 1 && std::any_of(targets.begin(),targets.end(),[&](const Target& t) {
        return t.sector == center && t.health <= 0;
    }), "Second shot failed to clear BGY5");
    advance(idle,55);
    const int total = rounds+reserve;
    step(load);
    advance(idle,150);
    check(rounds == capacity && rounds+reserve == total && loading == 0, "Reload accounting failed");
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
            advance(forward,47);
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

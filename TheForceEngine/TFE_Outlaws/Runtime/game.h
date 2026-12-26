#pragma once
#include "mission.h"
#include <map>

class Stream;
namespace TFE_Outlaws
{
struct Input
{
    float forward = 0, right = 0, turn = 0, look = 0;
    bool run = false, crouch = false, jump = false, fire = false, alternate = false, reload = false, use = false;
};

struct Target
{
    int sector,homeSector,dropIndex=-1;
    Camera position;
    float health;
    bool scenery;
    Definition definition;
    Sprite art;
    bool scored = false;
    const ActorBank* bank=nullptr;
    float gait=0, death=0;
    bool moving=false;
    Camera home;
    float reaction = 0, retreat = 0, flash = 0, strafe = 1, aggression = 2;
    bool sees = false;
    const Sprite& pose(const Camera& viewer) const;
};

enum Weapon { Pistol, LongRifle, SingleBarrel, DoubleBarrel, SawedOff, Dynamite, Knife, Gatling, Fists, WeaponCount };
struct Game
{
    static constexpr float tick = 1.f/120;
    Level& level;
    Mission script;
    std::string directory;
    std::vector<int> pending;
    std::vector<u8> seen;
    Camera eye;
    int sector, rounds, reserve, capacity, hits;
    float cooldown, loading, feedback;
    bool scoped=false,altShot=false,hudVisible=true,bagOpen=false;
    float mapZoom=2;
    bool paused = false, changed = true, finished = false, mapVisible = false;
    unsigned effects = 0;
    std::map<std::string,ActorBank> actorBanks;
    std::vector<Target> targets;
    struct Gun
    {
        int capacity, ammo, loaded, saved, pellets;
        float range, damage, spread, delay, altRange, altDamage, altSpread, altVariance;
        Poses poses;
    };
    std::array<Gun,WeaponCount> guns;
    std::array<bool,WeaponCount> owned{};
    struct Stick
    {
        int room=-1;
        float x=0,y=0,z=0,dx=0,dy=0,dz=0,fuse=0;
    } stick;
    float blastRange,wallRange,blastDamage,fuse,throwPitch,throwSpeed;
    int weaponFrame() const;
    void cycle(int direction);
    void updateStick();
    void damage(Target& target,float amount);
    void storyTest();
    int gun = -1, life = 100, defeated = 0;
    float hurt = 0;
    void select(int slot);
    void combatTest();
    Game(Level& map, const std::string& directory);
    void reset(const Camera& start);
    void step(const Input& input);
    void test();
    void serialize(Stream& stream,bool write);

private:
    struct Motion
    {
        int sector = -1;
        std::string kind;
        float speed = 0;
        std::vector<float> stops;
        bool advancesGate = false;
    };
    struct Plate
    {
        std::vector<int> clients;
        float elapsed = -1;
    };
    struct State { float floor, ceiling; int ambient; };
    std::vector<State> initial;
    std::vector<float> health;
    std::map<u32,Plate> plates;
    std::map<int,Motion> motions;
    float clock, feet, body, vertical, vx, vz, radius, height, head, divisor;
    float speed, accel, brake, jumpSpeed, stepHeight, airControl, turnRate, pitchRate;
    float horseRadius = 0;
    unsigned ticks = 0, random = 1;
    bool sight(const Target& enemy) const;
    void think();
    void pellet(float yaw, float pitch,bool alternate);
    int opened, gate, flicker, slave;
    bool grounded;
    void readScript(const std::string& path);
    void animate();
    void move(float dx, float dz);
    int passage(const Sector& from,const Wall& wall,float size,float x,float z) const;
    int opening(const Wall& wall,float x,float y,float z) const;
    float bottom(const Sector& s,float x,float z) const;
    float top(const Sector& s,float x,float z) const;
    void waterTransition();
    void fire(bool alternate);
};
}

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
// These passive items have no USE_ID. Allocate unused inventory slots so
// their quantities travel through the existing v5 serializer.
enum Equipment { Lantern=240, Oil, Armor, Lit };
struct HudState
{
    std::array<float,10> hearts{};
    std::array<float,12> cartridges{};
    float badgeTime=0, skull=0, slide=1, digits=1, item=0, panel=1, bob=0, sway=0;
    int weapon=-1, reserve=0, selected=0, displayed=0;
};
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
    // Primary, Secondary and Load index the NWX action tracks.
    enum Action { Ready, Primary, Secondary, Load, Dry };
    int action=Ready, actionTick=0, pressDelay=0, lastButtons=0;
    float feedback;
    bool scoped=false,hudVisible=true,bagOpen=false;
    float mapZoom=2;
    HudState hud;
    float stamina=100, submerged=0, lampBrightness=0;
    int initialOil=0,oilCapacity=0,burnTicks=0;
    void updateHud(float seconds);
    void browse(int direction);
    int quantity(int id) const;
    bool lampOn() const { return quantity(Lantern) && quantity(Oil) && quantity(Lit); }
    void toggleLamp();
    void useBag();
    bool paused = false, changed = true, finished = false, mapVisible = false;
    unsigned effects = 0;
    std::map<std::string,ActorBank> actorBanks;
    std::vector<Target> targets;
    // Cosmetic only. Wall-local distance follows a moving door leaf.
    static constexpr int maxImpacts=64;
    std::vector<Impact> impacts;
    unsigned impactAge(const Impact& mark) const { return ticks-mark.created; }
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
    void use();
    void test();
    static constexpr u32 saveVersion=7;
    void serialize(Stream& stream,bool write,u32 version=saveVersion);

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
    float restEnergy,moveEnergy,jumpEnergy,stanceSpeed;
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
    void updateWeapon(const Input& input);
    void fire(bool alternate);
};
}

#pragma once
#include "gallery.h"
#include <map>

namespace Gallery
{
struct Input
{
    float forward = 0, right = 0, turn = 0, look = 0;
    bool run = false, crouch = false, jump = false, fire = false, reload = false, use = false;
};

struct Target
{
    int sector;
    Camera position;
    float health;
    bool scenery;
    Sprite art;
    bool scored = false;
    Sprite attack;
    Camera home;
    float reaction = 0, retreat = 0, flash = 0, strafe = 1, aggression = 2;
    bool sees = false;
    const Sprite& pose() const { return flash > 0 && !attack.pixels.empty() ? attack : art; }
};

struct Game
{
    static constexpr float tick = 1.f/120;
    Level& level;
    Camera eye;
    int sector, rounds, reserve, capacity, hits;
    float cooldown, loading, feedback;
    bool paused = false, changed = true, finished = false, mapVisible = false;
    unsigned effects = 0;
    std::vector<Target> targets;
    struct Gun
    {
        int capacity, ammo, loaded, saved, pellets;
        float range, damage, spread, delay;
        std::vector<Sprite> frames;
    };
    std::array<Gun,3> guns;
    int gun = -1, life = 100, defeated = 0, objective = 0;
    float hurt = 0;
    bool cleared = false;
    void select(int slot);
    void combatTest();
    Game(Level& map, const std::string& directory);
    void reset(const Camera& start);
    void step(const Input& input);
    void test();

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
    void pellet(float yaw, float pitch);
    void roster();
    int opened, gate, flicker, slave;
    bool grounded;
    void readScript(const std::string& path);
    void animate();
    void move(float dx, float dz);
    bool passable(const Sector& from, const Wall& wall, float size) const;
    void fire();
};
}

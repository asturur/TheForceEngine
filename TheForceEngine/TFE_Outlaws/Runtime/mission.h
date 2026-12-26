#pragma once
#include "gallery.h"
#include <map>
#include <set>

namespace TFE_Outlaws
{
struct Game;
struct Mission
{
    struct Stop { float value, wait; };
    struct Signal { int stop; std::string client, verb; int arg; };
    struct Action
    {
        int sector=-1, mask=0, required=0, exclude=0, goal=0, current=0;
        u32 line=0;
        std::string name, type;
        std::string sounds[3];
        std::vector<int> slaves;
        std::vector<Stop> stops;
        std::vector<Signal> signals;
        float speed=10, angle=0, cx=0, cz=0, value=0, wait=-1;
        bool enabled=true, active=false, single=false, trigger=false;
    };
    struct Vertex { int sector,index; Vec2f base; };
    std::vector<Action> actions;
    u32 authoredCount=0;
    std::map<int,std::vector<Vertex>> movers;
    std::map<std::string,int> names;
    std::map<int,int> inventory;
    std::map<int,std::string> messages;
    bool usingDoor=false;
    struct Notice { std::string text; float remaining; };
    std::vector<Notice> notices;
    std::string movie;
    void ageMessages(float seconds);
    void read(Level& level,const std::string& path);
    void event(Game& game,int sector,u32 line,int mask);
    void step(Game& game,bool use);
    void notify(const std::string& text);
    void activate(Game& game,Action& a,int target=-1,int depth=0);
    void dispatch(Game& game,const Signal& signal,int depth);
    void apply(Game& game,Action& a,float delta);
};
}

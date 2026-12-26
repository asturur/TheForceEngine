#pragma once
#include <TFE_Polygon/polygon.h>
#include <array>
#include <string>
#include <vector>

namespace TFE_Outlaws
{
struct Image
{
    int width, height;
    std::vector<u8> pixels;
    std::array<u8, 768> rgb;
};

struct Surface
{
    int texture;
    float u, v, angle;
};

struct Impact
{
    int sector,wall;
    float along,y;
    unsigned created;
};
const std::vector<const Impact*>& wallMarks(int sector);
const u8* bulletInk();

struct Wall
{
    int next, mirror;
    int alternate = -1, alternateMirror = -1;
    Surface mid, top, bottom;
    u32 flags, id;
    int light=0;
    int reverse(int dest) const { return dest==alternate ? alternateMirror : mirror; }
};

struct Slope
{
    int room=-1,wall=-1;
    float angle=0,dx=0,dz=0,origin=0;
    float at(float x,float z) const { return dx*x+dz*z+origin; }
};
struct Sector
{
    u32 id, flags;
    std::string name;
    bool moved=false,scrolled=false;
    float flowX=0,flowY=0,flowZ=0;
    float gravity;
    int verticalLink=-1;
    int ambient, palette, colormap;
    float floor, ceiling;
    Surface ground, roof;
    Slope lower, upper;
    float groundY(float x,float z) const { return floor+lower.at(x,z); }
    float roofY(float x,float z) const { return ceiling+upper.at(x,z); }
    Polygon shape;
    std::vector<Wall> walls; // Same order as shape.edge.
};

struct Camera
{
    float x, y, z, yaw, pitch;
};

struct Definition
{
    std::string kind,anim,item;
    float health=0;
    int use=0,count=0,heal=0;
    std::vector<std::pair<std::string,int>> bonus;
    std::string drop,shot,hurt,death;
    float aggression=2,delay=0,damage=2;
    int pickupMessage=0;
};
struct Placement
{
    std::string name;
    u32 sectorId;
    Camera position;
    Definition definition;
    int dropIndex=-1;
    bool dormant=false;
};

struct Sprite
{
    int width, height, pivotX, pivotY;
    std::vector<u8> pixels;
};

const Sprite* impactSmoke(const Impact& mark);
// A negative frame selects the initial pose in the first NWX sequence.
Sprite sprite(const std::string& directory, const std::string& file, int frame = -1);

struct HudFont
{
    struct Character { int x,y,advance,width,height; u32 offset; };
    int baseline,height;
    std::array<Character,256> letters;
    std::vector<u8> pixels;
};
HudFont readFont(const std::string& directory,const std::string& file);

struct Poses
{
    std::vector<Sprite> frames;
    enum { Card=4, Shadow=5, Scope=6, ScopeFire=7 };
    std::array<std::vector<int>,8> tracks;
    struct Timing
    {
        int fps=1;
        std::vector<int> events;
    };
    std::array<Timing,4> timing;
};
Poses weaponPoses(const std::string& directory,const std::string& file,const std::array<int,4>& chores);
std::vector<Sprite> spriteBank(const std::string& directory,const std::string& file,int count);

struct ActorBank
{
    enum Action { Idle, Walk, Shoot, Hurt, Die, Count };
    struct Clip
    {
        int fps=1, event=-1;
        std::array<std::vector<int>,32> views;
    };
    std::array<Clip,Count> clips;
    std::vector<Sprite> frames;
    bool melee=false;
};
ActorBank actorPoses(const std::string& directory,const std::string& file);

struct Animation
{
    enum Op { Rate,Frame,Sound,Stop,Goto };
    struct Command { Op op; int arg; std::string sound; };
    std::vector<Command> program;
    int sector,texture,frame,pc=0,rate=1,remaining=0;
    u32 wall;
    bool stopped=false;
    void advance(int target=-1);
    void update();
};
struct Level
{
    std::vector<Animation> animations;
    std::vector<Sector> sectors;
    std::vector<Image> textures, palettes, colormaps;
    std::vector<Placement> objects;
    int start = -1;
    std::string mission;
    Camera spawn;
    float parallaxU, parallaxV;
};

// Y in the Jedi renderer is positive down.
int secondPortal(int index,int wall);
bool complexOpening(int index,int wall,int next);
float planeY(int index,bool floor,float x,float z);
void planeUV(int index,bool floor,float x,float z,float& u,float& v);
std::vector<std::string> story(const std::string& directory);
Level mission(const std::string& directory, const std::string& name,int difficulty=1);
Level load(const std::string& directory);
}

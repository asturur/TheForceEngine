#pragma once
#include <TFE_Polygon/polygon.h>
#include <array>
#include <string>
#include <vector>

namespace Gallery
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

struct Wall
{
    int next, mirror;
    int alternate = -1, alternateMirror = -1;
    Surface mid, top, bottom;
    u32 flags, id;
};

struct Sector
{
    u32 id, flags;
    std::string name;
    float gravity;
    int ambient, palette, colormap;
    float floor, ceiling;
    Surface ground, roof;
    Polygon shape;
    std::vector<Wall> walls; // Same order as shape.edge.
};

struct Camera
{
    float x, y, z, yaw, pitch;
};

struct Placement
{
    std::string name;
    u32 sectorId;
    Camera position;
};

struct Sprite
{
    int width, height, pivotX, pivotY;
    std::vector<u8> pixels;
};

// A negative frame selects the initial pose in the first NWX sequence.
Sprite sprite(const std::string& directory, const std::string& file, int frame = -1);

struct Level
{
    std::vector<Sector> sectors;
    std::vector<Image> textures, palettes, colormaps;
    std::vector<Placement> objects;
    int start = -1;
    std::string mission;
    Camera spawn;
    float parallaxU, parallaxV;
};

std::vector<std::string> story(const std::string& directory);
Level mission(const std::string& directory, const std::string& name);
Level load(const std::string& directory);
}

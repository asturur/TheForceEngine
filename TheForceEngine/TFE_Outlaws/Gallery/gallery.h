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
    Surface mid, top, bottom;
    u32 flags;
};

struct Sector
{
    u32 id, flags;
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

struct Level
{
    std::vector<Sector> sectors;
    std::vector<Image> textures, palettes, colormaps;
    Camera spawn;
    float parallaxU, parallaxV;
};

Level load(const std::string& directory);
}

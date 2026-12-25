#include "renderer.h"
#include <SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace Gallery
{
namespace
{
constexpr float tau = 6.28318530718f;
constexpr float texels = 8.0f;

void quad(Batch& batch, Vertex a, Vertex b, Vertex c, Vertex d)
{
    batch.vertices.insert(batch.vertices.end(), {a,b,c, a,c,d});
}
}

Renderer::Renderer(const Level& level)
{
    for (const Sector& s : level.sectors)
    {
        auto material = [&](const Surface& surface, bool bright, bool mask = false) {
            return Material{surface.texture, s.palette, s.colormap, bright ? 0 : 31-s.ambient, mask};
        };
        auto plane = [&](const Surface& surface, float y, bool bright) {
            const Image& img = level.textures[surface.texture];
            auto& out = world[material(surface, bright)].vertices;
            if (surface.angle != 0) throw std::runtime_error("Rotated plane in Gallery");
            for (int i : s.shape.triIdx)
            {
                const Vec2f p = s.shape.triVtx.at(i);
                out.push_back({p.x, y, p.z, (p.x-surface.u)*texels/img.width,
                               (surface.v-p.z)*texels/img.height});
            }
        };
        plane(s.ground, s.floor, s.flags & (1u<<26));
        if (s.flags & 1) skyMaterial = material(s.roof, true);
        else plane(s.roof, s.ceiling, false);

        for (size_t i = 0; i < s.walls.size(); ++i)
        {
            const Wall& wall = s.walls[i];
            const Edge& edge = s.shape.edge[i];
            const auto a = s.shape.vtx[edge.i0], b = s.shape.vtx[edge.i1];
            const float length = std::hypot(b.x-a.x, b.z-a.z);
            auto strip = [&](const Surface& surface, float low, float high, bool mask = false) {
                if (high <= low) return;
                const Image& img = level.textures[surface.texture];
                const float u = surface.u*texels/img.width;
                const float end = u + length*texels/img.width;
                const float bottom = -surface.v*texels/img.height;
                const float top = bottom - (high-low)*texels/img.height;
                quad(world[material(surface, false, mask)],
                     {a.x,low,a.z,u,bottom}, {b.x,low,b.z,end,bottom},
                     {b.x,high,b.z,end,top}, {a.x,high,a.z,u,top});
            };
            if (wall.next < 0)
                strip(wall.mid, s.floor, s.ceiling);
            else
            {
                const Sector& other = level.sectors[wall.next];
                const float low = std::max(s.floor, other.floor);
                const float high = std::min(s.ceiling, other.ceiling);
                strip(wall.bottom, s.floor, std::min(low, s.ceiling));
                strip(wall.top, std::max(high, s.floor), s.ceiling);
                if (wall.flags & 1) strip(wall.mid, low, high, true);
            }
        }
    }

    // Map angular parallax to the PCX and close the poles for free look.
    const Image& clouds = level.textures[std::get<0>(skyMaterial)];
    auto skyPoint = [&](int slice, int ring) {
        const float turn = slice/32.f, elevation = (ring-6)/24.f;
        const float radius = std::cos(elevation*tau);
        return Vertex{radius*std::sin(turn*tau), std::sin(elevation*tau), radius*std::cos(turn*tau),
                      turn*level.parallaxU/clouds.width, 0.5f-elevation*level.parallaxV/clouds.height};
    };
    for (int j = 0; j < 12; ++j)
        for (int i = 0; i < 32; ++i)
            quad(sky, skyPoint(i,j), skyPoint(i+1,j), skyPoint(i+1,j+1), skyPoint(i,j+1));
    size_t vertices = 0;
    for (const auto& entry : world) vertices += entry.second.vertices.size();
    std::printf("World: %zu triangles in %zu batches\n", vertices/3, world.size());
}

void Renderer::upload(const Level& level, const Material& material, Batch& batch)
{
    const Image& img = level.textures[std::get<0>(material)];
    const auto& palette = level.palettes[std::get<1>(material)].rgb;
    const auto& map = level.colormaps[std::get<2>(material)].pixels;
    const int row = std::get<3>(material)*256;
    const bool masked = std::get<4>(material);
    std::vector<u8> rgba;
    rgba.reserve(4*img.pixels.size());
    for (u8 index : img.pixels)
    {
        const int c = 3*map[row+index];
        rgba.push_back(palette[c]);
        rgba.push_back(palette[c+1]);
        rgba.push_back(palette[c+2]);
        rgba.push_back(masked && !index ? 0 : 255);
    }
    glGenTextures(1, &batch.texture);
    glBindTexture(GL_TEXTURE_2D, batch.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.width, img.height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
}

void Renderer::initialize(const Level& level)
{
    glEnable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glAlphaFunc(GL_GREATER, 0.5f);
    glClearColor(0.18f,0.25f,0.35f,1);
    upload(level, skyMaterial, sky);
    for (auto& entry : world) upload(level, entry.first, entry.second);
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Gallery GL setup failed");
}

void Renderer::draw(const Batch& batch)
{
    glBindTexture(GL_TEXTURE_2D, batch.texture);
    glVertexPointer(3, GL_FLOAT, sizeof(Vertex), &batch.vertices.front().x);
    glTexCoordPointer(2, GL_FLOAT, sizeof(Vertex), &batch.vertices.front().u);
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(batch.vertices.size()));
}

void Renderer::render(const Camera& eye, int width, int height) const
{
    glViewport(0,0,width,height);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    constexpr float n = .25f, f = 768.f, y = 4.f/3;
    const float projection[] = {
        y*height/width,0,0,0, 0,y,0,0, 0,0,(f+n)/(n-f),-1, 0,0,2*f*n/(n-f),0
    };
    const float a = eye.yaw*tau/360, b = eye.pitch*tau/360;
    const float ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
    float view[] = {ca,-sa*sb,-sa*cb,0, 0,cb,-sb,0, -sa,-ca*sb,-ca*cb,0, 0,0,0,1};
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(projection);
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(view);
    glDisable(GL_DEPTH_TEST);
    draw(sky);
    glEnable(GL_DEPTH_TEST);
    for (int i = 0; i < 3; ++i)
        view[12+i] = -(view[i]*eye.x + view[i+4]*eye.y + view[i+8]*eye.z);
    glLoadMatrixf(view);
    for (const auto& entry : world)
    {
        const bool mask = std::get<4>(entry.first);
        if (mask) glEnable(GL_ALPHA_TEST);
        draw(entry.second);
        if (mask) glDisable(GL_ALPHA_TEST);
    }
}
}

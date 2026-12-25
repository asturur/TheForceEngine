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

void Renderer::geometry(const Level& level)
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

}

Renderer::Renderer(const Level& level)
{
    geometry(level);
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
    if (batch.vertices.empty()) return;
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

namespace Gallery
{
void Renderer::uploadSprite(const Level& level, const Sprite& art, Batch& batch)
{
    int w = 1, h = 1;
    while (w < art.width) w *= 2;
    while (h < art.height) h *= 2;
    const auto& palette = level.palettes.front().rgb;
    std::vector<u8> rgba(4*w*h,0);
    for (int y = 0; y < art.height; ++y)
        for (int x = 0; x < art.width; ++x)
        {
            const int index = art.pixels[y*art.width+x];
            if (!index) continue;
            const int pos = 4*(y*w+x);
            for (int i = 0; i < 3; ++i) rgba[pos+i] = palette[3*index+i];
            rgba[pos+3] = 255;
        }
    glGenTextures(1,&batch.texture);
    glBindTexture(GL_TEXTURE_2D,batch.texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    const float u = float(art.width)/w, v = float(art.height)/h;
    quad(batch,{0,0,0,0,0},{0,0,0,u,0},{0,0,0,u,v},{0,0,0,0,v});
}

void Renderer::play(Game& game, int width, int height)
{
    if (actors.empty())
    {
        actors.resize(game.targets.size());
        for (size_t i = 0; i < actors.size(); ++i)
            uploadSprite(game.level,game.targets[i].art,actors[i]);
        weapons.resize(game.pistol.size());
        for (size_t i = 0; i < weapons.size(); ++i)
            uploadSprite(game.level,game.pistol[i],weapons[i]);
    }
    if (game.changed)
    {
        for (auto& pair : world) pair.second.vertices.clear();
        geometry(game.level);
        for (auto& pair : world)
            if (!pair.second.texture) upload(game.level,pair.first,pair.second);
        game.changed = false;
    }
    render(game.eye,width,height);
    glEnable(GL_ALPHA_TEST);
    const float a = game.eye.yaw*tau/360;
    for (size_t i = 0; i < actors.size(); ++i)
    {
        const auto& actor = game.targets[i];
        if (actor.health <= 0) continue;
        const auto& p = actor.position;
        const auto& art = actor.art;
        const float shade = .2f+.8f*game.level.sectors[actor.sector].ambient/31;
        glColor4f(shade,shade,shade,1);
        for (auto& v : actors[i].vertices)
        {
            const float dx = (art.pivotX+(v.u ? art.width : 0))/16.f;
            v.x = p.x + std::cos(a)*dx;
            v.z = p.z - std::sin(a)*dx;
            v.y = p.y - (art.pivotY+(v.v ? art.height : 0))/16.f;
        }
        draw(actors[i]);
    }
    glColor4f(1,1,1,1);
    overlay(game);
}

void Renderer::overlay(const Game& game)
{
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    int pose = 0;
    if (game.loading > 0) pose = game.loading > .15f ? 4 : 5;
    else if (game.cooldown > .1f) pose = game.cooldown > .3f ? 1 : game.cooldown > .2f ? 2 : 3;
    const auto& art = game.pistol[pose];
    for (auto& v : weapons[pose].vertices)
    {
        v.x = (art.pivotX+(v.u ? art.width : 0))/480.f;
        v.y = -1+(145-art.pivotY-(v.v ? art.height : 0))/360.f;
    }
    draw(weapons[pose]);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    // HUD uses a 640 x 480 virtual canvas for both HDMI and desktop.
    auto rect = [](int x, int y, int w, int h) {
        const float l = x/320.f-1, r = (x+w)/320.f-1, t = 1-y/240.f, b = 1-(y+h)/240.f;
        const float v[] = {l,t, r,t, r,b, l,t, r,b, l,b};
        glVertexPointer(2,GL_FLOAT,0,v);
        glDrawArrays(GL_TRIANGLES,0,6);
    };
    if (game.mapVisible)
    {
        glColor4f(.06f,.04f,.025f,1);
        rect(96,22,448,407);
        // North is +Z. Fit the original CD 2 map on the same virtual canvas as the HUD.
        auto mapX = [](float x) { return 320.f+(x+471.f)*1.08f; };
        auto mapY = [](float z) { return 225.f-(z-107.f)*1.08f; };
        std::vector<float> lines;
        lines.reserve(12*426);
        auto line = [&](float x, float y, float ex, float ey, float width) {
            const float length = std::hypot(ex-x,ey-y);
            if (length < 0.0001f) return;
            const float dx = (ey-y)*width/length, dy = (x-ex)*width/length;
            auto point = [&](float a, float b) {
                lines.push_back(a/320.f-1);
                lines.push_back(1-b/240.f);
            };
            point(x-dx,y-dy); point(x+dx,y+dy); point(ex+dx,ey+dy);
            point(x-dx,y-dy); point(ex+dx,ey+dy); point(ex-dx,ey-dy);
        };
        auto flush = [&]() {
            glVertexPointer(2,GL_FLOAT,0,lines.data());
            glDrawArrays(GL_TRIANGLES,0,GLsizei(lines.size()/2));
            lines.clear();
        };
        glColor4f(.85f,.68f,.44f,1);
        for (const Sector& room : game.level.sectors)
            for (size_t i = 0; i < room.walls.size(); ++i)
            {
                const Wall& wall = room.walls[i];
                if (wall.next >= 0 && !(wall.flags & 0x800)) continue;
                const Edge& edge = room.shape.edge[i];
                const auto a = room.shape.vtx[edge.i0], b = room.shape.vtx[edge.i1];
                line(mapX(a.x),mapY(a.z),mapX(b.x),mapY(b.z),.56f);
            }
        flush();
        for (const Target& target : game.targets)
        {
            if (target.scenery) glColor4f(.42f,.75f,1,1);
            else if (target.scored) glColor4f(.45f,.85f,.46f,1);
            else glColor4f(1,.32f,.18f,1);
            rect(int(mapX(target.position.x))-2,int(mapY(target.position.z))-2,4,4);
        }
        const float x = mapX(game.eye.x), y = mapY(game.eye.z), a = game.eye.yaw*tau/360;
        const float dx = std::sin(a), dy = -std::cos(a);
        glColor4f(1,1,.87f,1);
        for (int side : {-1,1})
            line(x+6*dx,y+6*dy,x-3*dx+side*4*dy,y-3*dy-side*4*dx,1.f);
        flush();
    }
    glColor4f(.09f,.055f,.03f,1);
    rect(12,441,103,27);
    rect(507,448,121,20);
    for (int i = 0; i < game.capacity; ++i)
    {
        if (i < game.rounds) glColor4f(.98f,.77f,.35f,1);
        else glColor4f(.32f,.25f,.19f,1);
        rect(19+16*i,450,9,10);
        rect(21+16*i,447,5,3);
        rect(18+16*i,461,11,2);
    }
    glColor4f(.98f,.78f,.42f,1);
    for (int i = 0; i < game.reserve; ++i) rect(14+i*5,435,3,4);
    for (int i = 0; i < 12; ++i)
    {
        if (i < game.hits) glColor4f(.98f,.77f,.35f,1);
        else glColor4f(.36f,.25f,.16f,1);
        rect(512+i*9+(i/3)*2,454,6,8);
    }
    if (game.feedback > 0) glColor4f(1,.26f,.12f,1);
    else glColor4f(1,.93f,.7f,1);
    if (game.paused) { rect(311,228,6,24); rect(323,228,6,24); }
    else if (!game.mapVisible)
    {
        rect(319,232,2,5); rect(319,243,2,5);
        rect(312,239,5,2); rect(323,239,5,2);
    }
    glColor4f(1,1,1,1);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnable(GL_TEXTURE_2D);
}
}

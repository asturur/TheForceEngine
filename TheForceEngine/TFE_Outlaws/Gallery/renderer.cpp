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

// A portal narrows the angular interval through which subsequent sectors can
// be seen. Union intervals when a sector is reached by more than one opening.
void Renderer::geometry(const Level& level, const Camera& camera, int room)
{
    builtRoom = room;
    builtAt = camera;
    struct Span { float left = 10, right = -10, low = 1e6f, high = -1e6f; };
    std::vector<Span> visible(level.sectors.size());
    if (!level.mission.empty())
    {
        const float yaw = camera.yaw*tau/360;
        const float half = std::abs(camera.pitch)>25 ? tau/2 : 1.33f;
        visible[room] = {-half,half,-1e6f,1e6f};
        std::vector<int> work{room};
        while (!work.empty())
        {
            const int index = work.back();
            work.pop_back();
            const auto& s = level.sectors[index];
            const Span view = visible[index];
            for (size_t j=0;j<s.walls.size();++j)
            {
                for (int next : {s.walls[j].next,s.walls[j].alternate})
                {
                    if (next<0) continue;
                    auto& span = visible[next];
                    if (span.left<=view.left && span.right>=view.right &&
                        span.low<=view.low && span.high>=view.high) continue;
                    const auto& other = level.sectors[next];
                    if (std::min(s.ceiling,other.ceiling)<=std::max(s.floor,other.floor)) continue;
                    const auto& e = s.shape.edge[j];
                    const auto& a = s.shape.vtx[e.i0];
                    const auto& b = s.shape.vtx[e.i1];
                    const float ax=a.x-camera.x, az=a.z-camera.z;
                    const float bx=b.x-camera.x, bz=b.z-camera.z;
                    if (az*bx-ax*bz < -.001f) continue;
                    const float bottom = std::max(s.floor,other.floor)-camera.y;
                    const float top = std::min(s.ceiling,other.ceiling)-camera.y;
                    const float far = std::max(std::hypot(ax,az),std::hypot(bx,bz))+.1f;
                    const float length = std::hypot(bx-ax,bz-az);
                    const float near = std::max(.01f,std::abs(az*bx-ax*bz)/std::max(.01f,length)-.1f);
                    const float low = std::max(view.low,bottom/(bottom>0 ? far : near)-.005f);
                    const float high = std::min(view.high,top/(top<0 ? far : near)+.005f);
                    if (low>=high) continue;
                    const float left = std::remainder(std::atan2(ax,az)-yaw,tau);
                    const float width = std::atan2(std::abs(az*bx-ax*bz),ax*bx+az*bz);
                    for (float wrap : {0.f,-tau})
                    {
                        const float l = std::max(view.left,left+wrap-.002f);
                        const float r = std::min(view.right,left+wrap+width+.002f);
                        if (l>=r || (l>=span.left && r<=span.right && low>=span.low && high<=span.high)) continue;
                        span.low=std::min(low,span.low);
                        span.high=std::max(high,span.high);
                        span.left=std::min(l,span.left);
                        span.right=std::max(r,span.right);
                        work.push_back(next);
                    }
                }
            }
        }
    }
    const float yaw = camera.yaw*tau/360;
    const float forwardX = std::sin(yaw), forwardZ = std::cos(yaw);
    auto behind = [&](Vec2f p) {
        return !level.mission.empty() && std::abs(camera.pitch)<23 &&
            (p.x-camera.x)*forwardX+(p.z-camera.z)*forwardZ < -1;
    };
    for (size_t index=0; index<level.sectors.size(); ++index)
    {
        const Sector& s = level.sectors[index];
        if (!level.mission.empty() && visible[index].left>visible[index].right) continue;
        const Span span = visible[index];
        const float left = yaw+span.left, right = yaw+span.right;
        const float lx = std::sin(left), lz = std::cos(left), rx = std::sin(right), rz = std::cos(right);
        const bool narrow = !level.mission.empty() && span.right-span.left<tau*.5f;
        auto outside = [&](Vec2f p) {
            if (!narrow) return 0;
            const float dx = p.x-camera.x, dz = p.z-camera.z;
            return (dx*lz-dz*lx<-.25f ? 1 : 0) | (dx*rz-dz*rx>.25f ? 2 : 0);
        };
        auto material = [&](const Surface& surface, bool bright, bool mask = false) {
            return Material{surface.texture, s.palette, s.colormap, bright ? 0 : level.mission.empty() ? 31-s.ambient : (31-s.ambient)/8*6, mask};
        };
        auto plane = [&](const Surface& surface, float y, bool bright) {
            const Image& img = level.textures[surface.texture];
            auto& out = world[material(surface, bright)].vertices;
            const float angle = surface.angle*tau/360;
            const auto& indices = s.shape.triIdx;
            for (size_t j=0;j<indices.size();++j)
            {
                if (j%3==0)
                {
                    const auto a=s.shape.triVtx[indices[j]], b=s.shape.triVtx[indices[j+1]], c=s.shape.triVtx[indices[j+2]];
                    if ((outside(a)&outside(b)&outside(c)) || (behind(a) && behind(b) && behind(c)))
                    { j+=2; continue; }
                }
                const Vec2f p = s.shape.triVtx.at(indices[j]);
                const float u = p.x-surface.u, v = surface.v-p.z;
                out.push_back({p.x,y,p.z,(u*std::cos(angle)-v*std::sin(angle))*texels/img.width,
                               (v*std::cos(angle)+u*std::sin(angle))*texels/img.height});
            }
        };
        if (level.mission.empty() || s.floor<camera.y+.5f) plane(s.ground, s.floor, s.flags & (1u<<26));
        if (s.flags & 1) skyMaterial = material(s.roof, true);
        else if (level.mission.empty() || s.ceiling>camera.y-.5f) plane(s.roof, s.ceiling, false);

        for (size_t i = 0; i < s.walls.size(); ++i)
        {
            const Wall& wall = s.walls[i];
            const Edge& edge = s.shape.edge[i];
            const auto a = s.shape.vtx[edge.i0], b = s.shape.vtx[edge.i1];
            if ((outside(a)&outside(b)) || (behind(a) && behind(b))) continue;
            if (!level.mission.empty() && (a.z-camera.z)*(b.x-camera.x)-
                (a.x-camera.x)*(b.z-camera.z)<-.05f) continue;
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
            else if (wall.alternate >= 0)
            {
                auto lower = &level.sectors[wall.next], upper = &level.sectors[wall.alternate];
                if (lower->floor>upper->floor) std::swap(lower,upper);
                strip(wall.bottom,s.floor,std::min(lower->floor,s.ceiling));
                strip(wall.mid,std::max(s.floor,lower->ceiling),std::min(s.ceiling,upper->floor));
                strip(wall.top,std::max(s.floor,upper->ceiling),s.ceiling);
            }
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
    geometry(level,level.spawn,level.start);
    // Use the outdoor region nearest the start for the panorama, even if
    // the initial viewpoint is indoors.
    float closest = 1e30f;
    for (const Sector& s : level.sectors) if (s.flags&1)
    {
        const float d = std::hypot(s.shape.vtx[0].x-level.spawn.x,s.shape.vtx[0].z-level.spawn.z);
        if (d<closest)
        {
            closest=d;
            skyMaterial = Material{s.roof.texture,s.palette,s.colormap,0,false};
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
        int c = 3*map[row+index];
        // Some story maps pair an alternate palette with the general table.
        // Reserved magenta entries are not usable shades in that palette.
        if (palette[c]==255 && palette[c+1]==0 && palette[c+2]==255)
            c = 3*level.palettes[std::get<1>(material)].pixels[row+index];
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
        if (entry.second.vertices.empty()) continue;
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

void Renderer::release()
{
    auto drop = [](Batch& b) { if (b.texture) glDeleteTextures(1,&b.texture); };
    drop(sky);
    for (auto& pair : world) drop(pair.second);
    for (auto& b : actors) drop(b);
    for (auto& b : attacks) drop(b);
    for (auto& b : weapons) drop(b);
}

void Renderer::play(Game& game, int width, int height)
{
    if (actors.empty())
    {
        actors.resize(game.targets.size());
        attacks.resize(actors.size());
        for (size_t i = 0; i < actors.size(); ++i)
        {
            uploadSprite(game.level,game.targets[i].art,actors[i]);
            if (!game.targets[i].attack.pixels.empty())
                uploadSprite(game.level,game.targets[i].attack,attacks[i]);
        }
    }
    if (equipped != game.gun)
    {
        for (auto& b : weapons) glDeleteTextures(1,&b.texture);
        weapons.clear();
        equipped = game.gun;
        weapons.resize(game.guns[game.gun].frames.size());
        for (size_t i = 0; i < weapons.size(); ++i)
            uploadSprite(game.level,game.guns[game.gun].frames[i],weapons[i]);
    }
    const bool moved = game.sector!=builtRoom || std::abs(game.eye.y-builtAt.y)>.25f || std::abs(builtAt.x-game.eye.x)>.15f ||
                       std::abs(builtAt.z-game.eye.z)>.15f || std::abs(builtAt.yaw-game.eye.yaw)>12 ||
                       std::abs(builtAt.pitch-game.eye.pitch)>5;
    if (game.changed || (!game.level.mission.empty() && moved))
    {
        for (auto& pair : world) pair.second.vertices.clear();
        geometry(game.level,game.eye,game.sector);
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
        const auto& art = actor.pose();
        auto& batch = actor.flash>0 ? attacks[i] : actors[i];
        const float shade = .2f+.8f*game.level.sectors[actor.sector].ambient/31;
        if (actor.flash>.12f) glColor4f(1,.78f,.48f,1);
        else if (actor.retreat>.15f) glColor4f(1,.3f,.3f,1);
        else glColor4f(shade,shade,shade,1);
        for (auto& v : batch.vertices)
        {
            const float dx = (art.pivotX+(v.u ? art.width : 0))/16.f;
            v.x = p.x + std::cos(a)*dx;
            v.z = p.z - std::sin(a)*dx;
            v.y = p.y - (art.pivotY+(v.v ? art.height : 0))/16.f;
        }
        draw(batch);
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
    else
    {
        const float elapsed = game.guns[game.gun].delay-game.cooldown;
        if (elapsed < .3f) pose = elapsed < .1f ? 1 : elapsed < .2f ? 2 : 3;
    }
    const auto& art = game.guns[game.gun].frames[pose];
    for (auto& v : weapons[pose].vertices)
    {
        v.x = (art.pivotX+(v.u ? art.width : 0))/480.f;
        const int base = game.gun ? art.height+art.pivotY-(game.gun==1 ? 50 : 0) : 145;
        v.y = -1+(base-art.pivotY-(v.v ? art.height : 0))/360.f;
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
        const bool gallery = game.level.mission.empty();
        auto mapX = [&](float x) { return gallery ? 320.f+(x+471.f)*1.08f :
            320.f+std::max(-218.f,std::min(218.f,(x-game.eye.x)*1.5f)); };
        auto mapY = [&](float z) { return gallery ? 225.f-(z-107.f)*1.08f :
            225.f-std::max(-198.f,std::min(198.f,(z-game.eye.z)*1.5f)); };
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
            if (!gallery && target.health<=0) continue;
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
    rect(12,441,7+16*game.capacity,27);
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
    for (int i = 0; i < (game.objective ? game.objective : 12); ++i)
    {
        if (i < (game.objective ? game.defeated : game.hits)) glColor4f(.98f,.77f,.35f,1);
        else glColor4f(.36f,.25f,.16f,1);
        rect(512+i*9+(i/3)*2,454,6,8);
    }
    rect(12,12,104,11);
    glColor4f(.12f,.06f,.04f,1);
    rect(13,13,102,9);
    glColor4f(game.life<30 ? 1.f : .42f,game.life<30 ? .13f : .79f,.24f,1);
    if (game.life>0) rect(14,14,game.life,7);
    if (game.hurt>0)
    {
        glColor4f(.9f,.09f,.04f,1);
        rect(0,0,640,5); rect(0,475,640,5); rect(0,5,5,470); rect(635,5,5,470);
    }
    if (game.feedback > 0) glColor4f(1,.26f,.12f,1);
    else glColor4f(1,.93f,.7f,1);
    if (game.paused) { rect(311,228,6,24); rect(323,228,6,24); }
    else if (!game.mapVisible)
    {
        rect(319,232,2,5); rect(319,243,2,5);
        rect(312,239,5,2); rect(323,239,5,2);
    }
    const char* guns[] = {"PISTOL","RIFLE","SHOTGUN"};
    auto label = [&](const std::string& msg,int x,int y,int scale) {
        // Five bitmap columns per uppercase glyph, low bit at the top.
        static const unsigned char glyphs[][5] = {
            {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
            {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
            {0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
            {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
            {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
            {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},
            {3,4,120,4,3},{97,81,73,69,67},{62,81,73,69,62},{0,66,127,64,0},
            {98,81,73,73,70},{34,65,73,73,54},{24,20,18,127,16},{39,69,69,69,57},
            {60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30}};
        glColor4f(.08f,.04f,.02f,1);
        rect(x-4,y-4,int(msg.size())*6*scale+7,7*scale+8);
        glColor4f(1,.84f,.53f,1);
        std::vector<float> ink;
        for (char c : msg)
        {
            int id = c>='A' && c<='Z' ? c-'A' : c>='0' && c<='9' ? c-'0'+26 : -1;
            if (id>=0)
                for (int j=0;j<5;++j) for (int i=0;i<7;++i) if (glyphs[id][j] & (1<<i))
                {
                    float l=(x+j*scale)/320.f-1, r=l+scale/320.f;
                    float t=1-(y+i*scale)/240.f, b=t-scale/240.f;
                    ink.insert(ink.end(),{l,t,r,t,r,b,l,t,r,b,l,b});
                }
            x+=6*scale;
        }
        if (!ink.empty())
        {
            glVertexPointer(2,GL_FLOAT,0,ink.data());
            glDrawArrays(GL_TRIANGLES,0,GLsizei(ink.size()/2));
        }
    };
    label(std::string(guns[game.gun])+" "+std::to_string(game.rounds)+" "+std::to_string(game.reserve),16,410,2);
    if (game.objective) label(game.level.mission+" "+std::to_string(game.defeated)+" OF "+std::to_string(game.objective),425,14,2);
    if (game.paused) label("PAUSED   START OR P TO PLAY",158,193,2);
    else if (!game.life) label("DOWN   F5 OR Y TO RETRY",182,220,2);
    else if (game.cleared) label(game.level.mission=="RANCH" ? "CAMPAIGN CLEAR   E OR R3" : "CLEAR   E OR R3 TO ADVANCE",164,220,2);
    else if (!game.rounds && game.reserve && !game.loading) label("RELOAD   R OR X",230,300,2);
    glColor4f(1,1,1,1);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnable(GL_TEXTURE_2D);
}
}

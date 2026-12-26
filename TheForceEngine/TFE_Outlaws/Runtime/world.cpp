#include "world.h"
#include "hud.h"
#include <TFE_Game/igame.h>
#include <TFE_Jedi/Level/levelData.h>
#include <TFE_Jedi/Level/level.h>
#include <TFE_Jedi/Level/rsector.h>
#include <TFE_Jedi/Level/rwall.h>
#include <TFE_Jedi/Level/robject.h>
#include <TFE_Jedi/Level/rtexture.h>
#include <TFE_Asset/spriteAsset_Jedi.h>
#include <TFE_Asset/modelAsset_jedi.h>
#include <TFE_Jedi/Renderer/jediRenderer.h>
#include <TFE_Jedi/Renderer/screenDraw.h>
#include <TFE_Jedi/Renderer/virtualFramebuffer.h>
#include "PinedraGpu.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace TFE_Outlaws
{
using namespace TFE_Jedi;
namespace
{
struct Bitmap
{
    TextureData tex{};
    std::vector<u8> pixels;
    void assign(int w, int h, const std::vector<u8>& src, bool flip)
    {
        pixels.resize(w*h);
        for (int x=0;x<w;x++)
            for (int y=0;y<h;y++) pixels[x*h+y]=src[(flip ? h-1-y : y)*w+x];
        tex.width=tex.uvWidth=w;
        tex.height=tex.uvHeight=h;
        tex.image=pixels.data();
        tex.logSizeY=int(std::log2(h));
    }
};
struct Actor
{
    SecObject object{};
    // Cache converted frames by stable source address for this level.
    // Gunmen sharing a bank reuse both the WAX data and GPU texture.
    using Cache=std::map<const Sprite*,std::vector<u8>>;
    static Cache cache[2];
    static WaxFrame* frame(const Target& t,const Camera& viewer)
    {
        const auto& sprite=t.pose(viewer);
        if (sprite.pixels.empty()) return nullptr;
        // The same cel may also occur while aiming. Keep the transient
        // lighting profile separate from its unlit cached copy.
        const bool flash=t.bank && !t.bank->melee && t.health>0 && t.flash>.10f && !t.retreat;
        auto& data=cache[flash][&sprite];
        if (data.empty())
        {
            convert(data,sprite);
            PinedraGpu::registerLightAsset(data.data(),flash ? "OLSHOT" : t.definition.anim.c_str());
        }
        return reinterpret_cast<WaxFrame*>(data.data());
    }
    static void convert(std::vector<u8>& data,const Sprite& s)
    {
        if (s.pixels.empty()) return;
        const int w=s.width,h=s.height;
        const int columns=sizeof(WaxFrame)+sizeof(WaxCell)+w*h;
        data.resize(columns+4*w);
        auto* frame=reinterpret_cast<WaxFrame*>(data.data());
        frame->widthWS=w*4096;
        frame->heightWS=h*4096;
        frame->offsetX=-s.pivotX*4096;
        frame->offsetY=(h+s.pivotY)*4096;
        frame->cellOffset=sizeof(WaxFrame);
        auto* cell=WAX_CellPtr(data.data(),frame);
        cell->sizeX=w;
        cell->sizeY=h;
        cell->columnOffset=columns;
        u8* pixels=reinterpret_cast<u8*>(cell+1);
        for (int x=0;x<w;x++)
        {
            u32 offset=x*h;
            memcpy(data.data()+columns+x*4,&offset,4);
            for (int y=0;y<h;y++) pixels[offset+y]=s.pixels[(h-1-y)*w+x];
        }
    }
};
Actor::Cache Actor::cache[2];
struct Room
{
    std::vector<RWall> walls;
    std::vector<vec2_fixed> vertices,view;
    std::vector<SecObject*> objects;
    std::vector<const Impact*> marks;
};
std::vector<Room> rooms;
Level* activeMap=nullptr;
const Game* activeGame=nullptr;
Sprite bullet;
std::vector<Sprite> smoke;
RSector control;
TextureData* missing=nullptr;
std::vector<RSector> sectors;
std::vector<Actor> actors;
SecObject projectile{};
int projectileRoom=-1;
std::vector<Bitmap> textures;
std::vector<TextureData*> refs;
std::array<std::vector<Bitmap>,WeaponCount> weapons;
HudArt hudArt;
u32 palette[256];
u8 colors[32*256],ramp[128];
fixed16_16 fx(float v) { return floatToFixed16(v); }
vec2_fixed offset(const Surface& s) { return {fx(s.u*8),fx(s.v*8)}; }
TextureData* texture(const Surface& s) { return s.texture<0 ? nullptr : refs.at(s.texture); }

void updateGeometry(Game& g, bool first)
{
    // A view light follows the player through openings. Keep the unlit
    // distance ramp, and extend its reach as the lantern fades in.
    const int boost=int(10*g.lampBrightness+.5f);
    if (ramp[127]!=31-boost)
        for (int i=0;i<128;++i) ramp[i]=std::max(0,i/4-boost);
    for (size_t i=0;i<rooms.size();i++)
    {
        auto& dst=sectors[i];
        auto& src=g.level.sectors[i];
        if (src.moved || src.scrolled)
        {
            if (src.moved)
            {
                for (size_t j=0;j<src.shape.vtx.size();j++)
                {
                    const auto v=src.shape.vtx[j];
                    dst.verticesWS[j]={fx(v.x),fx(v.z)};
                }
                sector_computeBounds(&dst);
                PinedraGpu::invalidateLightGeometry(true);
            }
            dst.floorOffset=offset(src.ground);
            for (size_t j=0;j<src.walls.size();j++)
            {
                const auto& from=src.walls[j];
                RWall& w=dst.walls[j];
                if (src.moved)
                {
                    const auto dx=w.w1->x-w.w0->x,dz=w.w1->z-w.w0->z;
                    w.angle=vec2ToAngle(dx,dz);
                    w.length=fx(std::hypot(fixed16ToFloat(dx),fixed16ToFloat(dz)));
                    if (w.length) wall_computeDirectionVector(&w);
                    w.texelLength=w.length*8;
                }
                w.midOffset=offset(from.mid);
                w.topOffset=offset(from.top);
                w.botOffset=offset(from.bottom);
            }
            dst.dirtyFlags=SDF_ALL;
            src.moved=src.scrolled=false;
        }
        const int ambient=src.ambient;
        if (!first && dst.floorHeight==fx(-src.floor) && dst.ceilingHeight==fx(-src.ceiling) &&
            dst.ambient==fx(ambient)) continue;
        dst.floorHeight=dst.colFloorHeight=fx(-src.floor);
        dst.ceilingHeight=dst.colCeilHeight=fx(-src.ceiling);
        dst.ambient=fx(ambient);
        dst.dirtyFlags=SDF_ALL;
        if (!first) sector_setupWallDrawFlags(&dst);
    }
}
}
int secondPortal(int index,int wall)
{
    return activeMap->sectors[index].walls[wall].alternate;
}
bool complexOpening(int index,int wall,int next)
{
    const Sector& a=activeMap->sectors[index];
    const Sector& b=activeMap->sectors[next];
    return a.walls[wall].alternate>=0 || a.lower.angle || a.upper.angle || b.lower.angle || b.upper.angle;
}
float planeY(int index,bool floor,float x,float z)
{
    const Sector& room=activeMap->sectors[index];
    return floor ? -room.groundY(x,z) : -room.roofY(x,z);
}
void planeUV(int index,bool floor,float x,float z,float& u,float& v)
{
    const auto& room=activeMap->sectors[index];
    const auto& surf=floor ? room.ground : room.roof;
    const float angle=surf.angle*.017453293f;
    const float sn=std::sin(angle),cs=std::cos(angle);
    u=(surf.u-x*cs+z*sn)*8;
    v=(z*cs+x*sn-surf.v)*8;
}
const std::vector<const Impact*>& wallMarks(int sector) { return rooms[sector].marks; }
const u8* bulletInk() { return bullet.pixels.data(); }
const Sprite* impactSmoke(const Impact& mark)
{
    const unsigned frame=activeGame->impactAge(mark)*7/120;
    return frame<smoke.size() ? &smoke[frame] : nullptr;
}
void closeWorld()
{
    activeGame=nullptr;
    activeMap=nullptr;
    PinedraGpu::reset();
    s_levelState={};
    rooms.clear();
    projectileRoom=-1;
    TFE_Model_Jedi::freeLevelData();
    sectors.clear();
    for (auto& cache:Actor::cache)
    {
        for (auto& a:cache) PinedraGpu::releaseLightAsset(a.second.data());
        cache.clear();
    }
    actors.clear();
    refs.clear();
    textures.clear();
}
void openWorld(Game& g)
{
    auto& map=g.level;
    activeMap=&map;
    activeGame=&g;
    bullet=sprite(g.directory,"BULLETHL.NWX");
    smoke=spriteBank(g.directory,"SMOKE.NWX",6);
    const auto& rgb=map.palettes.at(0).rgb;
    const auto& cmap=map.colormaps.at(0).pixels;
    if (cmap.size()<sizeof(colors)) throw std::runtime_error("Short Outlaws colormap");
    for (int i=0;i<256;i++)
        palette[i]=0xff000000u|rgb[i*3]|(rgb[i*3+1]<<8)|(rgb[i*3+2]<<16);
    for (int i=0;i<32;i++) memcpy(colors+256*i,cmap.data()+256*(31-i),256);
    for (int i=0;i<128;i++) ramp[i]=i/4;
    textures.resize(map.textures.size());
    for (size_t i=0;i<textures.size();i++)
    {
        const auto& image=map.textures[i];
        textures[i].assign(image.width,image.height,image.pixels,true);
        refs.push_back(&textures[i].tex);
    }
    for (const auto& anim:map.animations) refs.push_back(&textures[anim.frame].tex);
    for (int i=0;i<WeaponCount;i++)
    {
        const auto& bank=g.guns[i].poses.frames;
        weapons[i].resize(bank.size());
        for (size_t j=0;j<bank.size();++j)
            weapons[i][j].assign(bank[j].width,bank[j].height,bank[j].pixels,true);
    }
    hudArt.load(g.directory);
    sectors.resize(map.sectors.size());
    rooms.resize(sectors.size());
    s_levelState.sectorCount=sectors.size();
    s_levelState.sectors=sectors.data();
    s_levelState.parallax0=fx(map.parallaxU);
    s_levelState.parallax1=fx(map.parallaxV);
    for (size_t i=0;i<rooms.size();i++)
    {
        auto& r=rooms[i];
        auto& dst=sectors[i];
        const auto& src=map.sectors[i];
        sector_clear(&dst);
        dst.id=dst.index=i;
        for (auto v:src.shape.vtx) r.vertices.push_back({fx(v.x),fx(v.z)});
        r.view.resize(r.vertices.size());
        dst.vertexCount=r.vertices.size();
        dst.verticesWS=r.vertices.data();
        dst.verticesVS=r.view.data();
        dst.floorTex=src.ground.texture<0 ? &missing : &refs.at(src.ground.texture);
        dst.ceilTex=src.roof.texture<0 ? &missing : &refs.at(src.roof.texture);
        dst.floorOffset=offset(src.ground);
        dst.ceilOffset=offset(src.roof);
        if (src.flags&1) dst.ceilOffset={fx(src.roof.u),fx(src.roof.v)};
        dst.flags1=(src.flags&1 ? SEC_FLAGS1_EXTERIOR : 0) |
                   (src.flags&2 ? SEC_FLAGS1_PIT : 0) |
                   (src.flags&4 ? SEC_FLAGS1_EXT_ADJ : 0) |
                   (src.flags&8 ? SEC_FLAGS1_EXT_FLOOR_ADJ : 0);
        r.walls.resize(src.walls.size());
        dst.wallCount=r.walls.size();
        dst.walls=r.walls.data();
    }
    updateGeometry(g,true);
    for (size_t i=0;i<rooms.size();i++)
    {
        auto& dst=sectors[i];
        const auto& src=map.sectors[i];
        for (size_t j=0;j<src.walls.size();j++)
        {
            RWall& w=dst.walls[j];
            const auto& from=src.walls[j];
            const auto& e=src.shape.edge[j];
            w.sector=&dst;
            w.id=j;
            w.wallLight=fx(std::max(-31,std::min(31,from.light)));
            w.flags1=from.flags&(WF1_ADJ_MID_TEX|WF1_FLIP_HORIZ);
            w.w0=dst.verticesWS+e.i0;
            w.w1=dst.verticesWS+e.i1;
            w.v0=dst.verticesVS+e.i0;
            w.v1=dst.verticesVS+e.i1;
            w.worldPos0=*w.w0;
            if (from.next>=0 && from.mirror>=0 && from.mirror<sectors.at(from.next).wallCount)
            {
                w.nextSector=&sectors[from.next];
                w.mirror=from.mirror;
                w.mirrorWall=w.nextSector->walls+w.mirror;
            }
            w.midTex=texture(from.mid);
            w.topTex=texture(from.top);
            w.botTex=texture(from.bottom);
            w.midOffset=offset(from.mid);
            w.topOffset=offset(from.top);
            w.botOffset=offset(from.bottom);
            const auto dx=w.w1->x-w.w0->x,dz=w.w1->z-w.w0->z;
            w.angle=vec2ToAngle(dx,dz);
            w.length=fx(std::hypot(fixed16ToFloat(dx),fixed16ToFloat(dz)));
            if (w.length) wall_computeDirectionVector(&w);
            w.texelLength=w.length*8;
        }
    }
    control={};
    s_levelState.controlSector=&control;
    level_postProcessGeometry();
    actors.resize(g.targets.size());
    for (size_t i=0;i<actors.size();i++)
    {
        const auto& t=g.targets[i];
        auto& a=actors[i];
        auto* frame=Actor::frame(t,g.eye);
        a.object.self=&a.object;
        a.object.worldWidth=a.object.worldHeight=-1;
        a.object.sector=&sectors.at(t.sector);
        if (!frame)
        {
            auto* mesh=TFE_Model_Jedi::get(t.definition.anim.c_str());
            if (!mesh) throw std::runtime_error("Invalid model "+t.definition.anim);
            obj3d_setData(&a.object,mesh);
            a.object.yaw=t.position.yaw*16384/360;
            obj3d_computeTransform(&a.object);
        }
        else frame_setData(&a.object,frame);
        rooms[t.sector].objects.push_back(&a.object);
    }
    for (size_t i=0;i<rooms.size();i++)
    {
        sectors[i].objectList=rooms[i].objects.data();
        sectors[i].objectCapacity=sectors[i].objectCount=rooms[i].objects.size();
    }
    projectile={};
    projectile.self=&projectile;
    obj3d_setData(&projectile,TFE_Model_Jedi::get("GDYNAM.3DO"));
    renderer_setLimits();
    restoreWorldDisplay();
}
void restoreWorldDisplay()
{
    // SAN playback replaces the indexed framebuffer and its 256 colors.
    // Restore both before any game materials enter the GPU texture cache.
    PinedraGpu::reset();
    render_setResolution(true);
    renderer_setSourcePalette(palette);
    vfb_setPalette(palette);
}
void draw(Game& g)
{
    if (g.hud.weapon<0) g.updateHud(0);
    if (render_setResolution()) vfb_setPalette(palette);
    for (size_t i=0;i<g.level.animations.size();++i)
        refs[textures.size()+i]=&textures[g.level.animations[i].frame].tex;
    updateGeometry(g,false);
    auto refresh=[](int room){
        auto& s=sectors[room];
        s.objectList=rooms[room].objects.data();
        s.objectCount=s.objectCapacity=rooms[room].objects.size();
    };

    for (size_t i=0;i<actors.size();i++)
    {
        const auto& t=g.targets[i];
        auto& a=actors[i];
        if (a.object.sector!=&sectors[t.sector])
        {
            const int old=int(a.object.sector-sectors.data());
            auto& prev=rooms[old].objects;
            const auto obj=std::find(prev.begin(),prev.end(),&a.object);
            if (obj!=prev.end()) prev.erase(obj);
            auto& next=rooms[t.sector].objects;
            // Keep the stick last so removal never displaces a moving actor.
            next.insert(next.end()-(projectileRoom==t.sector ? 1 : 0),&a.object);
            a.object.sector=&sectors[t.sector];
            refresh(old);
            refresh(t.sector);
        }
        a.object.posWS={fx(t.position.x),fx(-t.position.y),fx(t.position.z)};
        const bool visible=t.health>0 || (t.bank && !t.scenery);
        auto* frame=visible ? Actor::frame(t,g.eye) : nullptr;
        a.object.type=visible ? (frame ? OBJ_TYPE_FRAME : OBJ_TYPE_3D) : OBJ_TYPE_SPIRIT;
        a.object.flags=visible ? OBJ_FLAG_NEEDS_TRANSFORM : 0;
        if (frame) a.object.fme=frame;
    }
    if (g.stick.room!=projectileRoom && projectile.model)
    {
        if (projectileRoom>=0)
        {
            rooms[projectileRoom].objects.pop_back();
            refresh(projectileRoom);
        }
        projectileRoom=g.stick.room;
        if (projectileRoom>=0)
        {
            projectile.sector=&sectors[projectileRoom];
            rooms[projectileRoom].objects.push_back(&projectile);
            refresh(projectileRoom);
        }
    }
    if (projectileRoom>=0)
    {
        projectile.posWS={fx(g.stick.x),fx(-g.stick.y),fx(g.stick.z)};
        projectile.pitch=int(g.stick.fuse*8192);
        obj3d_computeTransform(&projectile);
    }
    auto* sector=&sectors.at(g.sector);
    const auto& c=g.eye;
    beginRender();
    renderer_computeCameraTransform(sector,c.pitch*16384/360,c.yaw*16384/360,fx(c.x),fx(-c.y),fx(c.z));
    const bool sight=g.scoped && g.gun==LongRifle && g.action!=Game::Load;
    PinedraGpu::setOutlawsSight(sight);
    u8* screen=vfb_getCpuBuffer();
    for (const auto& mark:g.impacts) rooms[mark.sector].marks.push_back(&mark);
    drawWorld(screen,sector,colors,ramp);
    for (const auto& mark:g.impacts) rooms[mark.sector].marks.clear();
    DrawRect clip{0,0,639,479};
    const int gun=g.hud.weapon;
    const auto& poses=g.guns[gun].poses;
    const int frame=gun==g.gun ? g.weaponFrame() : poses.tracks[0].front();
    auto& tex=weapons[gun][frame].tex;
    const auto& art=poses.frames[frame];
    if (sight)
    {
        // The lens is 187–189 pixels above the frame pivot. Keep the
        // etched crosshair on the centre ray even during recoil.
        PinedraGpu::weapon(&tex,&clip,320+art.pivotX,428+art.pivotY,fx(1),fx(1),nullptr,screen);
    }
    else
    {
        const int x=320+art.pivotX+int(std::sin(g.hud.bob)*g.hud.sway*9);
        const int y=460+art.pivotY+int((1-g.hud.slide)*art.height+(1-g.hud.panel)*42+
                                     std::cos(2*g.hud.bob)*g.hud.sway*5);
        PinedraGpu::weapon(&tex,&clip,x,y,fx(1),fx(1),nullptr,screen);
    }
    {
        auto blit=[&](const Sprite& s,int x,int y,int right,int bottom){
            ScreenImage image{s.width,s.height,const_cast<u8*>(s.pixels.data()),JBool(1),JBool(0)};
            DrawRect bounds{0,0,right,std::min(bottom,479)};
            PinedraGpu::hud(&image,&bounds,x,y,fx(1),fx(1),screen);
        };
        hudArt.panel(g,blit);
        if (g.bagOpen) hudArt.browser(g,blit);
        auto top=[&](Sprite& s,int x,int y) {
            TextureData tex{};
            tex.image=s.pixels.data();
            tex.width=s.width;
            tex.height=s.height;
            DrawRect bounds{-640,0,639,479};
            PinedraGpu::glyph(&tex,&bounds,x,y,fx(1),fx(1),screen);
        };
        const float badge=g.hud.badgeTime;
        if (g.hudVisible && badge>0 && (badge>3 || (int(badge*6)&1)))
        {
            auto& star=hudArt.badge[int((30-badge)*10)%hudArt.badge.size()];
            top(star,star.pivotX-50,80+star.pivotY);
        }
        if (g.hudVisible) for (size_t i=0;i<g.script.notices.size();i++)
        {
            auto& line=hudArt.messages[i];
            line.set(hudArt.font,g.script.notices[i].text);
            top(line.art,4,4+int(i)*hudArt.font.height);
        }
    }
    PinedraGpu::setFlash(int(g.hurt*32),0,0);
    endRender();
    vfb_swap();
}
}

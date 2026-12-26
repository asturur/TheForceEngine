#include <map>
// Read the flat GALLERY subset of the original CD 2 binary formats.
// All numbers in LVB and OBB are little endian and may be unaligned.
#include "gallery.h"
#include "effects.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace TFE_Outlaws
{
namespace
{
void require(bool ok,const char* reason)
{
    if (!ok) throw std::runtime_error(reason);
}

void require(bool ok, const std::string& reason)
{
    if (!ok) throw std::runtime_error(reason);
}

class Reader
{
    std::vector<u8> data;
    size_t pos = 0;
    std::string path;

public:
    Reader(const std::string& directory, const std::string& file) : path(directory + "/" + file)
    {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        require(in.good(), "Cannot open " + path);
        const auto size = in.tellg();
        require(size > 0 && size <= 8 * 1024 * 1024, "Invalid size for " + path);
        data.resize(size_t(size));
        in.seekg(0);
        require(bool(in.read(reinterpret_cast<char*>(data.data()), size)), "Short read: " + path);
    }
    const u8* take(size_t n)
    {
        if (n > data.size() - pos) throw std::runtime_error("Truncated " + path);
        pos += n;
        return data.data() + pos - n;
    }
    void seek(size_t at)
    {
        require(at <= data.size(), "Invalid offset in " + path);
        pos = at;
    }
    u8 byte() { return *take(1); }
    u32 word()
    {
        const u8* b = take(4);
        return b[0] | u32(b[1]) << 8 | u32(b[2]) << 16 | u32(b[3]) << 24;
    }
    int number() { return static_cast<s32>(word()); }
    float real()
    {
        const u32 bits = word();
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        require(std::isfinite(value) && std::abs(value) < 1000000, "Invalid coordinate");
        return value;
    }
    std::string text()
    {
        std::string s;
        while (u8 c = byte())
        {
            require(s.size() < 1024, "String too long");
            s += char(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
        }
        return s;
    }
    int tag(int id, int fields = 1)
    {
        const int type = number(), count = byte();
        if (type != id || (fields >= 0 && fields != count))
            throw std::runtime_error(path + ": expected record " + std::to_string(id) +
                                     " at " + std::to_string(pos - 5));
        return count;
    }
    void header(const char* signature, int minor)
    {
        require(word() == 0 && std::memcmp(take(4), signature, 4) == 0, "Bad signature in " + path);
        tag(0, 2);
        require(number() == 1 && number() == minor, "Unsupported version in " + path);
        tag(1);
        text(); // Editor path, never a filename to open.
    }
    int count(int id, int limit)
    {
        tag(id);
        const int n = number();
        require(n > 0 && n <= limit, "Invalid record count");
        return n;
    }
    int index(int limit, bool optional = false)
    {
        const int i = number();
        require(i >= (optional ? -1 : 0) && i < limit, "Index out of range in " + path);
        return i;
    }
    void end() const { require(pos == data.size(), "Unexpected trailing bytes in " + path); }
};

Image readPCX(const std::string& directory, const std::string& file)
{
    require(file.size() > 4 && file.size() <= 32 && file.substr(file.size()-4) == ".PCX" &&
            file.substr(0, file.size()-4).find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_~-")
                == std::string::npos, "Invalid PCX name");
    Reader r(directory, file);
    const u8* header = r.take(128);
    auto field = [&](int i) { return header[i] | header[i+1] << 8; };
    const int w = field(8) - field(4) + 1, h = field(10) - field(6) + 1;
    const int stride = field(66);
    require(header[0] == 10 && header[2] == 1 && header[3] == 8 && header[65] == 1 &&
            w > 0 && h > 0 && stride >= w && stride <= 1024 && h <= 1024, "Unsupported PCX: " + file);
    Image image{w, h, std::vector<u8>(stride*h), {}};
    for (int p = 0; p < stride*h; )
    {
        const u8 code = r.byte();
        const int n = code >= 192 ? code & 63 : 1;
        const u8 value = code >= 192 ? r.byte() : code;
        require(n && p+n <= stride*h, "Invalid PCX run");
        if (n==1) image.pixels[p]=value;
        else std::memset(image.pixels.data()+p,value,n);
        p+=n;
    }
    if (stride!=w)
    {
        for (int y=1;y<h;y++)
            std::memmove(image.pixels.data()+y*w,image.pixels.data()+y*stride,w);
        image.pixels.resize(w*h);
    }
    require(r.byte() == 12, "Missing PCX palette in " + file);
    std::memcpy(image.rgb.data(), r.take(768), 768);
    r.end();
    return image;
}

std::vector<Image> images(Reader& r, int tag, const std::string& directory)
{
    const int count = r.count(tag, 64);
    std::vector<Image> images;
    for (int i = 0; i < count; ++i)
    {
        r.tag(tag+1);
        const bool map = tag != 12;
        Image img = readPCX(directory, r.text() + (map ? ".PCX" : ""));
        if (map) require(img.width == 256 && img.height == 128, "Unexpected colormap size");
        else require(!(img.width & (img.width-1)) && !(img.height & (img.height-1)),
                     "Gallery requires power-of-two world textures");
        images.push_back(std::move(img));
    }
    return images;
}

Sector sector(Reader& r, const Level& level)
{
    Sector s{};
    auto surface = [&](bool plane) {
        return Surface{r.index(int(level.textures.size())), r.real(), r.real(), plane ? r.real() : 0.f};
    };
    r.tag(15); s.id = r.word();
    int names = r.tag(16, -1);
    require(names <= 1, "Invalid sector name");
    if (names) s.name = r.text();
    r.tag(17); s.ambient = r.index(32);
    r.tag(18); s.palette = r.index(int(level.palettes.size()));
    r.tag(19); s.colormap = r.index(int(level.colormaps.size()));
    r.tag(20); r.real();
    r.tag(21); s.gravity = r.real();
    r.tag(22); r.real();
    r.tag(23, 3); r.take(12);
    r.tag(24); require(r.number() == -1, "Vertical links are not supported");
    r.tag(25); r.text();
    r.tag(26, 5); s.floor = r.real(); s.ground = surface(true);
    r.tag(27, 5); s.ceiling = r.real(); s.roof = surface(true);
    for (int i = 28; i <= 29; ++i) { r.tag(i, 4); r.take(16); }
    r.tag(30); require(r.number() == 0, "Unexpected secondary floor");
    r.tag(32, 2); s.flags = r.word(); r.word();
    require(!(s.flags & 0xc0000000u), "Slopes are not supported");
    r.tag(35); r.real();
    const int vertices = r.count(36, 256);
    for (int i = 0; i < vertices; ++i)
    {
        r.tag(37, 2);
        s.shape.vtx.push_back({r.real(), r.real()});
    }
    const int edges = r.count(38, 256);
    for (int i = 0; i < edges; ++i)
    {
        r.tag(39, 22); const u32 id = r.word();
        Edge edge{r.index(vertices), r.index(vertices)};
        require(edge.i0 != edge.i1, "Degenerate edge");
        s.shape.edge.push_back(edge);
        Wall wall{};
        wall.id = id;
        wall.mid = surface(false);
        wall.top = surface(false);
        wall.bottom = surface(false);
        r.take(12); // Overlay.
        wall.next = r.index(int(level.sectors.size()), true);
        wall.mirror = r.number();
        require(r.number() == -1, "Dual links are not supported");
        r.word();
        wall.flags = r.word();
        r.take(8);
        s.walls.push_back(wall);
    }
    return s;
}
}

Level load(const std::string& directory)
{
    Reader r(directory, "GALLERY.LVB");
    r.header(".LVT", 1);
    r.tag(2, 2); r.take(8);
    Level level{};
    level.palettes = images(r, 3, directory);
    level.colormaps = images(r, 5, directory);
    r.tag(7); r.text();
    r.tag(8, 2); level.parallaxU = r.real(); level.parallaxV = r.real();
    r.tag(9, 4); r.take(16);
    const int shades = r.count(10, 256);
    for (int i = 0; i < shades; ++i) { r.tag(11, 6); r.take(22); }
    level.textures = images(r, 12, directory);
    level.sectors.resize(r.count(14, 256));
    for (Sector& s : level.sectors) s = sector(r, level);
    r.end();

    Reader o(directory, "GALLERY.OBB");
    o.header(".OBT", 0);
    const int objects = o.count(2, 4096);
    int players = 0;
    u32 spawnSector = 0;
    for (int i = 0; i < objects; ++i)
    {
        o.tag(3, 11);
        const auto name = o.text();
        o.word();
        const u32 id = o.word();
        Camera camera{o.real(), o.real(), o.real(), 0, 0};
        camera.pitch = o.real();
        camera.yaw = o.real();
        o.take(12);
        if (name == "PLAYER")
        {
            ++players;
            spawnSector = id;
            level.spawn = camera;
            level.spawn.y += 5.5f;
        }
        else level.objects.push_back({name, id, camera});
    }
    o.end();
    require(players == 1, "Expected one player");
    bool inside = false;
    size_t walls = 0, triangles = 0;
    for (size_t i = 0; i < level.sectors.size(); ++i)
    {
        auto& s = level.sectors[i];
        for (size_t j = 0; j < s.walls.size(); ++j)
        {
            const Wall& w = s.walls[j];
            if (w.next < 0) continue;
            const auto& adjacent = level.sectors[w.next].walls;
            require(w.mirror >= 0 && size_t(w.mirror) < adjacent.size(), "Bad mirror wall");
            const Wall& mirror = adjacent[w.mirror];
            require(mirror.next == int(i) && mirror.mirror == int(j), "Asymmetric portal");
        }
        TFE_Polygon::computePolygonBounds(&s.shape);
        require(TFE_Polygon::computeTriangulation(&s.shape) && !s.shape.triIdx.empty(),
                "Could not triangulate sector " + std::to_string(s.id));
        walls += s.walls.size();
        triangles += s.shape.triIdx.size()/3;
        if (s.id == spawnSector)
        {
            level.start = int(i);
            inside = TFE_Polygon::pointInsidePolygon(&s.shape, {level.spawn.x, level.spawn.z});
        }
    }
    require(inside, "Player outside spawn sector");
    std::printf("Gallery: %zu sectors, %zu walls, %zu plane triangles per side, %zu textures, "
                "%d placements, spawn %.2f %.2f %.2f yaw %.2f\n", level.sectors.size(), walls,
                triangles, level.textures.size(), objects, level.spawn.x, level.spawn.y,
                level.spawn.z, level.spawn.yaw);
    return level;
}
}

namespace TFE_Outlaws
{
// Gallery uses single-piece frames. Decode just the requested cell, retaining
// the authored origin and the palette indices for lighting and transparency.
// CD INFO fonts store a byte-to-glyph map, 16-byte metrics and one
// row-major bitmap pool. Keep signed bearings separate from advances.
HudFont readFont(const std::string& directory,const std::string& file)
{
    Reader r(directory,file);
    HudFont font{};
    const auto count=r.word(),size=r.word();
    font.height=r.number();
    font.baseline=r.number();
    require(count==256 && size<=1048576 && font.height>0 && font.height<=32 &&
        font.baseline>=0 && font.baseline<=font.height,"Invalid LAF header");
    r.seek(32);
    const auto* lookup=r.take(512);
    for (int i=0;i<256;i++)
    {
        const int glyph=lookup[2*i]+256*lookup[2*i+1];
        require(glyph<256,"Bad LAF character");
        r.seek(544+glyph*16);
        auto& ch=font.letters[i];
        ch.offset=r.word();
        ch.advance=r.byte();
        ch.x=int8_t(r.byte());
        ch.y=int8_t(r.byte());
        r.byte();
        ch.width=r.number();
        ch.height=r.number();
        require(ch.width>=0 && ch.width<=64 && ch.height>=0 && ch.height<=64 &&
            ch.offset<=size && u32(ch.width*ch.height)<=size-ch.offset,"Invalid LAF glyph");
    }
    r.seek(544+16*count);
    const auto* pool=r.take(size);
    font.pixels.assign(pool,pool+size);
    return font;
}

static Sprite decodeSprite(Reader& r,const std::string& file,int frame)
{
    r.seek(0);
    auto signature = [&](const char* sig) {
        require(!std::memcmp(r.take(4), sig, 4), "Bad NWX section in " + file);
    };
    signature("WAXF");
    require(r.word() == 2 && r.word() == 1, "Unsupported NWX");
    r.take(8);
    const u32 cells = r.word(), frames = r.word(), sequences = r.word();
    require(cells == 32 && cells < frames && frames < sequences, "Bad NWX offsets");
    if (frame < 0)
    {
        r.seek(sequences);
        signature("CHOT");
        require(r.word() > 0, "No NWX sequences");
        r.take(36);
        const u8* b = r.take(2);
        frame = b[0] + 256*b[1];
        // Some sequences start with a control word before the first pose.
        if (frame>=0x8000) frame=0;
    }
    r.seek(frames);
    signature("FRMT");
    require(frame >= 0 && frame < 4096 && u32(frame) < r.word(), "Missing NWX frame");
    r.word();
    for (int i = 0; i <= frame; ++i)
    {
        require(r.number() == i, "Bad NWX frame index");
        r.take(16);
        const u32 parts = r.word();
        require(parts <= 64 && (i < frame || parts == 1), "Unsupported NWX frame");
        if (i < frame) r.take(16*parts);
    }
    const u32 cell = r.word();
    Sprite result{};
    result.pivotX = r.number();
    result.pivotY = r.number();
    const bool mirror=r.word()&256;
    r.seek(cells);
    signature("CELT");
    require(cell < r.word() && cell < 4096, "Missing NWX cell");
    r.word();
    for (u32 i = 0; i < cell; ++i)
    {
        r.word();
        const u32 bytes = r.word();
        r.take(12);
        r.take(bytes);
    }
    require(r.word() == cell, "Bad NWX cell index");
    const u32 bytes = r.word();
    const int w = result.width = r.number(), h = result.height = r.number();
    const bool vertical = r.word() & 1;
    require(w > 0 && h > 0 && w <= 1024 && h <= 1024, "Invalid NWX dimensions");
    const int lines = vertical ? w : h, span = vertical ? h : w;
    const u8* data = r.take(bytes);
    require(bytes >= u32(lines*4), "Truncated NWX directory");
    result.pixels.resize(w*h);
    for (int i = 0; i < lines; ++i)
    {
        const u8* b = data + 4*i;
        u32 pos = b[0] | u32(b[1])<<8 | u32(b[2])<<16 | u32(b[3])<<24;
        require(pos >= u32(lines*4), "Invalid NWX line offset");
        for (int j = 0; j < span; )
        {
            require(pos < bytes, "Truncated NWX line");
            const int code = data[pos++], count = 1 + code/2;
            const int n = (code & 1) ? 1 : count;
            require(count <= span-j && u32(n) <= bytes-pos, "Bad NWX run");
            for (int k = 0; k < count; ++k, ++j)
                result.pixels[vertical ? (h-1-j)*w+i : i*w+j] = data[pos + (n == 1 ? 0 : k)];
            pos += n;
        }
    }
    if (mirror)
    {
        result.pivotX=-result.pivotX-w;
        for (int y=0;y<h;y++) std::reverse(result.pixels.begin()+y*w,result.pixels.begin()+(y+1)*w);
    }
    return result;
}
Sprite sprite(const std::string& directory,const std::string& file,int frame)
{
    Reader r(directory,file);
    return decodeSprite(r,file,frame);
}
std::vector<Sprite> spriteBank(const std::string& directory,const std::string& file,int count)
{
    Reader r(directory,file);
    std::vector<Sprite> bank;
    for (int i=0;i<count;i++) bank.push_back(decodeSprite(r,file,i));
    return bank;
}
// Chores use 16-bit pose indices interleaved with commands. Retain the
// shot marker so the visible muzzle frame coincides with the hitscan.
template<class Callback>
static void readChores(Reader& r,const std::string& file,std::vector<Sprite>& frames,Callback select,
                       std::map<int,Poses::Timing>* timings=nullptr)
{
    r.seek(28);
    r.seek(r.word());
    require(!std::memcmp(r.take(4),"CHOT",4),"Missing sequences in "+file);
    const int count=r.number();
    require(count>0 && count<=256,"Invalid chore count");
    r.word();
    std::map<int,int> decoded;
    for (int index=0;index<count;++index)
    {
        require(r.number()==index,"Invalid chore index");
        const int size=r.number();
        require(size>=28 && size<1048576,"Invalid chore length");
        r.take(8);
        const int fps=r.number();
        r.word();
        const u32 dirs=r.word(), words=r.word();
        const auto* data=r.take(size-28);
        require(dirs<=32 && (!dirs || words<=u32(size-28)/2/dirs),"Truncated chore");
        for (u32 d=0;d<dirs;++d)
        {
            auto* clip=select(index,d);
            if (!clip) continue;
            clip->fps=fps>0 && fps<=120 ? fps : 10;
            auto& track=clip->views[d];
            const auto* seq=data+2*d*words;
            for (u32 k=0;k<words;++k)
            {
                const int code=seq[2*k]+256*seq[2*k+1];
                if (code==0xffff || code==0xfffe) break;
                if (code>=0x8000)
                {
                    if (code==0xfffb && k+2<words && seq[2*k+4]==1)
                    {
                        if (clip->event<0) clip->event=int(track.size());
                        if (timings && !d) (*timings)[index].events.push_back(int(track.size()));
                    }
                    k+=2;
                    continue;
                }
                if (!decoded.count(code)) decoded.emplace(code,int(decoded.size()));
                track.push_back(decoded.at(code));
            }
        }
    }
    frames.resize(decoded.size());
    for (auto& entry:decoded) frames[entry.second]=decodeSprite(r,file,entry.first);
}

Poses weaponPoses(const std::string& directory,const std::string& file,const std::array<int,4>& chores)
{
    Reader r(directory,file);
    Poses poses;
    std::map<int,ActorBank::Clip> clips;
    for (int chore:chores) clips[chore];
    clips[11];
    clips[12];
    if (file=="IJRIFLE.NWX") { clips[20]; clips[21]; }
    std::map<int,Poses::Timing> timings;
    readChores(r,file,poses.frames,[&](int i,int d)->ActorBank::Clip* {
        return !d && clips.count(i) ? &clips.at(i) : nullptr;
    },&timings);
    require(!clips.at(chores[0]).views[0].empty(),"No rest pose in "+file);
    for (size_t j=0;j<chores.size();++j)
    {
        auto& track=poses.tracks[j];
        track=clips.at(chores[j]).views[0];
        poses.timing[j]=timings[chores[j]];
        poses.timing[j].fps=clips.at(chores[j]).fps;
        if (track.empty()) track=poses.tracks[0];
    }
    poses.tracks[Poses::Card]=clips.at(11).views[0];
    poses.tracks[Poses::Shadow]=clips.at(12).views[0];
    if (file=="IJRIFLE.NWX")
    {
        poses.tracks[Poses::Scope]=clips.at(20).views[0];
        poses.tracks[Poses::ScopeFire]=clips.at(21).views[0];
        require(!poses.tracks[Poses::Scope].empty() && !poses.tracks[Poses::ScopeFire].empty(),
                "Missing rifle scope frames");
    }
    return poses;
}

ActorBank actorPoses(const std::string& directory,const std::string& file)
{
    Reader r(directory,file);
    ActorBank bank;
    bank.melee=file=="TARAN.NWX";
    readChores(r,file,bank.frames,[&](int i,int)->ActorBank::Clip* {
        switch (i)
        {
            case 0: return &bank.clips[ActorBank::Idle];
            case 1: return &bank.clips[ActorBank::Walk];
            case 10: return &bank.clips[ActorBank::Shoot];
            case 20: return &bank.clips[bank.melee ? ActorBank::Die : ActorBank::Hurt];
            case 21: return bank.melee ? nullptr : &bank.clips[ActorBank::Die];
            default: return nullptr;
        }
    });
    const auto& idle=bank.clips[ActorBank::Idle].views[0];
    require(!idle.empty(),"No actor pose in "+file);
    for (auto& clip:bank.clips)
    {
        if (clip.views[0].empty()) clip.views[0]=idle;
        for (auto& track:clip.views) if (track.empty()) track=clip.views[0];
    }
    return bank;
}
}

#include <sstream>
#include <cctype>
#include <queue>

namespace TFE_Outlaws
{
namespace
{
using Row = std::vector<std::string>;
template<class F> void rows(const std::string& path, F visit)
{
    std::ifstream input(path);
    require(bool(input), "Missing "+path+" (prepare both discs with --disc1)");
    std::string line;
    Row row;
    while (std::getline(input,line))
    {
        row.clear();
        // LVT and OBT use ASCII tokens. Skip the locale and stream
        // allocations for the many short lines in a campaign level.
        size_t i=0;
        while (i<line.size())
        {
            while (i<line.size() && static_cast<unsigned char>(line[i])<=32) ++i;
            if (i==line.size() || line[i]=='#') break;
            const size_t start=i;
            while (i<line.size() && static_cast<unsigned char>(line[i])>32 && line[i]!='#')
            {
                if (line[i]>='a' && line[i]<='z') line[i]-='a'-'A';
                ++i;
            }
            row.emplace_back(line,start,i-start);
        }
        if (!row.empty()) visit(row);
    }
}
u32 hexId(const std::string& id) { return u32(std::stoul(id,nullptr,16)); }
float value(const std::string& field)
{
    const float f = std::stof(field);
    require(std::isfinite(f) && std::abs(f) < 1000000, "Invalid map number");
    return f;
}
}

std::vector<std::string> story(const std::string& directory)
{
    std::vector<std::string> names;
    rows(directory+"/story/OUTLAWS.RCS",[&](const Row& row) {
        if (row[0] != "LEVEL:") return;
        const auto& name = row.at(1);
        require(name.size() <= 16 && name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
                == std::string::npos,"Invalid story entry");
        names.push_back(name);
    });
    require(names.size()==9,"Incomplete story");
    return names;
}

Level mission(const std::string& directory, const std::string& name,int difficulty)
{
    const auto path = directory+"/story/"+name;
    Level map{};
    map.mission = name;
    const auto addTexture=[&](const std::string& file){
        Image img = readPCX(path,file);
        // Resample the rare non-power-of-two source to a repeatable GL texture.
        int w = 1, h = 1;
        while (w < img.width && w < 512) w *= 2;
        while (h < img.height && h < 512) h *= 2;
        if (w != img.width || h != img.height)
        {
            std::vector<u8> pixels(w*h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    pixels[y*w+x] = img.pixels[(y*img.height/h)*img.width+x*img.width/w];
            img.width = w; img.height = h; img.pixels.swap(pixels);
        }
        map.textures.push_back(std::move(img));
    };
    rows(path+"/WORLD.LVT",[&](const Row& r) {
        const auto& k = r.front();
        auto num = [&](int i){ return std::stoi(r.at(i)); };
        auto real = [&](int i){ return value(r.at(i)); };
        auto surface = [&](int i, bool plane = false) {
            const int index = std::max(0,num(i));
            require(size_t(index) < map.textures.size(),"Invalid texture number");
            return Surface{index,real(i+1),real(i+2),plane ? real(i+3) : 0};
        };
        if (k == "PALETTE:" || k == "CMAP:")
        {
            Image img = readPCX(path,r.at(1)+".PCX");
            require(img.width == 256 && img.height == 128,"Invalid light table");
            (k == "PALETTE:" ? map.palettes : map.colormaps).push_back(std::move(img));
        }
        else if (k == "PARALLAX") { map.parallaxU = real(1); map.parallaxV = real(2); }
        else if (k == "TEXTURE:")
        {
            addTexture("T"+std::to_string(map.textures.size())+".PCX");
        }
        else if (k == "SECTOR")
        {
            require(map.sectors.size() < 1024,"Too many sectors");
            map.sectors.emplace_back();
            map.sectors.back().id = hexId(r.at(1));
        }
        else if (!map.sectors.empty())
        {
            Sector& s = map.sectors.back();
            if (k == "AMBIENT") s.ambient = num(1);
            else if (k == "PALETTE") s.palette = num(1);
            else if (k == "CMAP") s.colormap = num(1);
            else if (k=="VELOCITY") { s.flowX=real(1); s.flowY=real(2); s.flowZ=real(3); }
            else if (k == "VADJOIN") s.verticalLink=num(1);
            else if (k == "GRAVITY") s.gravity = real(1);
            else if (k == "NAME" && r.size()>1) s.name = r[1];
            else if (k == "FLOOR" && r.at(1) == "Y") { s.floor = real(2); s.ground = surface(3,true); }
            else if (k == "CEILING") { s.ceiling = real(2); s.roof = surface(3,true); }
            else if (k == "FLAGS") s.flags = u32(std::stoul(r.at(1)));
            else if (k=="SLOPEDFLOOR" || k=="SLOPEDCEILING")
            {
                auto& slope=k=="SLOPEDFLOOR" ? s.lower : s.upper;
                slope.room=r.at(1)=="4294967295" ? -1 : num(1);
                slope.wall=r.at(2)=="4294967295" ? -1 : num(2);
                slope.angle=real(3);
            }
            else if (k == "X:") s.shape.vtx.push_back({real(1),real(3)});
            else if (k == "WALL:")
            {
                s.shape.edge.push_back({num(3),num(5)});
                Wall w{};
                w.id = hexId(r.at(1));
                w.mid = surface(7); w.top = surface(11); w.bottom = surface(15);
                w.next = num(23); w.mirror = num(25);
                w.alternate = num(27); w.alternateMirror = num(29);
                w.flags = u32(std::stoul(r.at(31)));
                if (r.size()>34) w.light=num(34);
                s.walls.push_back(w);
            }
        }
    });
    for (auto& s : map.sectors)
    {
        if (s.verticalLink>=0)
        {
            require(size_t(s.verticalLink)<map.sectors.size(),"Invalid water sector");
            auto& peer=map.sectors[s.verticalLink];
            require(peer.verticalLink==int(&s-map.sectors.data()) && ((peer.flags^s.flags)&128),
                    "Invalid water pair");
        }
        require(s.ambient >= 0 && s.ambient < 32 && size_t(s.palette)<map.palettes.size() &&
                size_t(s.colormap)<map.colormaps.size() && s.shape.vtx.size()>=3 &&
                s.shape.vtx.size()<=256 && s.walls.size()<=512,"Invalid map sector");
        for (size_t j = 0; j < s.walls.size(); ++j)
        {
            const auto& e = s.shape.edge[j];
            require(size_t(e.i0)<s.shape.vtx.size() && size_t(e.i1)<s.shape.vtx.size(),"Bad map edge");
            auto& w = s.walls[j];
            if (size_t(w.next)>=map.sectors.size() || size_t(w.mirror)>=map.sectors[w.next].walls.size())
                w.next = -1;
            if (size_t(w.alternate)>=map.sectors.size() ||
                size_t(w.alternateMirror)>=map.sectors[w.alternate].walls.size()) w.alternate = -1;
            if (w.alternate>=0 && (w.next<0 ||
                std::abs(map.sectors[w.alternate].floor-s.floor)<std::abs(map.sectors[w.next].floor-s.floor)))
            {
                std::swap(w.next,w.alternate);
                std::swap(w.mirror,w.alternateMirror);
            }
        }
        TFE_Polygon::computePolygonBounds(&s.shape);
        require(TFE_Polygon::computeTriangulation(&s.shape),"Invalid sector polygon");
    }
    for (auto& room:map.sectors)
    {
        for (auto* p:{&room.lower,&room.upper})
        {
            if (size_t(p->room)>=map.sectors.size()) continue;
            const auto& shape=map.sectors[p->room].shape;
            if (size_t(p->wall)>=shape.edge.size()) continue;
            const auto hinge=shape.edge[p->wall];
            const auto a=shape.vtx[hinge.i0], b=shape.vtx[hinge.i1];
            const float length=std::hypot(b.x-a.x,b.z-a.z);
            if (length<.001f || std::abs(p->angle)>=4096) continue;
            const float k=std::tan(p->angle*3.14159265f/8192)/length;
            p->dx=(b.z-a.z)*k;
            p->dz=(a.x-b.x)*k;
            p->origin=-(p->dx*a.x+p->dz*a.z);
        }
    }
    // Texture programs use zero-based instruction addresses, including RATE.
    // Allocate a separate reference per surface. Breaking one pane must not
    // change other windows that share its source texture.
    std::map<int,std::vector<Animation::Command>> programs;
    const size_t baseCount=map.textures.size();
    int key=-1;
    rows(path+"/ANIM.TXT",[&](const Row& row){
        const auto& op=row[0];
        if (op=="ANIM")
        {
            key=std::stoi(row.at(1));
            require(size_t(key)<baseCount,"Bad animation texture");
            return;
        }
        require(key>=0 && programs[key].size()<256,"Invalid ATX program");
        auto& code=programs[key];
        if (op=="FRAME")
        {
            require(row.at(1).find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.")==std::string::npos,"Bad animation frame");
            code.push_back({Animation::Frame,int(map.textures.size()),{}});
            addTexture(row[1]);
        }
        else if (op=="SOUND")
        {
            require(row.at(1).find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")==std::string::npos,"Bad animation sound");
            const auto wav=directory+"/story/"+row.at(1);
            loadMovementSound(wav);
            code.push_back({Animation::Sound,0,wav});
        }
        else if (op=="STOP") code.push_back({Animation::Stop,0,{}});
        else if (op=="GOTO") code.push_back({Animation::Goto,std::stoi(row.at(1)),{}});
        else if (op=="RATE") code.push_back({Animation::Rate,std::stoi(row.at(1)),{}});
        else require(false,"Unknown animation op");
    });
    for (size_t i=0;i<map.sectors.size();++i)
    {
        const auto bind=[&](Surface& surface,u32 wall){
            auto code=programs.find(surface.texture);
            if (code==programs.end()) return;
            Animation a{};
            a.sector=int(i);
            a.wall=wall;
            a.texture=a.frame=surface.texture;
            a.program=code->second;
            a.advance();
            surface.texture=int(map.textures.size()+map.animations.size());
            map.animations.push_back(std::move(a));
        };
        auto& s=map.sectors[i];
        bind(s.ground,0); bind(s.roof,0);
        for (auto& w:s.walls) { bind(w.mid,w.id); bind(w.top,w.id); bind(w.bottom,w.id); }
    }
    std::map<std::string,Definition> types;
    rows(path+"/ACTORS.TXT",[&](const Row& r){
        require(r.size()==8 && r[2].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.")==std::string::npos,"Invalid actor manifest");
        types[r[0]]={r[1],r[2],r[5],value(r[3]),int(value(r[4])),int(value(r[6])),int(value(r[7]))};
    });
    std::map<std::string,Definition> loot;
    rows(path+"/LOOT.TXT",[&](const Row& r){
        require(r.size()>=8 && r.size()<=12 && !(r.size()%2) && r[1]=="PICKUP" &&
            r[2].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.")==std::string::npos,"Invalid drop");
        Definition d={r[1],r[2],r[5],1,int(value(r[4])),int(value(r[6])),int(value(r[7]))};
        for (size_t j=8;j<r.size();j+=2) d.bonus.emplace_back(r[j],int(value(r[j+1])));
        loot[r[0]]=d;
        if (types.count(r[0])) types[r[0]]=d;
    });
    rows(path+"/PICKUPS.TXT",[&](const Row& r){
        require(r.size()==2 && loot.count(r[0]),"Invalid pickup message");
        auto& d=loot.at(r[0]);
        d.pickupMessage=std::stoi(r[1]);
        if (types.count(r[0])) types[r[0]].pickupMessage=d.pickupMessage;
    });
    rows(path+"/COMBAT.TXT",[&](const Row& r){
        require(r.size()==8 && types.count(r[0]),"Invalid combat profile");
        auto& d=types.at(r[0]);
        if (r[1]!="-")
        {
            require(loot.count(r[1]),"Missing drop "+r[1]);
            d.drop=r[1];
        }
        d.aggression=value(r[2]);
        d.delay=value(r[3]);
        d.damage=value(r[4]);
        for (size_t j=5;j<8;++j)
            require(r[j].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")==std::string::npos,
                    "Invalid sound name");
        d.shot=r[5]; d.hurt=r[6]; d.death=r[7];
    });
    const u32 difficultyMask[]={0x10000000u,0x20000000u,0x80000000u};
    require(difficulty>=0 && difficulty<3,"Invalid difficulty");
    std::vector<Placement> enemies;
    rows(path+"/OBJECTS.OBT",[&](const Row& r){
        if (r.front() != "NAME:") return;
        const auto& actor = r.at(1);
        const bool player = actor == "PLAYER";
        if (!player && (!types.count(actor) || !(std::stoul(r.at(20))&difficultyMask[difficulty]))) return;
        const auto id = hexId(r.at(5));
        for (size_t i = 0; i < map.sectors.size(); ++i)
        {
            auto& s = map.sectors[i];
            if (s.id != id) continue;
            Camera p{value(r.at(7)),0,value(r.at(11)),value(r.at(15)),0};
            p.y=s.groundY(p.x,p.z);
            if (player && TFE_Polygon::pointInsidePolygon(&s.shape,{p.x,p.z}))
            {
                map.start = int(i);
                p.y += 5.5f;
                map.spawn = p;
            }
            else if (!player)
            {
                p.y=value(r.at(9));
                const auto& d=types.at(actor);
                if (d.kind=="BOSS" && (d.anim=="SANCHEZ.NWX" || d.anim=="TWOFEATH.NWX"))
                {
                    // Alternative sites belong to one opponent.
                    auto active=std::find_if(enemies.begin(),enemies.end(),[&](const Placement& old){
                        return old.definition.anim==d.anim;
                    });
                    if (active!=enemies.end()) continue;
                }
                enemies.push_back({actor,id,p,d});
            }
        }
    });
    require(map.start>=0,"No valid player in "+name);
    // Reserve inactive slots up front so drops have stable save IDs and
    // renderer objects even when several enemies die in one explosion.
    const size_t placed=enemies.size();
    for (size_t i=0;i<placed;i++)
    {
        const auto drop=enemies[i].definition.drop;
        if (drop.empty()) continue;
        enemies[i].dropIndex=int(enemies.size());
        Placement item{drop,enemies[i].sectorId,enemies[i].position,loot.at(drop)};
        item.dormant=true;
        enemies.push_back(std::move(item));
    }
    map.objects=std::move(enemies);
    std::printf("%s: %zu sectors, %zu objects, start %d\n",name.c_str(),map.sectors.size(),map.objects.size(),map.start);
    return map;
}
}

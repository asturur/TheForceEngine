// Read the flat GALLERY subset of the original CD 2 binary formats.
// All numbers in LVB and OBB are little endian and may be unaligned.
#include "gallery.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace Gallery
{
namespace
{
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
    Image image{w, h, std::vector<u8>(w*h), {}};
    for (int p = 0; p < stride*h; )
    {
        const u8 code = r.byte();
        const int n = code >= 192 ? code & 63 : 1;
        const u8 value = code >= 192 ? r.byte() : code;
        require(n && p+n <= stride*h, "Invalid PCX run");
        for (int j = 0; j < n; ++j, ++p)
            if (p%stride < w) image.pixels[p/stride*w + p%stride] = value;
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

namespace Gallery
{
// Gallery uses single-piece frames. Decode just the requested cell, retaining
// the authored origin and the palette indices for lighting and transparency.
Sprite sprite(const std::string& directory, const std::string& file, int frame)
{
    Reader r(directory, file);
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
    require(!(r.word() & 256), "Mirrored NWX frame");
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
    return result;
}
}

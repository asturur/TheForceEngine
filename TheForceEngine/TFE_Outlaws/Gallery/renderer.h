#pragma once
#include "gallery.h"
#include <map>
#include <tuple>

namespace Gallery
{
struct Vertex { float x, y, z, u, v; };
struct Batch
{
    std::vector<Vertex> vertices;
    unsigned texture = 0;
};

class Renderer
{
    // One static batch per combination of image, palette, colormap, shade and mask.
    using Material = std::tuple<int, int, int, int, bool>;
    std::map<Material, Batch> world;
    Batch sky;
    Material skyMaterial{};
    static void upload(const Level& level, const Material& material, Batch& batch);
    static void draw(const Batch& batch);

public:
    explicit Renderer(const Level& level);
    void initialize(const Level& level);
    void render(const Camera& eye, int width, int height) const;
};
}

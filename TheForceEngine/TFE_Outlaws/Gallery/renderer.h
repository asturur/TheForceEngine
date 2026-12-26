#pragma once
#include "game.h"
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
    std::vector<Batch> actors, attacks, weapons;
    int equipped = -1;
    Camera builtAt{};
    int builtRoom = -1;
    void geometry(const Level& level, const Camera& camera, int room);
    void overlay(const Game& game);
    static void uploadSprite(const Level& level, const Sprite& art, Batch& batch);
    Material skyMaterial{};
    static void upload(const Level& level, const Material& material, Batch& batch);
    static void draw(const Batch& batch);

public:
    explicit Renderer(const Level& level);
    void initialize(const Level& level);
    void release();
    void play(Game& game, int width, int height);
    void render(const Camera& eye, int width, int height) const;
};
}

#include "renderer.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace
{
using namespace Gallery;

void capture(const char* path, int width, int height)
{
    std::vector<u8> pixels(width*height*4);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("GL readback failed");
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << width << " " << height << "\n255\n";
    for (int y = height-1; y >= 0; --y)
        for (int x = 0; x < width; ++x)
            out.write(reinterpret_cast<char*>(&pixels[(y*width+x)*4]), 3);
    out.close();
    if (!out) throw std::runtime_error("Cannot save capture");
}

bool update(Camera& eye, const Camera& spawn, SDL_GameController* pad, float dt)
{
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
        if (event.type == SDL_QUIT) return false;
        if (event.type == SDL_KEYDOWN)
        {
            if (event.key.keysym.sym == SDLK_ESCAPE) return false;
            if (event.key.keysym.sym == SDLK_r) eye = spawn;
        }
        if (event.type == SDL_CONTROLLERBUTTONDOWN)
        {
            if (event.cbutton.button == SDL_CONTROLLER_BUTTON_BACK) return false;
            if (event.cbutton.button == SDL_CONTROLLER_BUTTON_START) eye = spawn;
        }
    }
    const Uint8* key = SDL_GetKeyboardState(nullptr);
    auto stick = [pad](SDL_GameControllerAxis axis) {
        const float v = pad ? SDL_GameControllerGetAxis(pad, axis)/32768.f : 0.f;
        return std::abs(v) > .18f ? v : 0.f;
    };
    eye.yaw += dt*90*(key[SDL_SCANCODE_RIGHT]-key[SDL_SCANCODE_LEFT]+stick(SDL_CONTROLLER_AXIS_RIGHTX));
    eye.pitch += dt*80*(key[SDL_SCANCODE_UP]-key[SDL_SCANCODE_DOWN]-stick(SDL_CONTROLLER_AXIS_RIGHTY));
    eye.pitch = std::max(-85.f, std::min(85.f, eye.pitch));
    const float a = eye.yaw*0.017453293f;
    const float forward = key[SDL_SCANCODE_W]-key[SDL_SCANCODE_S]-stick(SDL_CONTROLLER_AXIS_LEFTY);
    const float right = key[SDL_SCANCODE_D]-key[SDL_SCANCODE_A]+stick(SDL_CONTROLLER_AXIS_LEFTX);
    const float up = key[SDL_SCANCODE_E]-key[SDL_SCANCODE_Q]+stick(SDL_CONTROLLER_AXIS_TRIGGERRIGHT)
                   - stick(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
    const float speed = dt*(key[SDL_SCANCODE_LSHIFT] ? 35.f : 13.f);
    eye.x += speed*(std::sin(a)*forward + std::cos(a)*right);
    eye.z += speed*(std::cos(a)*forward - std::sin(a)*right);
    eye.y += speed*up;
    return true;
}

float coordinate(const char* arg)
{
    size_t end;
    const float value = std::stof(arg, &end);
    if (arg[end] || !std::isfinite(value) || std::abs(value) > 100000)
        throw std::runtime_error("Bad camera coordinate");
    return value;
}

void run(int argc, char** argv)
{
    const char* usage = "outlaws-gallery DATA [--check | --capture FILE.ppm] [--camera X Y Z YAW PITCH]";
    if (argc < 2) throw std::runtime_error(usage);
    const Level level = load(argv[1]);
    Camera eye = level.spawn;
    bool check = false;
    const char* output = nullptr;
    for (int i = 2; i < argc; ++i)
    {
        const std::string option = argv[i];
        if (option == "--check") check = true;
        else if (option == "--capture" && i+1 < argc) output = argv[++i];
        else if (option == "--camera" && i+5 < argc)
        {
            eye = {coordinate(argv[i+1]), coordinate(argv[i+2]), coordinate(argv[i+3]),
                   coordinate(argv[i+4]), coordinate(argv[i+5])};
            i += 5;
        }
        else throw std::runtime_error(usage);
    }
    if (check && output) throw std::runtime_error(usage);
    Renderer renderer(level);
    if (check) return;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0)
        throw std::runtime_error(SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
#ifdef TFE_PINEDRA
    const int width = 800, height = 600;
    const Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN;
#else
    const int width = 960, height = 720;
    const Uint32 flags = SDL_WINDOW_OPENGL | (output ? SDL_WINDOW_HIDDEN : 0);
#endif
    SDL_Window* window = SDL_CreateWindow("Outlaws | Gallery", SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED, width, height, flags);
    if (!window) throw std::runtime_error(SDL_GetError());
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (!context) throw std::runtime_error(SDL_GetError());
    SDL_GL_SetSwapInterval(1);
    renderer.initialize(level);
    SDL_GameController* pad = nullptr;
    for (int i = 0; !output && !pad && i < SDL_NumJoysticks(); ++i)
        if (SDL_IsGameController(i)) pad = SDL_GameControllerOpen(i);
    Uint32 last = SDL_GetTicks();
    for (;;)
    {
        int w, h;
        SDL_GL_GetDrawableSize(window, &w, &h);
        if (w <= 0 || h <= 0) throw std::runtime_error("No framebuffer");
        renderer.render(eye, w, h);
        if (output)
        {
            capture(output, w, h);
            break;
        }
        SDL_GL_SwapWindow(window);
        const Uint32 now = SDL_GetTicks();
        if (!update(eye, level.spawn, pad, std::min(now-last, Uint32(100))*.001f)) break;
        last = now;
    }
    if (pad) SDL_GameControllerClose(pad);
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
}
}

int main(int argc, char** argv)
{
    try
    {
        run(argc, argv);
        SDL_Quit();
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "Gallery: %s\n", e.what());
        SDL_Quit();
        return 1;
    }
}

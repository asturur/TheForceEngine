#pragma once
#include <SDL.h>
#include <array>
#include <string>
#include <vector>

namespace Gallery
{
enum Effect { Shot, Reload, Empty, Jump, Land, Switch, Lift, Stop, Shotgun, Rifle, Shell, Cartridge, Death, Miss, EffectCount };

// One voice per effect. All conversion happens before the first tick.
class Effects
{
public:
    ~Effects();
    void load(const std::string& directory);
    void open();
    void play(unsigned mask, bool pause);

private:
    struct Voice
    {
        std::vector<Uint8> pcm;
        int remaining = 0;
    };
    SDL_AudioDeviceID device = 0;
    std::array<Voice, EffectCount> voices;
    static void mix(void* opaque, Uint8* stream, int length);
};
}

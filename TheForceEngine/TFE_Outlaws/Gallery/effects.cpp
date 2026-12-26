#include "effects.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace Gallery
{
Effects::~Effects()
{
    if (device) SDL_CloseAudioDevice(device);
}

void Effects::load(const std::string& directory)
{
    const char* names[] = {"PISTOL", "PRELOAD", "PISTOUT", "JAJUMP", "LANDLITE", "UNLOCK", "COOL2", "HVYSTOP",
                           "SINGLE", "RIFLE", "SRELOAD", "RRELOAD", "JADIE", "RICOCHET"};
    for (int i = 0; i < EffectCount; ++i)
    {
        SDL_AudioSpec format{};
        Uint8* raw = nullptr;
        Uint32 size = 0;
        const std::string path = directory+"/"+names[i]+".WAV";
        if (!SDL_LoadWAV(path.c_str(),&format,&raw,&size))
            throw std::runtime_error(path+": "+SDL_GetError());
        std::unique_ptr<Uint8,decltype(&SDL_FreeWAV)> data(raw,SDL_FreeWAV);
        SDL_AudioCVT cvt{};
        if (!size || size > 1024*1024 || format.channels != 1 ||
            (format.freq != 11025 && format.freq != 22050) ||
            SDL_BuildAudioCVT(&cvt,format.format,format.channels,format.freq,AUDIO_S16SYS,2,48000) < 0)
            throw std::runtime_error("Unsupported Gallery effect: "+path);
        auto& pcm = voices[i].pcm;
        pcm.resize(size*cvt.len_mult);
        std::memcpy(pcm.data(),raw,size);
        cvt.buf = pcm.data();
        cvt.len = int(size);
        if (SDL_ConvertAudio(&cvt) < 0) throw std::runtime_error(SDL_GetError());
        pcm.resize(cvt.len_cvt);
        pcm.shrink_to_fit();
    }
}

void Effects::open()
{
    SDL_AudioSpec spec{};
    spec.freq = 48000;
    spec.channels = 2;
    spec.format = AUDIO_S16SYS;
    spec.samples = 512;
    spec.callback = mix;
    spec.userdata = this;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0)
        device = SDL_OpenAudioDevice(nullptr,0,&spec,nullptr,0);
    if (!device) std::fprintf(stderr,"Gallery audio unavailable: %s\n",SDL_GetError());
    else SDL_PauseAudioDevice(device,0);
}

void Effects::play(unsigned mask, bool pause)
{
    if (!device) return;
    if (pause != (SDL_GetAudioDeviceStatus(device) == SDL_AUDIO_PAUSED))
        SDL_PauseAudioDevice(device,pause);
    if (!mask) return;
    SDL_LockAudioDevice(device);
    for (int i = 0; i < EffectCount; ++i)
        if (mask & (1u<<i)) voices[i].remaining = int(voices[i].pcm.size());
    SDL_UnlockAudioDevice(device);
}

void Effects::mix(void* opaque, Uint8* stream, int length)
{
    auto& effects = *static_cast<Effects*>(opaque);
    std::memset(stream,0,length);
    for (auto& voice : effects.voices)
    {
        const int n = std::min(length,voice.remaining);
        if (!n) continue;
        const auto* start = voice.pcm.data() + voice.pcm.size() - voice.remaining;
        SDL_MixAudioFormat(stream,start,AUDIO_S16SYS,n,SDL_MIX_MAXVOLUME/2);
        voice.remaining -= n;
    }
}
}

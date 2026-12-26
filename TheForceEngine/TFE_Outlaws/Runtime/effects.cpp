#include "effects.h"
#include <TFE_Audio/audioSystem.h>
#include <TFE_Audio/audioRate.h>
#include <SDL.h>
#include <array>
#include <map>
#include <vector>
#include <memory>
#include <stdexcept>

namespace TFE_Outlaws
{
namespace
{
struct Clip
{
    SoundBuffer sound{};
    std::vector<u8> data;
};
std::array<Clip,EffectCount> clips;
std::map<std::string,Clip> movements;
bool decode(Clip& clip,const std::string& path)
{
    SDL_AudioSpec spec{};
    u8* raw=nullptr;
    u32 length=0;
    if (!SDL_LoadWAV(path.c_str(),&spec,&raw,&length))
        return false;
    std::unique_ptr<u8,decltype(&SDL_FreeWAV)> holder(raw,SDL_FreeWAV);
    SDL_AudioCVT cvt{};
    if (SDL_BuildAudioCVT(&cvt,spec.format,spec.channels,spec.freq,AUDIO_F32SYS,1,TFE_AUDIO_RATE)<0)
        return false;
    clip.data.resize(size_t(length)*cvt.len_mult);
    memcpy(clip.data.data(),raw,length);
    cvt.buf=clip.data.data();
    cvt.len=length;
    if (cvt.needed && SDL_ConvertAudio(&cvt)<0) return false;
    clip.sound.type=SOUND_DATA_FLOAT;
    clip.sound.data=clip.data.data();
    clip.sound.sampleRate=TFE_AUDIO_RATE;
    clip.sound.size=(cvt.needed ? cvt.len_cvt : length)/sizeof(float);
    return true;
}
}
void loadMovementSound(const std::string& path)
{
    if (!movements.count(path)) decode(movements[path],path);
}
bool playMovementSound(const std::string& path,float gain)
{
    auto it=movements.find(path);
    if (it==movements.end() || !it->second.sound.size) return false;
    if (gain>0) TFE_Audio::playOneShot(SOUND_2D,gain,&it->second.sound,false);
    return true;
}
void loadEffects(const std::string& directory)
{
    const char* names[]={"PISTOL","PRELOAD","PISTOUT","JAJUMP","LANDLITE","UNLOCK","COOL2",
                         "HVYSTOP","SINGLE","RIFLE","SRELOAD","RRELOAD","JADIE","RICOCHET","DOUBLE","SAWED","GATLSHOT","JAB","THROW","EXPLODE","CONNECT"};
    static_assert(sizeof(names)/sizeof(*names)==EffectCount,"Missing effect name");
    for (int i=0;i<EffectCount;i++)
    {
        if (!decode(clips[i],directory+"/"+names[i]+".WAV")) throw std::runtime_error(SDL_GetError());
    }
}
void playEffects(unsigned mask)
{
    for (unsigned i=0;i<EffectCount;i++) if (mask&(1u<<i))
        TFE_Audio::playOneShot(SOUND_2D,.65f,&clips[i].sound,false);
}
}

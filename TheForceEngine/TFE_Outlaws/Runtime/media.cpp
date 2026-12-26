#include "media.h"
#include <TFE_Audio/audioSystem.h>
#include <TFE_Audio/audioRate.h>
#include <TFE_Game/reticle.h>
#include <TFE_Jedi/Renderer/virtualFramebuffer.h>
#include <TFE_Settings/settings.h>
#include <TFE_System/system.h>
#include "PinedraGpu.h"
#define MINIZ_HEADER_FILE_ONLY
#include <TFE_Archive/zip/miniz.h>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <cstdio>
#include <vector>
#include <sstream>

namespace TFE_Outlaws
{
namespace Media
{
namespace
{
// Keep disk I/O and decompression off the real-time mixer.
static_assert(TFE_AUDIO_RATE==48000,"Prepared media uses 48 kHz stereo");
constexpr u32 capacity=65536;
s16 samples[capacity][2];
std::atomic<u32> head{0},tail{0};
std::atomic<float> gain{1};
std::vector<std::string> playlist;
size_t track=0;
FILE* audio=nullptr;
FILE* video=nullptr;
u32 frameCount,rate,current;
float clock;
std::vector<u8> compressed;
u8 decoded[640*480+1024];

void mix(f32* stereo,u32 frames,f32 volume)
{
    const u32 start=tail.load(std::memory_order_relaxed);
    const u32 count=std::min(frames,head.load(std::memory_order_acquire)-start);
    const float scale=gain.load(std::memory_order_relaxed)*volume/32768.f;
    for (u32 i=0;i<count;i++)
    {
        const auto& p=samples[(start+i)%capacity];
        stereo[2*i]+=p[0]*scale;
        stereo[2*i+1]+=p[1]*scale;
    }
    tail.store(start+count,std::memory_order_release);
}
void startAudio()
{
    if (!audio) return;
    pump();
    TFE_Audio::setDirectCallback(mix);
}
}
void pump()
{
    if (!audio) return;
    gain.store(video ? 1.f : TFE_Settings::getSoundSettings()->musicVolume*.7f,std::memory_order_relaxed);
    const u32 pos=head.load(std::memory_order_relaxed);
    const u32 room=capacity-(pos-tail.load(std::memory_order_acquire));
    if (room<4096) return;
    const u32 wanted=std::min(room,capacity-pos%capacity);
    const u32 read=fread(samples[pos%capacity],4,wanted,audio);
    head.store(pos+read,std::memory_order_release);
    if (read<wanted)
    {
        fclose(audio);
        audio=nullptr;
        if (!playlist.empty())
        {
            track=(track+1)%playlist.size();
            audio=fopen(playlist[track].c_str(),"rb");
        }
    }
}
bool playing() { return video!=nullptr; }
void stop()
{
    TFE_Audio::setDirectCallback(nullptr);
    if (video) fclose(video);
    if (audio) fclose(audio);
    video=audio=nullptr;
    playlist.clear();
    head=tail=0;
}
void music(const std::string& root,const std::string& level)
{
    stop();
    std::ifstream input(root+"/story/"+level+"/WORLD.MSC");
    std::string line,command,disc;
    int number;
    while (std::getline(input,line))
    {
        for (auto& ch:line) ch=std::toupper((unsigned char)ch);
        std::istringstream row(line);
        if (!(row>>command>>disc>>number) || command!="CD_TRACK" ||
            (disc!="OUTLAWS_1" && disc!="OUTLAWS_2") || number<2 || number>99) continue;
        auto file=root+"/media/"+disc+"_"+std::to_string(number)+".pcm";
        if (FILE* f=fopen(file.c_str(),"rb"))
        {
            fclose(f);
            playlist.push_back(file);
        }
    }
    if (playlist.empty()) return;
    track=0;
    audio=fopen(playlist.front().c_str(),"rb");
    startAudio();
    TFE_System::logWrite(LOG_MSG,"Outlaws","Streaming %zu local CD tracks",playlist.size());
}
bool movie(const std::string& root,const std::string& stem)
{
    if (stem.empty() || stem.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=std::string::npos) return false;
    const auto path=root+"/media/"+stem;
    FILE* file=fopen((path+".olv").c_str(),"rb");
    if (!file) return false;
    u32 h[3];
    if (fread(h,4,3,file)!=3 || h[0]!=0x31564c4f || !h[1] || h[1]>100000 || !h[2] || h[2]>60)
    {
        fclose(file);
        return false;
    }
    stop();
    video=file;
    frameCount=h[1];
    rate=h[2];
    current=0;
    clock=0;
    PinedraGpu::reset();
    reticle_enable(false);
    TFE_Jedi::vfb_setResolution(640,480);
    audio=fopen((path+".pcm").c_str(),"rb");
    startAudio();
    TFE_System::logWrite(LOG_MSG,"Outlaws","Movie %s, %u frames",stem.c_str(),frameCount);
    return true;
}
bool frame(float elapsed)
{
    if (!video) return false;
    pump();
    if (current) clock+=elapsed;
    const u32 target=u32(clock*rate);
    if (target>=frameCount) return false;
    if (target<current) return true;
    while (current<=target)
    {
        u32 bytes;
        if (fread(&bytes,4,1,video)!=1 || bytes==0 || bytes>sizeof(decoded)*2) return false;
        compressed.resize(bytes);
        if (fread(compressed.data(),1,bytes,video)!=bytes) return false;
        ++current;
    }
    if (tinfl_decompress_mem_to_mem(decoded,sizeof(decoded),compressed.data(),compressed.size(),
        TINFL_FLAG_PARSE_ZLIB_HEADER)!=sizeof(decoded)) return false;
    u32 palette[256];
    const u8* b=decoded+640*480;
    for (int i=0;i<256;i++,b+=4) palette[i]=0xff000000u|b[2]|(b[1]<<8)|(b[0]<<16);
    TFE_Jedi::vfb_setPalette(palette);
    memcpy(TFE_Jedi::vfb_getCpuBuffer(),decoded,640*480);
    TFE_Jedi::vfb_swap();
    return true;
}
}
}

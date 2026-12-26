#ifdef TFE_OUTLAWS
#include "outlawsMain.h"
#include "Runtime/world.h"
#include "Runtime/media.h"
#include <fstream>
#include <sstream>
#include <cctype>
#include "Runtime/effects.h"
#include <TFE_Audio/audioSystem.h>
#include <TFE_Game/reticle.h>
#include <TFE_FileSystem/memorystream.h>
#include <TFE_Ui/ui.h>
#include "PinedraVideo.h"
#include <TFE_Settings/settings.h>
#include <TFE_Input/inputMapping.h>
#include <TFE_Input/input.h>
#include <TFE_System/system.h>
#include <TFE_Jedi/Renderer/jediRenderer.h>
#include <TFE_Jedi/Task/task.h>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>

namespace TFE_Outlaws
{
namespace
{
using namespace TFE_Input;
Level level;
std::unique_ptr<Game> game;
std::vector<std::string> route;
std::string root;
size_t chapter;
std::vector<std::string> movies;
bool credits=false;
bool suspended,checking,hud=true;
int checkFrame,difficulty=1,menuRow=0,menuDifficulty=1;
size_t menuChapter=0;
const char* difficulties[]={"Good","Bad","Ugly"};
float accumulator;

void enter(size_t index,bool carry=false)
{
    auto previous=std::move(game);
    if (previous) closeWorld();
    chapter=index;
    credits=false;
    level=index==0 ? load(root) : mission(root,route.at(index-1),difficulty);

    game.reset(new Game(level,root));
    if (carry && previous && index>1 && level.mission!="RANCH")
    {
        game->owned=previous->owned;
        for (int i=0;i<WeaponCount;i++)
        {
            game->guns[i].loaded=previous->guns[i].loaded;
            game->guns[i].saved=previous->guns[i].saved;
        }
        game->guns[previous->gun].loaded=previous->rounds;
        game->guns[previous->gun].saved=previous->reserve;
        game->gun=-1;
        game->select(previous->gun);
    }
    openWorld(*game);
    accumulator=0;
    if (!checking && chapter) Media::music(root,level.mission);
    TFE_System::logWrite(LOG_MSG,"Outlaws","Loaded %s with %zu rooms and %zu actors",
        index ? level.mission.c_str() : "Gallery",level.sectors.size(),game->targets.size());
}
bool pressed(InputAction a) { return inputMapping_getActionState(a)==STATE_PRESSED; }
bool down(InputAction a) { return inputMapping_getActionState(a)!=STATE_UP; }
void pauseMenu()
{
    const int vertical=(buttonPressed(CONTROLLER_BUTTON_DPAD_DOWN)||keyPressed(KEY_DOWN))-
                       (buttonPressed(CONTROLLER_BUTTON_DPAD_UP)||keyPressed(KEY_UP));
    const int horizontal=(buttonPressed(CONTROLLER_BUTTON_DPAD_RIGHT)||keyPressed(KEY_RIGHT))-
                         (buttonPressed(CONTROLLER_BUTTON_DPAD_LEFT)||keyPressed(KEY_LEFT));
    menuRow=(menuRow+vertical+5)%5;
    if (menuRow==2) menuChapter=(int(menuChapter)+horizontal+int(route.size())+1)%(route.size()+1);
    if (menuRow==3) menuDifficulty=(menuDifficulty+horizontal+3)%3;
    if (buttonPressed(CONTROLLER_BUTTON_B)) game->paused=false;
    const bool choose=buttonPressed(CONTROLLER_BUTTON_A)||keyPressed(KEY_RETURN);
    if (choose)
    {
        if (menuRow==0) game->paused=false;
        if (menuRow==1) enter(chapter);
        if (menuRow==4) { difficulty=menuDifficulty; enter(menuChapter); }
    }
    if (!game->paused) { TFE_Audio::resume(); reticle_enable(true); return; }
    ImVec2 size=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({size.x*.5f,size.y*.5f},ImGuiCond_Always,{.5f,.5f});
    ImGui::SetNextWindowSize({340,243});
    ImGui::SetNextWindowBgAlpha(.94f);
    ImGui::Begin("Outlaws pause",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs);
    ImGui::SetWindowFontScale(1.25f);
    ImGui::TextColored({1.f,.78f,.42f,1.f},"OUTLAWS    /    %s",chapter ? level.mission.c_str() : "GALLERY");
    ImGui::Separator();
    std::string items[]={"Resume","Restart mission",
        std::string("Mission       < ")+(menuChapter ? route[menuChapter-1] : "Gallery")+" >",
        std::string("Difficulty    < ")+difficulties[menuDifficulty]+" >","Start selected mission"};
    for (int i=0;i<5;i++)
        ImGui::TextColored(i==menuRow ? ImVec4(1,.8f,.45f,1) : ImVec4(.85f,.85f,.85f,1),
                           "%s %s",menuRow==i ? ">" : " ",items[i].c_str());
    ImGui::Separator();
    ImGui::SetWindowFontScale(1.f);
    ImGui::TextUnformatted("D-pad / arrows   A / Enter to choose");
    ImGui::TextUnformatted("Back / Alt+F1    TFE settings and saves");
    ImGui::End();
}
void overlay()
{
    auto* list=ImGui::GetBackgroundDrawList();
    const auto size=ImGui::GetIO().DisplaySize;
    const int scale=PinedraVideo::hudScale(TFE_Settings::getGraphicsSettings()->hudPixelScale,size.x,size.y);
    const float font=11.f*scale;
    auto text=[&](float x,float y,const char* label){
        list->AddText(ImGui::GetFont(),font,{x+scale,y+scale},IM_COL32(0,0,0,255),label);
        list->AddText(ImGui::GetFont(),font,{x,y},IM_COL32(255,230,174,255),label);
    };
    if (hud)
    {
        char label[80];
        snprintf(label,sizeof(label),"%d HP",game->life);
        text(42*scale,size.y-font-6*scale,label);
        const char* guns[]={"PISTOL","RIFLE","SHOTGUN","DOUBLE","SAWED OFF","DYNAMITE","KNIFE","GATLING","FISTS"};
        snprintf(label,sizeof(label),"%s  %d / %d",guns[game->gun],game->rounds,game->reserve);
        text(size.x-106*scale,size.y-font-6*scale,label);
        if (game->script.timeout>0) text(6*scale,6*scale,game->script.message.c_str());
    }
    if (game->bagOpen)
    {
        static const std::pair<int,const char*> items[]={
            {80,"Badge"},{81,"Doctor bag"},{84,"Rifle scope"},{100,"Iron key"},{101,"Brass key"},
            {102,"Steel key"},{103,"Square key A"},{104,"Square key B"},{105,"Square key C"},
            {106,"Square key D"},{107,"Square key E"},{108,"Round key"},{109,"Ink"},
            {110,"Shovel"},{111,"Crowbar"},{112,"Gear"},{117,"Gold bar"},{118,"Gold sack"}};
        int count=0;
        const auto& bag=game->script.inventory;
        for (auto item:items) count+=bag.count(item.first) && bag.at(item.first)>0;
        const float row=font*1.25f;
        list->AddRectFilled({3.f*scale,21.f*scale},{121.f*scale,28.f*scale+row*(1+count)},IM_COL32(22,14,9,218));
        text(8*scale,24*scale,count ? "INVENTORY" : "INVENTORY EMPTY");
        float y=24*scale;
        for (auto item:items)
        {
            if (!bag.count(item.first) || bag.at(item.first)<=0) continue;
            char label[48];
            snprintf(label,sizeof(label),"%s  x%d",item.second,bag.at(item.first));
            text(8*scale,y+=row,label);
        }
    }
    const char* status=!game->life ? "USE TO RESTART" : game->finished ? "MISSION COMPLETE" :
                       game->paused ? "PAUSED" : nullptr;
    if (status) text(size.x*.5f-strlen(status)*font*.25f,size.y*.35f,status);
    if (game->scoped && !game->mapVisible)
    {
        ImVec2 center{size.x*.5f,size.y*.5f};
        const float radius=size.y*.44f;
        const auto color=IM_COL32(20,14,9,230);
        list->AddCircle(center,radius,color,64,5);
        list->AddLine({center.x-radius,center.y},{center.x+radius,center.y},color,1.5f);
        list->AddLine({center.x,center.y-radius},{center.x,center.y+radius},color,1.5f);
    }
    if (game->mapVisible)
    {
        const auto point=[&](Vec2f p){return ImVec2(size.x*.5f+game->mapZoom*(p.x-game->eye.x),size.y*.5f-game->mapZoom*(p.z-game->eye.z));};
        list->AddRectFilled({0,0},size,IM_COL32(18,12,8,190));
        list->PushClipRect({0,0},size);
        for (const auto& room:level.sectors)
            for (size_t j=0;j<room.walls.size();j++)
            {
                if (room.walls[j].next>=0 && !(room.walls[j].flags&0x800)) continue;
                auto edge=room.shape.edge[j];
                list->AddLine(point(room.shape.vtx[edge.i0]),point(room.shape.vtx[edge.i1]),IM_COL32(204,171,103,230));
            }
        const float angle=game->eye.yaw*.017453293f;
        list->AddLine({size.x*.5f,size.y*.5f},{size.x*.5f+12*std::sin(angle),size.y*.5f-12*std::cos(angle)},
                      IM_COL32(255,255,255,255),3);
        list->PopClipRect();
    }
}
Input controls()
{
    Input in;
    in.forward=down(IADF_FORWARD)-down(IADF_BACKWARD)+inputMapping_getAnalogAxis(AA_MOVE);
    in.right=down(IADF_STRAFE_RT)-down(IADF_STRAFE_LT)+inputMapping_getAnalogAxis(AA_STRAFE);
    in.turn=down(IADF_TURN_RT)-down(IADF_TURN_LT)+inputMapping_getAnalogAxis(AA_LOOK_HORZ);
    in.look=down(IADF_LOOK_UP)-down(IADF_LOOK_DN)+inputMapping_getAnalogAxis(AA_LOOK_VERT);
    in.run=down(IADF_RUN);
    in.crouch=down(IADF_CROUCH);
    in.jump=down(IADF_JUMP);
    in.fire=down(IADF_PRIMARY_FIRE);
    in.alternate=down(IADF_SECONDARY_FIRE);
    in.reload=down(IADF_GAS_MASK_TOGGLE)||keyDown(KEY_R);
    if (pressed(IADF_HEAD_LAMP_TOGGLE)) game->bagOpen=!game->bagOpen;
    if (pressed(IADF_NIGHT_VISION_TOG))
    {
        if (game->gun!=LongRifle) game->script.notify("SELECT THE RIFLE");
        else if (!game->script.inventory[84]) game->script.notify("SCOPE REQUIRED");
        else game->scoped=!game->scoped;
    }
    if (game->mapVisible)
    {
        if (pressed(IADF_MAP_ZOOM_IN)) game->mapZoom=std::min(16.f,game->mapZoom*1.5f);
        if (pressed(IADF_MAP_ZOOM_OUT)) game->mapZoom=std::max(.25f,game->mapZoom/1.5f);
    }
    in.use=down(IADF_USE);
    if (pressed(IADF_CYCLEWPN_NEXT)) game->cycle(1);
    if (pressed(IADF_CYCLEWPN_PREV)) game->cycle(-1);
    const int slots[]={Fists,Pistol,LongRifle,SingleBarrel,DoubleBarrel,SawedOff,Dynamite,Knife,Gatling};
    for (int i=0;i<WeaponCount;i++) if (pressed(InputAction(IADF_WEAPON_1+i))) game->select(slots[i]);
    s32 dx=0,dy=0;
    getMouseMove(&dx,&dy);
    const float rate=game->scoped ? .4f : 1.f;
    in.turn*=rate;
    in.look*=rate;
    if (pressed(IADF_CENTER_VIEW)) game->eye.pitch=0;
    const auto mode=inputMapping_get()->mouseMode;
    if (mode!=MMODE_NONE) game->eye.yaw+=dx*.12f*rate*inputMapping_getHorzMouseSensitivity();
    if (mode==MMODE_LOOK)
        game->eye.pitch=std::max(-85.f,std::min(85.f,game->eye.pitch-dy*.12f*rate*inputMapping_getVertMouseSensitivity()));
    return in;
}
}
bool Outlaws::runGame(s32 count,const char* argv[],Stream* stream)
{
    try
    {
        root=TFE_Settings::getGameSettings()->header[Game_Outlaws].sourcePath;
        TFE_Paths::addAbsoluteSearchPath(root.c_str());
        TFE_Jedi::task_setDefaults();
        TFE_Jedi::setupInitCameraAndLights();
        TFE_Jedi::renderer_init();
        loadEffects(root);
        suspended=false;
        route.clear();
        movies.clear();
        credits=false;
        if (FILE* f=fopen((root+"/story/OUTLAWS.RCS").c_str(),"rb"))
        {
            fclose(f);
            route=story(root);
            std::ifstream rcs(root+"/story/OUTLAWS.RCS");
            std::string line,key,name;
            while (std::getline(rcs,line))
            {
                for (auto& ch:line) ch=std::toupper((unsigned char)ch);
                std::istringstream row(line);
                if (row>>key>>name && (key=="MOVIE:" || key=="CREDITS:"))
                    movies.push_back(name.substr(0,name.find('.')));
            }
        }
        checking=false;
        checkFrame=0;
        bool showIntro=count<=1 && !stream;
        bool movieTest=false,rangeCheck=false,paused=false;
        difficulty=1;
        size_t start=route.empty() ? 0 : 1;
        for (int i=1;i<count;i++)
        {
            if (!strcmp(argv[i],"--paused")) paused=true;
            if (!strcmp(argv[i],"--good")) difficulty=0;
            if (!strcmp(argv[i],"--ugly")) difficulty=2;
            if (!strcmp(argv[i],"--range-check")) { rangeCheck=true; start=0; }
            if (!strcmp(argv[i],"--movie-test")) movieTest=true;
            if (!strcmp(argv[i],"--check")) { checking=true; start=0; }
            if (!strcmp(argv[i],"--gallery")) start=0;
            for (size_t j=0;j<route.size();j++) if (argv[i]==route[j]) start=j+1;
        }
        if (stream)
        {
            u32 header[4]={};
            if (stream->readBuffer(header,sizeof(header))!=sizeof(header) || header[0]!=0x4f4c5446 ||
                header[1]!=5 || header[2]>route.size() || header[3]>2) return false;
            start=header[2];
            difficulty=header[3];
        }
        enter(start);
        if (rangeCheck)
        {
            game->reset({-468,0,264,0,0});
            Input forward;
            forward.forward=1;
            for (int i=0;i<100;i++) game->step(forward);
            for (int i=0;i<180;i++) game->step({});
            game->paused=true;
        }
        if (stream) game->serialize(*stream,false);
        if (paused) game->paused=true;
        menuChapter=chapter;
        menuDifficulty=difficulty;
        menuRow=0;
        game->hudVisible=hud;
        if (game->paused) TFE_Audio::pause(); else TFE_Audio::resume();
        reticle_enable(!game->paused);
        if (movieTest) Media::movie(root,"RAM");
        else if (showIntro && !movies.empty()) Media::movie(root,movies.front());
        TFE_Input::enableRelativeMode(true);
        return true;
    }
    catch (const std::exception& e)
    {
        TFE_System::logWrite(LOG_ERROR,"Outlaws","Startup failed: %s",e.what());
        return false;
    }
}
bool Outlaws::canSave() { return game && game->life>0 && !game->finished && !checking && !Media::playing(); }
bool Outlaws::serializeGameState(Stream* stream,const char*,bool write)
{
    if (!write) return runGame(0,nullptr,stream);
    if (!canSave()) return false;
    const u32 header[]={0x4f4c5446,5,u32(chapter),u32(difficulty)};
    stream->writeBuffer(header,sizeof(header));
    game->serialize(*stream,true);
    return true;
}
void Outlaws::loopGame()
{
    if (suspended || !game) return;
    if (Media::playing())
    {
        if (!pressed(IADF_MENU_TOGGLE) && !pressed(IADF_USE) && !pressed(IADF_JUMP) &&
            Media::frame(float(TFE_System::getDeltaTime()))) return;
        Media::stop();
        TFE_Jedi::render_setResolution(true);
        reticle_enable(!game->paused);
        if (game->paused) TFE_Audio::pause();
        else if (!credits) Media::music(root,level.mission);
    }
    Media::pump();
    if (checking)
    {
        try
        {
            if (checkFrame==0)
            {
                if (!chapter) { game->test(); game->combatTest(); game->reset(level.spawn); }
                else
                {
                    if (game->script.actions.empty()) throw std::runtime_error("No mission actions");
                    for (int i=0;i<120;i++) game->step({});
                    if (game->finished) throw std::runtime_error("Unexpected completion");
                }
            }
            if (checkFrame==0)
            {
                MemoryStream saved;
                if (!saved.open(Stream::MODE_READWRITE)) throw std::runtime_error("Save stream unavailable");
                const int rounds=game->rounds;
                game->serialize(saved,true);
                game->rounds=0;
                saved.seek(0);
                game->serialize(saved,false);
                if (game->rounds!=rounds) throw std::runtime_error("Save mismatch");
            }
            draw(*game);
            if (++checkFrame>=5)
            {
                if (chapter) game->storyTest();
                TFE_System::logWrite(LOG_MSG,"Outlaws","Tested %s, %zu INF classes",
                    chapter ? level.mission.c_str() : "Gallery",game->script.actions.size());
                checkFrame=0;
                if (chapter==route.size()) { TFE_System::postQuitMessage(); return; }
                enter(chapter+1);
            }
        }
        catch (const std::exception& e)
        {
            TFE_System::logWrite(LOG_ERROR,"Outlaws","Test failed: %s",e.what());
            TFE_System::postQuitMessage();
        }
        return;
    }
    if (pressed(IADF_HUD_TOGGLE)) hud=!hud;
    game->hudVisible=hud;
    if (!game->paused && pressed(IADF_AUTOMAP)) game->mapVisible=!game->mapVisible;
    if (pressed(IADF_PAUSE)||pressed(IADF_MENU_TOGGLE))
    {
        game->paused=!game->paused;
        menuRow=0;
        menuDifficulty=difficulty;
        menuChapter=chapter;
        reticle_enable(!game->paused);
        pauseSound(game->paused);
    }
    if (game->paused) { draw(*game); pauseMenu(); return; }
    if (pressed(IADF_PDA_TOGGLE) && game->script.inventory[81]>0 && game->life>0 && game->life<100)
    {
        game->life=std::min(100,game->life+25);
        --game->script.inventory[81];
        game->script.notify("DOCTOR BAG");
    }
    if (!game->paused)
    {
        const Input in=controls();
        accumulator+=std::min(.1f,float(TFE_System::getDeltaTime()));
        while (accumulator>=Game::tick)
        {
            game->step(in);
            accumulator-=Game::tick;
        }
        playEffects(game->effects);
        game->effects=0;
        if (game->life<=0 && pressed(IADF_USE)) enter(chapter);
        if (game->finished)
        {
            const size_t transition=chapter;
            credits=chapter>=route.size();
            if (!credits) enter(chapter+1,true);
            else
            {
                game->finished=false;
                game->paused=true;
                menuRow=4;
                menuChapter=route.empty() ? 0 : 1;
                menuDifficulty=difficulty;
            }
            if (transition<movies.size() && Media::movie(root,movies[transition])) return;
        }
    }
    if (!game->script.movie.empty())
    {
        auto movie=game->script.movie;
        game->script.movie.clear();
        if (Media::movie(root,movie)) return;
    }
    draw(*game);
    overlay();
}
void Outlaws::getLevelName(char* name) { strcpy(name,chapter ? level.mission.c_str() : "Gallery"); }
void Outlaws::getLevelId(char* name) { getLevelName(name); }
bool Outlaws::isPaused() { return suspended || (game && game->paused); }
void Outlaws::pauseGame(bool pause) { suspended=pause; }
void Outlaws::pauseSound(bool pause) { if (pause || (game && game->paused)) TFE_Audio::pause(); else TFE_Audio::resume(); }
void Outlaws::restartMusic() {}
void Outlaws::exitGame()
{
    Media::stop();
    reticle_enable(false);
    TFE_Audio::stopAllSounds();
    closeWorld();
    game.reset();
    TFE_Paths::clearSearchPaths();
    level={};
    TFE_Jedi::renderer_destroy();
}
}
#else
#include "outlawsMain.h"

namespace TFE_Outlaws
{
	bool Outlaws::runGame(s32 argCount, const char* argv[], Stream* stream)
	{
		// STUB
		return false;
	}

	void Outlaws::pauseGame(bool pause)
	{
		// STUB
	}

	void Outlaws::pauseSound(bool pause)
	{
		// STUB
	}

	void Outlaws::restartMusic()
	{
		// STUB
	}

	void Outlaws::exitGame()
	{
		// STUB
	}

	// Outlaws does not use loopGame()
}
#endif

#pragma once
//////////////////////////////////////////////////////////////////////
// The Force Engine Game Level
// Manages the game while playing levels in first person.
// This holds one or more players, handles input updates, etc.
//////////////////////////////////////////////////////////////////////
#include <TFE_Game/igame.h>

namespace TFE_Outlaws
{
	struct Outlaws : IGame
	{
		bool runGame(s32 argCount, const char* argv[], Stream* stream) override;
		void pauseGame(bool pause) override;
		void pauseSound(bool pause) override;
		void restartMusic() override;
		void exitGame() override;
#ifdef TFE_OUTLAWS
        bool canSave() override;
        bool serializeGameState(Stream* stream,const char* filename,bool write) override;
        void getModList(char* list) override { list[0]=0; }
        void loopGame() override;
        bool isPaused() override;
        void getLevelName(char* name) override;
        void getLevelId(char* name) override;
#endif
	};
}

#pragma once
#include <string>

namespace TFE_Outlaws
{
enum Effect { Shot, Reload, Empty, Jump, Land, Switch, Lift, Stop, Shotgun, Rifle, Shell, Cartridge, Death, Miss, DoubleShot, SawShot, GatlingShot, Jab, Throw, Blast, Punch, EffectCount };
void loadEffects(const std::string& directory);
void loadMovementSound(const std::string& path);
bool playMovementSound(const std::string& path,float gain);
void playEffects(unsigned mask);

}

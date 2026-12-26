#pragma once
#include <string>
namespace TFE_Outlaws
{
namespace Media
{
void stop();
void music(const std::string& root,const std::string& level);
bool movie(const std::string& root,const std::string& stem);
bool playing();
bool frame(float elapsed);
void pump();
}
}

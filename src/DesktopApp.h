#pragma once
#include "Core.h"
namespace scheduler {
bool InspectDesktopApp(std::wstring& message,bool menus=false,bool composer=false,bool delayed=false,bool models=false,bool power=false);
Result RunDesktopJob(const Job& job);
}

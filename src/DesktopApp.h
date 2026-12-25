#pragma once
#include "Core.h"
namespace scheduler {
bool InspectDesktopApp(std::wstring& message);
Result RunDesktopJob(const Job& job);
}

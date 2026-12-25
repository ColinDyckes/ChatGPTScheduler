#pragma once
#include "Core.h"
#include <filesystem>

namespace scheduler {
// Never uses the ordinary browser profile, process enumeration or termination.
std::filesystem::path LocalDirectory();
bool OpenBrowser(Browser kind, const std::wstring& url, std::wstring& error);
Result RunJob(const Job& job);
}

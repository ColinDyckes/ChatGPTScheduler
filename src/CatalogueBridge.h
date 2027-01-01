#pragma once
#include <string>
namespace scheduler {
bool IsCatalogueHostInvocation();
int RunCatalogueHost();
bool RegisterCatalogueHost(const std::wstring& extensionId,std::wstring& error);
}

#pragma once
#include <afx.h>
#include "Core.h"
#include <filesystem>
namespace scheduler {
struct Store {
    uint64_t nextId=1;
    mutable bool legacyLoaded=false;
    std::vector<Project> projects;
    std::vector<Job> jobs;
    Project* Find(uint64_t id);
    bool Load(const std::filesystem::path& file,std::wstring& error);
    bool Save(const std::filesystem::path& file,std::wstring& error) const;
};
}

#pragma once
#include <afx.h>
#include "Core.h"
#include <filesystem>
namespace scheduler {
struct Store {
    uint64_t nextId=1;
    mutable unsigned legacyVersion=0;
    std::vector<Project> projects;
    std::vector<Job> jobs;
    ImportedCatalog catalog;
    Project* Find(uint64_t id);
    bool Load(const std::filesystem::path& file,std::wstring& error);
    bool Save(const std::filesystem::path& file,std::wstring& error) const;
};
}

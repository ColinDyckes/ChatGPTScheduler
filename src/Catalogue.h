#pragma once
#include "Core.h"
#include <filesystem>
namespace scheduler {
// Account keys are explicitly selected local aliases; not authentication evidence.
struct CatalogueRecord { std::wstring account, uid, name, url, projectUrl, projectName; bool discovered=false; };
class CatalogueDb {
    void* db=nullptr;
public:
    explicit CatalogueDb(const std::filesystem::path& file);
    ~CatalogueDb();
    CatalogueDb(const CatalogueDb&)=delete;
    CatalogueDb& operator=(const CatalogueDb&)=delete;
    void Merge(const std::wstring& account,const ImportedCatalog& data);
    CatalogueRecord Remember(const std::wstring& account,const std::wstring& url);
    std::optional<CatalogueRecord> Find(const std::wstring& account,const std::wstring& url) const;
    ImportedCatalog Read(const std::wstring& account) const;
    std::vector<std::wstring> Accounts() const;
    std::vector<std::wstring> Pending(const std::wstring& account) const;
    void MarkVerified(const std::wstring& account,const std::wstring& url,bool submitted);
    void Export(const std::filesystem::path& file) const;
    void Import(const std::filesystem::path& file);
};
}

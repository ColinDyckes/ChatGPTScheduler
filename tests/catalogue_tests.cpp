#include "../src/Catalogue.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <sqlite3.h>
using namespace scheduler;
int main(){
    auto root=std::filesystem::temp_directory_path()/("scheduler-catalogue-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    auto path=root/"catalogue.sqlite",copy=root/"copy.sqlite",dest=root/"import.sqlite";
    const std::wstring id=L"01234567-89ab-cdef-0123-456789abcdef";
    const std::wstring bare=L"https://chatgpt.com/c/"+id;
    const std::wstring project=L"https://chatgpt.com/g/g-p-0123456789abcdef0123456789abcdef-example/project";
    const std::wstring scoped=project.substr(0,project.size()-7)+L"c/"+id;
    const std::wstring wrong=L"https://chatgpt.com/g/g-p-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa-wrong/c/"+id;
    {
        CatalogueDb db(path);
        assert(db.Accounts()==std::vector<std::wstring>{L"Default"});
        assert(!db.Find(L"Default",bare));
        auto remembered=db.Remember(L"Default",bare+L"?x=1");
        assert(!remembered.discovered&&remembered.url==bare&&remembered.name.empty());
        assert(db.Pending(L"Default")==std::vector<std::wstring>{bare});
        ImportedCatalog c;assert(c.AddProject(L"Project £",project));assert(c.AddChat(L"Conversation α",scoped,project));
        db.Merge(L"Default",c);
        auto r=db.Find(L"Default",bare);
        assert(r&&r->discovered&&r->url==scoped&&r->projectName==L"Project £"&&r->name==L"Conversation α");
        assert(db.Pending(L"Default").empty());
        assert(db.Read(L"Default").chats.size()==1);
        assert(db.Remember(L"Default",bare).url==scoped);
        assert(!db.Find(L"Other",bare));
        db.Remember(L"Other",bare);
        assert(!db.Find(L"Other",bare)->discovered);
        bool conflict=false;try{db.Remember(L"Default",wrong);}catch(...){conflict=true;}assert(conflict);
        assert(db.Find(L"Default",bare)->url==scoped);
        ImportedCatalog transaction;
        assert(transaction.AddProject(L"Must roll back",L"https://chatgpt.com/g/g-p-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/project"));
        assert(transaction.AddChat(L"Conflicting",wrong));
        const auto countBefore=db.Read(L"Default").projects.size();
        bool rejected=false;try{db.Merge(L"Default",transaction);}catch(...){rejected=true;}
        assert(rejected&&db.Read(L"Default").projects.size()==countBefore);
        db.MarkVerified(L"Default",bare,false);db.MarkVerified(L"Default",bare,true);
        bool invalid=false;try{db.Remember(L"Default",L"https://chatgpt.com/c/not-a-uuid");}catch(...){invalid=true;}assert(invalid);
        ImportedCatalog rename;assert(rename.AddProject(L"Renamed",project));assert(rename.AddChat(L"New title",bare));db.Merge(L"Default",rename);
        assert(db.Find(L"Default",bare)->name==L"New title");
        assert(db.Find(L"Default",bare)->projectName==L"Renamed");
        assert(db.Find(L"Default",bare)->url==scoped);
        const std::wstring unicodeTitle=L"\u00A3 \u03B1 \u6F22 \U0001F642 \U00020000";
        const std::wstring unicodeAlias=L"Account \U0001F600";
        ImportedCatalog unicode;assert(unicode.AddProject(unicodeTitle,project));assert(unicode.AddChat(unicodeTitle,scoped,project));
        db.Merge(unicodeAlias,unicode);
        auto record=db.Find(unicodeAlias,bare);assert(record&&record->name==unicodeTitle&&record->projectName==unicodeTitle);
        ImportedCatalog bad;assert(bad.AddChat(std::wstring(1,static_cast<wchar_t>(0xD800)),bare));
        bool badRejected=false;try{db.Merge(unicodeAlias,bad);}catch(...){badRejected=true;}
        assert(badRejected&&db.Find(unicodeAlias,bare)->name==unicodeTitle);
        db.Export(copy);
        bool refused=false;try{db.Export(copy);}catch(...){refused=true;}assert(refused);
    }
    {
        CatalogueDb db(path);assert(db.Find(L"Default",bare)->name==L"New title");
        CatalogueDb imported(dest);imported.Import(copy);
        assert(imported.Find(L"Default",bare)->url==scoped);
        assert(imported.Find(L"Other",bare)->name.empty());
        assert(imported.Pending(L"Other").size()==1);
        imported.Import(copy);assert(imported.Read(L"Default").chats.size()==1);
        const std::wstring unicodeTitle=L"\u00A3 \u03B1 \u6F22 \U0001F642 \U00020000";
        assert(imported.Find(L"Account \U0001F600",bare)->name==unicodeTitle);
        // Inject malformed UTF-8 into the disposable test source. Import must
        // reject the entire transaction, including earlier valid rows.
        sqlite3* raw=nullptr;auto copyUtf8=copy.u8string();
        assert(sqlite3_open_v2(reinterpret_cast<const char*>(copyUtf8.c_str()),&raw,SQLITE_OPEN_READWRITE,nullptr)==SQLITE_OK);
        assert(sqlite3_exec(raw,"UPDATE conversations SET name=CAST(X'F09F' AS TEXT) WHERE account_uid='Default'",nullptr,nullptr,nullptr)==SQLITE_OK);
        assert(sqlite3_close(raw)==SQLITE_OK);
        bool corruptRejected=false;try{imported.Import(copy);}catch(...){corruptRejected=true;}
        assert(corruptRejected&&imported.Find(L"Default",bare)->name==L"New title");
    }
    std::filesystem::remove_all(root);std::cout<<"SQLite catalogue tests passed\n";
}

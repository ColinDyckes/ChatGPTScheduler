#include "Catalogue.h"
#include <sqlite3.h>
#ifdef _WIN32
#include <Windows.h>
#endif
#include <cstdint>
#include <string_view>
#include <stdexcept>
#include <climits>
namespace scheduler {
namespace {
using DB=sqlite3;
DB* Ptr(void* p){return static_cast<DB*>(p);}
// SQLite uses UTF-8. Windows wchar_t uses UTF-16; request strict conversion
// and never silently replace, discard or truncate malformed characters.
std::string Utf8(std::wstring_view s){
    if(s.empty())return {};
    if(s.size()>static_cast<size_t>(INT_MAX))throw std::runtime_error("Unicode input too large");
#ifdef _WIN32
    const int input=static_cast<int>(s.size());
    const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),input,nullptr,0,nullptr,nullptr);
    if(size<=0)throw std::runtime_error("Invalid UTF-16 catalogue text");
    std::string result(static_cast<size_t>(size),'\0');
    if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),input,result.data(),size,nullptr,nullptr)!=size)
        throw std::runtime_error("UTF-16 conversion failed");
    return result;
#else
    // Portable test build: encode Unicode scalar values without deprecated
    // codecvt and apply the same strict validation as the Windows branch.
    std::string result;
    for(size_t i=0;i<s.size();++i){
        auto cp=static_cast<uint32_t>(s[i]);
        if constexpr(sizeof(wchar_t)==2){
            if(cp>=0xD800&&cp<=0xDBFF){
                if(++i==s.size())throw std::runtime_error("Invalid UTF-16 catalogue text");
                const auto low=static_cast<uint32_t>(s[i]);
                if(low<0xDC00||low>0xDFFF)throw std::runtime_error("Invalid UTF-16 catalogue text");
                cp=0x10000+((cp-0xD800)<<10)+(low-0xDC00);
            }
        }
        if(cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF))throw std::runtime_error("Invalid Unicode scalar");
        auto byte=[&](uint32_t value){result.push_back(static_cast<char>(value));};
        if(cp<0x80)byte(cp);
        else if(cp<0x800){byte(0xC0|(cp>>6));byte(0x80|(cp&0x3F));}
        else if(cp<0x10000){byte(0xE0|(cp>>12));byte(0x80|((cp>>6)&0x3F));byte(0x80|(cp&0x3F));}
        else {byte(0xF0|(cp>>18));byte(0x80|((cp>>12)&0x3F));byte(0x80|((cp>>6)&0x3F));byte(0x80|(cp&0x3F));}
    }
    if(result.size()>static_cast<size_t>(INT_MAX))throw std::runtime_error("Unicode output too large");
    return result;
#endif
}
std::wstring Wide(std::string_view s){
    if(s.empty())return {};
    if(s.size()>static_cast<size_t>(INT_MAX))throw std::runtime_error("Unicode input too large");
#ifdef _WIN32
    const int input=static_cast<int>(s.size());
    const int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),input,nullptr,0);
    if(size<=0)throw std::runtime_error("Invalid UTF-8 catalogue text");
    std::wstring result(static_cast<size_t>(size),L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),input,result.data(),size)!=size)
        throw std::runtime_error("UTF-8 conversion failed");
    return result;
#else
    std::wstring result;
    for(size_t i=0;i<s.size();){
        const auto first=static_cast<unsigned char>(s[i++]);
        uint32_t cp=first;
        unsigned following=0;
        uint32_t minimum=0;
        if(first<0x80){}
        else if(first>=0xC2&&first<=0xDF){cp=first&0x1F;following=1;minimum=0x80;}
        else if(first>=0xE0&&first<=0xEF){cp=first&0x0F;following=2;minimum=0x800;}
        else if(first>=0xF0&&first<=0xF4){cp=first&0x07;following=3;minimum=0x10000;}
        else throw std::runtime_error("Invalid UTF-8 catalogue text");
        if(following>s.size()-i)throw std::runtime_error("Truncated UTF-8 catalogue text");
        for(unsigned j=0;j<following;++j){
            const auto next=static_cast<unsigned char>(s[i++]);
            if((next&0xC0)!=0x80)throw std::runtime_error("Invalid UTF-8 continuation");
            cp=(cp<<6)|(next&0x3F);
        }
        if(cp<minimum||cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF))throw std::runtime_error("Invalid UTF-8 scalar");
        if constexpr(sizeof(wchar_t)==2){
            if(cp>0xFFFF){cp-=0x10000;result.push_back(static_cast<wchar_t>(0xD800+(cp>>10)));result.push_back(static_cast<wchar_t>(0xDC00+(cp&0x3FF)));continue;}
        }
        result.push_back(static_cast<wchar_t>(cp));
    }
    return result;
#endif
}
void Check(int rc){if(rc!=SQLITE_OK)throw std::runtime_error("SQLite catalogue operation failed");}
void Exec(DB* db,const char* sql){Check(sqlite3_exec(db,sql,nullptr,nullptr,nullptr));}
struct Stmt{
    sqlite3_stmt* s=nullptr;
    Stmt(DB* db,const char* sql){Check(sqlite3_prepare_v2(db,sql,-1,&s,nullptr));}
    ~Stmt(){sqlite3_finalize(s);}
    void Bind(int i,const std::wstring& v){auto x=Utf8(v);Check(sqlite3_bind_text(s,i,x.data(),static_cast<int>(x.size()),SQLITE_TRANSIENT));}
    void Null(int i){Check(sqlite3_bind_null(s,i));}
    bool Row(){auto r=sqlite3_step(s);if(r==SQLITE_ROW)return true;if(r==SQLITE_DONE)return false;Check(r);return false;}
    void Done(){if(Row())throw std::runtime_error("Unexpected SQL row");}
    std::wstring Text(int i){
        const auto* text=sqlite3_column_text(s,i);
        if(!text){if(sqlite3_column_type(s,i)==SQLITE_NULL)return {};throw std::runtime_error("SQLite text unavailable");}
        const int bytes=sqlite3_column_bytes(s,i);
        if(bytes<0)throw std::runtime_error("Invalid SQLite text length");
        return Wide(std::string_view(reinterpret_cast<const char*>(text),static_cast<size_t>(bytes)));
    }
};
struct Tx{DB* db;bool done=false;explicit Tx(DB* p):db(p){Exec(db,"BEGIN IMMEDIATE");}~Tx(){if(!done)sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);}void Commit(){Exec(db,"COMMIT");done=true;}};
void Account(DB* db,const std::wstring& key){
    if(key.empty()||key.size()>200||key.find(L'\0')!=key.npos)throw std::runtime_error("Invalid account alias");
    Stmt s(db,"INSERT OR IGNORE INTO accounts(account_uid,display_name) VALUES(?,?)");s.Bind(1,key);s.Bind(2,key);s.Done();
}
std::wstring ProjectKey(const ChatUrl& u){
    auto id=std::wstring(ProjectIdentity(u.project));
    if(id.size()!=36||!id.starts_with(L"g-p-"))throw std::runtime_error("Invalid project UID");
    for(size_t i=4;i<id.size();++i){auto& c=id[i];if(c>=L'A'&&c<=L'F')c+=32;if(!((c>=L'a'&&c<=L'f')||(c>=L'0'&&c<=L'9')))throw std::runtime_error("Invalid project UID");}
    return id;
}
std::wstring ChatKey(const ChatUrl& u){
    auto id=u.conversation;if(!ConversationUuid(id))throw std::runtime_error("Invalid conversation UID");
    for(auto& c:id)if(c>=L'A'&&c<=L'F')c+=32;
    return id;
}
void ProjectRow(DB* db,const std::wstring& account,const std::wstring& url,const std::wstring& name){
    auto p=ProjectPage(url);if(!p||name.size()>4096||name.find(L'\0')!=name.npos)throw std::runtime_error("Invalid project");
    Stmt s(db,R"SQL(INSERT INTO projects(account_uid,project_uid,name,url) VALUES(?,?,?,?)
      ON CONFLICT(account_uid,project_uid) DO UPDATE SET name=CASE WHEN excluded.name<>'' THEN excluded.name ELSE projects.name END,
      url=CASE WHEN excluded.name<>'' THEN excluded.url ELSE projects.url END)SQL");
    s.Bind(1,account);s.Bind(2,ProjectKey(*p));s.Bind(3,name);s.Bind(4,p->canonical);s.Done();
}
void ChatRow(DB* db,const std::wstring& account,const std::wstring& url,const std::wstring& name,const std::wstring& parent,bool discovered){
    auto c=ParseUrl(url);if(!c||name.size()>4096||name.find(L'\0')!=name.npos)throw std::runtime_error("Invalid chat");
    auto id=ChatKey(*c);auto root=ProjectPage(url),claimed=ProjectPage(parent);
    if(!parent.empty()&&(!claimed||(root&&ProjectKey(*root)!=ProjectKey(*claimed))))throw std::runtime_error("Conflicting project");
    if(!root)root=claimed;
    if(root)ProjectRow(db,account,root->canonical,L"");
    auto project=root?ProjectKey(*root):L"";
    {Stmt old(db,"SELECT project_uid FROM conversations WHERE account_uid=? AND conversation_uid=?");old.Bind(1,account);old.Bind(2,id);
     if(old.Row()&&!old.Text(0).empty()&&!project.empty()&&old.Text(0)!=project)throw std::runtime_error("Conflicting known membership");}
    // A bare link never erases known membership/name or a scoped URL.
    Stmt s(db,R"SQL(INSERT INTO conversations(account_uid,conversation_uid,name,url,project_uid,last_discovered,status)
      VALUES(?,?,?,?,?,CASE WHEN ?='discovered' THEN CAST(strftime('%s','now') AS INTEGER) ELSE NULL END,?)
      ON CONFLICT(account_uid,conversation_uid) DO UPDATE SET
      name=CASE WHEN excluded.name<>'' THEN excluded.name ELSE conversations.name END,
      url=CASE WHEN excluded.project_uid IS NOT NULL AND instr(excluded.url,'/g/')>0 THEN excluded.url ELSE conversations.url END,
      project_uid=coalesce(excluded.project_uid,conversations.project_uid),
      last_discovered=coalesce(excluded.last_discovered,conversations.last_discovered),
      status=CASE WHEN excluded.status='discovered' THEN excluded.status ELSE conversations.status END)SQL");
    s.Bind(1,account);s.Bind(2,id);s.Bind(3,name);s.Bind(4,c->canonical);if(root)s.Bind(5,project);else s.Null(5);
    auto status=discovered?L"discovered":L"pending";s.Bind(6,status);s.Bind(7,status);s.Done();
}
constexpr auto Schema=R"SQL(
CREATE TABLE IF NOT EXISTS accounts(account_uid TEXT PRIMARY KEY, display_name TEXT NOT NULL, workspace_uid TEXT);
CREATE TABLE IF NOT EXISTS projects(account_uid TEXT NOT NULL, project_uid TEXT NOT NULL, name TEXT NOT NULL, url TEXT NOT NULL,
 PRIMARY KEY(account_uid,project_uid), FOREIGN KEY(account_uid) REFERENCES accounts(account_uid));
CREATE TABLE IF NOT EXISTS conversations(account_uid TEXT NOT NULL, conversation_uid TEXT NOT NULL, name TEXT NOT NULL,
 url TEXT NOT NULL, project_uid TEXT, last_discovered INTEGER, last_verified INTEGER, last_successful_execution INTEGER,
 status TEXT NOT NULL CHECK(status IN('pending','discovered','unavailable')),
 PRIMARY KEY(account_uid,conversation_uid), FOREIGN KEY(account_uid) REFERENCES accounts(account_uid),
 FOREIGN KEY(account_uid,project_uid) REFERENCES projects(account_uid,project_uid));
CREATE TABLE IF NOT EXISTS tasks(task_uid TEXT PRIMARY KEY,account_uid TEXT NOT NULL,conversation_uid TEXT NOT NULL,
 name TEXT NOT NULL,prompt TEXT NOT NULL,model TEXT NOT NULL,effort TEXT NOT NULL,schedule TEXT,
 FOREIGN KEY(account_uid,conversation_uid) REFERENCES conversations(account_uid,conversation_uid));
CREATE INDEX IF NOT EXISTS conversations_project ON conversations(account_uid,project_uid);
PRAGMA user_version=1;
)SQL";
}
CatalogueDb::CatalogueDb(const std::filesystem::path& file){
    DB* p=nullptr;auto path=file.u8string();int rc=sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()),&p,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr);
    try{Check(rc);Check(sqlite3_busy_timeout(p,5000));Exec(p,"PRAGMA foreign_keys=ON");std::wstring version;{Stmt s(p,"PRAGMA user_version");if(!s.Row())throw std::runtime_error("Missing catalogue version");version=s.Text(0);if(version!=L"0"&&version!=L"1")throw std::runtime_error("Unsupported catalogue version");}
       if(version==L"0"){Tx t(p);Exec(p,Schema);Account(p,L"Default");t.Commit();}db=p;}catch(...){if(p)sqlite3_close(p);throw;}
}
CatalogueDb::~CatalogueDb(){if(db)sqlite3_close(Ptr(db));}
void CatalogueDb::Merge(const std::wstring& account,const ImportedCatalog& data){
    auto p=Ptr(db);Tx t(p);Account(p,account);
    for(auto& x:data.projects)ProjectRow(p,account,x.url,x.name);
    for(auto& x:data.chats)ChatRow(p,account,x.url,x.name,x.projectUrl,true);
    t.Commit();
}
CatalogueRecord CatalogueDb::Remember(const std::wstring& account,const std::wstring& url){
    auto p=Ptr(db);Tx t(p);Account(p,account);ChatRow(p,account,url,L"",L"",false);t.Commit();return *Find(account,url);
}
std::optional<CatalogueRecord> CatalogueDb::Find(const std::wstring& account,const std::wstring& url)const{
    auto c=ParseUrl(url);if(!c)return {};auto id=ChatKey(*c);
    Stmt s(Ptr(db),R"SQL(SELECT c.name,c.url,p.url,p.name,c.status FROM conversations c LEFT JOIN projects p ON c.account_uid=p.account_uid AND c.project_uid=p.project_uid WHERE c.account_uid=? AND c.conversation_uid=?)SQL");
    s.Bind(1,account);s.Bind(2,id);if(!s.Row())return {};
    auto root=ProjectPage(s.Text(2));if(!c->project.empty()&&root&&ProjectKey(*c)!=ProjectKey(*root))throw std::runtime_error("Conflicting project scope");
    return CatalogueRecord{account,id,s.Text(0),s.Text(1),s.Text(2),s.Text(3),s.Text(4)==L"discovered"};
}
ImportedCatalog CatalogueDb::Read(const std::wstring& account)const{
    ImportedCatalog out;Stmt p(Ptr(db),"SELECT name,url FROM projects WHERE account_uid=? ORDER BY name,project_uid");p.Bind(1,account);
    while(p.Row())out.projects.push_back({p.Text(0),p.Text(1)});
    Stmt c(Ptr(db),R"SQL(SELECT c.name,c.url,p.url FROM conversations c LEFT JOIN projects p ON c.account_uid=p.account_uid AND c.project_uid=p.project_uid WHERE c.account_uid=? ORDER BY c.name,c.conversation_uid)SQL");c.Bind(1,account);
    while(c.Row()){auto name=c.Text(0);out.chats.push_back({name.empty()?L"(Awaiting discovery)":name,c.Text(1),c.Text(2)});}return out;
}
std::vector<std::wstring> CatalogueDb::Accounts()const{std::vector<std::wstring> out;Stmt s(Ptr(db),"SELECT account_uid FROM accounts ORDER BY account_uid");while(s.Row())out.push_back(s.Text(0));return out;}
std::vector<std::wstring> CatalogueDb::Pending(const std::wstring& account)const{std::vector<std::wstring> out;Stmt s(Ptr(db),"SELECT url FROM conversations WHERE account_uid=? AND status='pending' ORDER BY conversation_uid LIMIT 100");s.Bind(1,account);while(s.Row())out.push_back(s.Text(0));return out;}
void CatalogueDb::MarkVerified(const std::wstring& account,const std::wstring& url,bool submitted){
    auto c=ParseUrl(url);if(!c||!ConversationUuid(c->conversation))return;
    auto record=Find(account,url);if(!record)return;
    Stmt s(Ptr(db),submitted?
      "UPDATE conversations SET last_verified=CAST(strftime('%s','now') AS INTEGER),last_successful_execution=CAST(strftime('%s','now') AS INTEGER) WHERE account_uid=? AND conversation_uid=?":
      "UPDATE conversations SET last_verified=CAST(strftime('%s','now') AS INTEGER) WHERE account_uid=? AND conversation_uid=?");
    s.Bind(1,account);s.Bind(2,record->uid);s.Done();
}
void CatalogueDb::Export(const std::filesystem::path& file)const{
    if(std::filesystem::exists(file))throw std::runtime_error("Export destination already exists");
    DB* other=nullptr;auto path=file.u8string();auto rc=sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()),&other,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr);
    try{Check(rc);auto b=sqlite3_backup_init(other,"main",Ptr(db),"main");if(!b)throw std::runtime_error("Backup failed");auto step=sqlite3_backup_step(b,-1);auto end=sqlite3_backup_finish(b);if(step!=SQLITE_DONE)throw std::runtime_error("Backup incomplete");Check(end);sqlite3_close(other);}
    catch(...){if(other)sqlite3_close(other);throw;}
}
void CatalogueDb::Import(const std::filesystem::path& file){
    // Read-only source; import validated catalogue rows, never overwrite local tasks.
    DB* other=nullptr;auto path=file.u8string();auto rc=sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()),&other,SQLITE_OPEN_READONLY,nullptr);
    try{Check(rc);{Stmt v(other,"PRAGMA user_version");if(!v.Row()||v.Text(0)!=L"1")throw std::runtime_error("Unsupported database");}
      auto p=Ptr(db);Tx t(p);Stmt a(other,"SELECT account_uid FROM accounts");while(a.Row()){
        auto key=a.Text(0);Account(p,key);Stmt pr(other,"SELECT url,name FROM projects WHERE account_uid=?");pr.Bind(1,key);
        while(pr.Row())ProjectRow(p,key,pr.Text(0),pr.Text(1));
        Stmt c(other,R"SQL(SELECT c.url,c.name,p.url,c.status FROM conversations c LEFT JOIN projects p ON c.account_uid=p.account_uid AND c.project_uid=p.project_uid WHERE c.account_uid=?)SQL");c.Bind(1,key);
        while(c.Row())ChatRow(p,key,c.Text(0),c.Text(1),c.Text(2),c.Text(3)==L"discovered");
      }t.Commit();sqlite3_close_v2(other);
    }catch(...){if(other)sqlite3_close_v2(other);throw;}
}
}

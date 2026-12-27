#include "Store.h"
#include <windows.h>
namespace scheduler {
namespace {
constexpr DWORD Magic=0x53434731,Version=4;
void Put(CArchive& a,const std::wstring& s){a<<CString(s.c_str());}
std::wstring Get(CArchive& a){CString s;a>>s;if(s.GetLength()>100000)AfxThrowArchiveException(CArchiveException::badSchema);return std::wstring(s.GetString(),s.GetLength());}
DWORD Count(CArchive& a,DWORD limit){DWORD n{};a>>n;if(n>limit)AfxThrowArchiveException(CArchiveException::badSchema);return n;}
void SaveTask(CArchive&a,const Task&t){Put(a,t.name);Put(a,t.prompt);Put(a,t.model);Put(a,t.effort);}
Task LoadTask(CArchive&a){Task t;t.name=Get(a);t.prompt=Get(a);t.model=Get(a);t.effort=Get(a);return t;}
Browser LoadBrowser(CArchive&a){DWORD b=Count(a,2);return static_cast<Browser>(b);}
}
Project* Store::Find(uint64_t id){for(auto& p:projects)if(p.id==id)return &p;return nullptr;}
bool Store::Load(const std::filesystem::path& path,std::wstring& error){
    if(!std::filesystem::exists(path))return true;
    try{
        CFile f(path.c_str(),CFile::modeRead|CFile::shareDenyWrite);CArchive a(&f,CArchive::load);
        DWORD magic{},version{};ULONGLONG next{};a>>magic>>version>>next;
        if(magic!=Magic||(version<1||version>Version)||next==0)AfxThrowArchiveException(CArchiveException::badSchema);
        Store temp;temp.nextId=next;temp.legacyVersion=version<Version?version:0;
        auto pn=Count(a,5000);
        for(DWORD i=0;i<pn;++i){
            Project p;ULONGLONG id{};a>>id;p.id=id;
            p.name=Get(a);p.projectUrl=Get(a);p.chatUrl=Get(a);p.latest=Count(a,1)!=0;p.browser=LoadBrowser(a);
            p.tasks.clear();auto tn=Count(a,10000);for(DWORD j=0;j<tn;++j)p.tasks.push_back(LoadTask(a));
            if(p.tasks.empty())p.tasks.emplace_back();
            if(version>=2){LONGLONG date{};p.delay=Get(a);p.scheduleMode=static_cast<int>(Count(a,1));
                p.selectedTask=static_cast<int>(Count(a,10000));a>>date;p.scheduledDate=date;
                p.selectedTask=std::clamp(p.selectedTask,0,static_cast<int>(p.tasks.size()-1));}
            p.chatgptProjectName=version>=3?Get(a):p.name;
            temp.projects.push_back(std::move(p));
        }
        auto jn=Count(a,100000);
        for(DWORD i=0;i<jn;++i){
            Job j;ULONGLONG id{};LONGLONG due{},started{},finished{};a>>id;j.id=id;j.name=Get(a);j.projectUrl=Get(a);j.chatUrl=Get(a);
            j.latest=Count(a,1)!=0;j.browser=LoadBrowser(a);j.task=LoadTask(a);a>>due>>started>>finished;j.due=due;j.started=started;j.finished=finished;
            j.state=static_cast<JobState>(Count(a,static_cast<DWORD>(JobState::Missed)));j.message=Get(a);if(version>=2){ULONGLONG projectId{};a>>projectId;j.projectId=projectId;j.projectName=Get(a);}j.chatgptProjectName=version>=3?Get(a):j.projectName;temp.jobs.push_back(std::move(j));
        }
        if(version>=4){
            auto pn=Count(a,5000);
            for(DWORD i=0;i<pn;++i){auto name=Get(a),url=Get(a);if(!temp.catalog.AddProject(name,url))AfxThrowArchiveException(CArchiveException::badSchema);}
            auto cn=Count(a,100000);
            for(DWORD i=0;i<cn;++i){auto name=Get(a),url=Get(a),root=Get(a);if(!temp.catalog.AddChat(name,url,root))AfxThrowArchiveException(CArchiveException::badSchema);}
        }
        a.Close();f.Close();*this=std::move(temp);return true;
    }catch(CException* e){e->Delete();}catch(...){}
    error=L"Local settings could not be read. Existing data has not been replaced.";return false;
}
bool Store::Save(const std::filesystem::path& path,std::wstring& error)const{
    auto temp=path;temp+=L".tmp";
    try{
        if(legacyVersion){
            // Preserve the original file before upgrading the settings format.
            bool backedUp=false;
            for(unsigned i=0;i<1000&&!backedUp;++i){
                auto backup=path;backup+=L".v"+std::to_wstring(legacyVersion)+L"."+std::to_wstring(i)+L".bak";
                if(CopyFileW(path.c_str(),backup.c_str(),TRUE))backedUp=true;
                else if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)break;
            }
            if(!backedUp){error=L"Could not preserve the previous settings format; settings not changed.";return false;}
        }
        CFile f(temp.c_str(),CFile::modeCreate|CFile::modeWrite|CFile::shareExclusive);CArchive a(&f,CArchive::store);
        a<<Magic<<Version<<static_cast<ULONGLONG>(nextId)<<static_cast<DWORD>(projects.size());
        for(auto const& p:projects){
            a<<static_cast<ULONGLONG>(p.id);Put(a,p.name);Put(a,p.projectUrl);Put(a,p.chatUrl);
            a<<static_cast<DWORD>(p.latest)<<static_cast<DWORD>(p.browser)<<static_cast<DWORD>(p.tasks.size());
            for(auto const&t:p.tasks)SaveTask(a,t);
            Put(a,p.delay);a<<static_cast<DWORD>(p.scheduleMode)<<static_cast<DWORD>(p.selectedTask)<<static_cast<LONGLONG>(p.scheduledDate);Put(a,p.chatgptProjectName);
        }
        a<<static_cast<DWORD>(jobs.size());
        for(auto const&j:jobs){
            a<<static_cast<ULONGLONG>(j.id);Put(a,j.name);Put(a,j.projectUrl);Put(a,j.chatUrl);a<<static_cast<DWORD>(j.latest)<<static_cast<DWORD>(j.browser);
            SaveTask(a,j.task);a<<static_cast<LONGLONG>(j.due)<<static_cast<LONGLONG>(j.started)<<static_cast<LONGLONG>(j.finished)<<static_cast<DWORD>(j.state);Put(a,j.message);a<<static_cast<ULONGLONG>(j.projectId);Put(a,j.projectName);Put(a,j.chatgptProjectName);
        }
        a<<static_cast<DWORD>(catalog.projects.size());
        for(auto const& p:catalog.projects){Put(a,p.name);Put(a,p.url);}
        a<<static_cast<DWORD>(catalog.chats.size());
        for(auto const& c:catalog.chats){Put(a,c.name);Put(a,c.url);Put(a,c.projectUrl);}
        a.Close();f.Flush();f.Close();
        if(!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            error=L"Could not atomically replace local settings.";
        else {legacyVersion=0;return true;}
    }catch(CException* e){e->Delete();}catch(...){}
    if(error.empty())error=L"Could not save local settings. No new task will be submitted.";
    return false;
}
}

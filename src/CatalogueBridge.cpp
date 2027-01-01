#include <windows.h>
#include <shellapi.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <fstream>
#include <filesystem>
#include <stdexcept>
#include "CatalogueBridge.h"
#include "Catalogue.h"
#include "Browser.h"
namespace scheduler {
namespace {
using namespace winrt::Windows::Data::Json;
constexpr auto Registry=L"Software\\Microsoft\\Edge\\NativeMessagingHosts\\org.wx.scheduler.catalogue";
std::wstring Origin(){
    int n=0;auto args=CommandLineToArgvW(GetCommandLineW(),&n);std::wstring result;
    if(args){if(n>=2)result=args[1];LocalFree(args);}return result;
}
bool ExtensionId(const std::wstring& s){return s.size()==32&&std::all_of(s.begin(),s.end(),[](auto c){return c>=L'a'&&c<=L'p';});}
std::wstring Get(const JsonObject& o,const wchar_t* key){auto v=o.GetNamedValue(key,JsonValue::CreateNullValue());if(v.ValueType()==JsonValueType::Null)return {};auto h=v.GetString();return std::wstring(h.c_str(),h.size());}
bool Transfer(HANDLE pipe,void* buffer,DWORD len,bool write){
    auto p=static_cast<unsigned char*>(buffer);while(len){DWORD n=0;BOOL ok=write?WriteFile(pipe,p,len,&n,nullptr):ReadFile(pipe,p,len,&n,nullptr);if(!ok||!n)return false;p+=n;len-=n;}return true;
}
void Reply(const JsonObject& obj){
    auto bytes=winrt::to_string(obj.Stringify());DWORD n=static_cast<DWORD>(bytes.size());auto h=GetStdHandle(STD_OUTPUT_HANDLE);
    Transfer(h,&n,sizeof n,true);Transfer(h,bytes.data(),n,true);
}
JsonObject Response(bool ok,const wchar_t* message){JsonObject o;o.Insert(L"ok",JsonValue::CreateBooleanValue(ok));o.Insert(L"message",JsonValue::CreateStringValue(message));return o;}
}
bool IsCatalogueHostInvocation(){return Origin().starts_with(L"chrome-extension://");}
int RunCatalogueHost(){
    try{
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto origin=Origin();if(origin.size()!=52||!origin.ends_with(L"/")||!ExtensionId(origin.substr(19,32)))return 2;
        wchar_t registered[64]{};DWORD size=sizeof registered;
        if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\ChatGPTScheduler\\Catalogue",L"ExtensionId",RRF_RT_REG_SZ,nullptr,registered,&size)!=ERROR_SUCCESS||origin.substr(19,32)!=registered)return 2;
        DWORD n=0;auto h=GetStdHandle(STD_INPUT_HANDLE);
        if(!Transfer(h,&n,sizeof n,false)||!n||n>16*1024*1024)return 2;
        std::string payload(n,'\0');if(!Transfer(h,payload.data(),n,false))return 2;
        auto o=JsonObject::Parse(winrt::to_hstring(payload));auto account=Get(o,L"account");
        if(account.empty()||account.size()>200)throw std::runtime_error("Account alias required");
        CatalogueDb db(LocalDirectory()/L"catalogue.sqlite");
        auto op=Get(o,L"op");
        if(op==L"pending"){
            auto reply=Response(true,L"Pending catalogue entries");JsonArray a;
            for(auto& x:db.Pending(account))a.Append(JsonValue::CreateStringValue(winrt::hstring(x)));
            reply.Insert(L"urls",a);Reply(reply);return 0;
        }
        if(op!=L"merge")throw std::runtime_error("Unknown request");
        auto data=o.GetNamedObject(L"catalogue");
        if(data.GetNamedNumber(L"schemaVersion",0)!=2)throw std::runtime_error("Unknown schema");
        ImportedCatalog catalog;size_t seen=0,rejected=0;
        auto chat=[&](const JsonObject& c,const std::wstring& parent){
            if(++seen>100000)throw std::runtime_error("Too many rows");
            auto url=Get(c,L"url"),name=Get(c,L"name");auto u=ParseUrl(url);
            if(!u||!ConversationUuid(u->conversation)||Get(c,L"id")!=u->conversation||!catalog.AddChat(name,url,parent))++rejected;
        };
        auto projects=data.GetNamedArray(L"projects");if(projects.Size()>5000)throw std::runtime_error("Too many projects");
        for(auto v:projects){auto p=v.GetObject();auto url=Get(p,L"url"),name=Get(p,L"name");auto root=ProjectPage(url);
            if(!root||ProjectIdentity(root->project)!=L"g-p-"+Get(p,L"id")||!catalog.AddProject(name,url)){++rejected;continue;}
            auto verified=Get(p,L"rootStatus")==L"verified_page";
            for(auto c:p.GetNamedArray(L"conversations")){auto row=c.GetObject();auto u=ParseUrl(Get(row,L"url"));chat(row,(verified||(u&&!u->project.empty()))?root->canonical:L"");}
        }
        for(auto v:data.GetNamedArray(L"unassignedConversations"))chat(v.GetObject(),L"");
        db.Merge(account,catalog);
        auto r=Response(true,L"Catalogue saved directly to SQLite");r.Insert(L"conversations",JsonValue::CreateNumberValue(static_cast<double>(catalog.chats.size())));r.Insert(L"rejected",JsonValue::CreateNumberValue(static_cast<double>(rejected)));Reply(r);return 0;
    }catch(...){try{Reply(Response(false,L"Catalogue write failed; no partial transaction committed."));}catch(...){}return 2;}
}
bool RegisterCatalogueHost(const std::wstring& id,std::wstring& error){
    if(!ExtensionId(id)){error=L"Enter the 32-character Edge extension ID (letters a-p).";return false;}
    try{
        wchar_t exe[32768]{};DWORD len=GetModuleFileNameW(nullptr,exe,32768);if(!len||len>=32768)throw std::runtime_error("Path");
        auto path=LocalDirectory()/L"catalogue-native-host.json";
        JsonObject manifest;manifest.Insert(L"name",JsonValue::CreateStringValue(L"org.wx.scheduler.catalogue"));
        manifest.Insert(L"description",JsonValue::CreateStringValue(L"Local Scheduler SQLite catalogue"));
        manifest.Insert(L"path",JsonValue::CreateStringValue(exe));manifest.Insert(L"type",JsonValue::CreateStringValue(L"stdio"));
        JsonArray allowed;allowed.Append(JsonValue::CreateStringValue(winrt::hstring(L"chrome-extension://"+id+L"/")));manifest.Insert(L"allowed_origins",allowed);
        std::ofstream f(path,std::ios::binary|std::ios::trunc);auto bytes=winrt::to_string(manifest.Stringify());f.write(bytes.data(),bytes.size());f.close();if(!f)throw std::runtime_error("Manifest");
        auto set=[](const wchar_t* key,const wchar_t* name,const std::wstring& value){
            if(RegSetKeyValueW(HKEY_CURRENT_USER,key,name,REG_SZ,value.c_str(),static_cast<DWORD>((value.size()+1)*sizeof(wchar_t)))!=ERROR_SUCCESS)throw std::runtime_error("Registry");
        };
        set(L"Software\\ChatGPTScheduler\\Catalogue",L"ExtensionId",id);set(Registry,nullptr,path.wstring());return true;
    }catch(...){error=L"Could not register the local native messaging host.";return false;}
}
}

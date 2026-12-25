#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <winhttp.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include "DesktopApp.h"
#include "Browser.h"
#include <fstream>
#include <chrono>
#include <thread>
#include <stdexcept>
#include <memory>
#include <utility>
#include <cwctype>
#pragma comment(lib,"winhttp.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"windowsapp.lib")

using namespace winrt::Windows::Data::Json;
using namespace std::chrono_literals;
namespace scheduler {
namespace {
struct Failure { std::wstring message; };
[[noreturn]] void Fail(std::wstring s){throw Failure{std::move(s)};}
void Check(bool b,const wchar_t* s){if(!b)Fail(s);}
std::wstring W(const winrt::hstring& h){return {h.c_str(),h.size()};}
IJsonValue S(std::wstring_view s){return JsonValue::CreateStringValue(winrt::hstring(s));}
IJsonValue N(double n){return JsonValue::CreateNumberValue(n);}
IJsonValue B(bool b){return JsonValue::CreateBooleanValue(b);}
JsonObject J(std::initializer_list<std::pair<const wchar_t*,IJsonValue>> fields={}) {
    JsonObject o;for(auto& [k,v]:fields)o.SetNamedValue(k,v);return o;
}
std::wstring Lower(std::wstring s){for(auto& c:s)c=static_cast<wchar_t>(towlower(c));return s;}
std::wstring Text(const JsonObject& o,const wchar_t* k){return W(o.GetNamedString(k,L""));}
std::wstring Env(const wchar_t* name){
    auto n=GetEnvironmentVariableW(name,nullptr,0);if(!n)return {};
    std::wstring s(n,L'\0');auto len=GetEnvironmentVariableW(name,s.data(),n);s.resize(len);return s;
}
std::filesystem::path Profile(Browser b){return LocalDirectory()/(b==Browser::Edge?L"EdgeProfile":L"ChromeProfile");}
std::filesystem::path Executable(Browser b){
    const wchar_t* exe=b==Browser::Edge?L"msedge.exe":L"chrome.exe";
    std::wstring key=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\";key+=exe;
    for(HKEY hive:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}){
        wchar_t value[32768]{};DWORD size=sizeof(value);
        if(RegGetValueW(hive,key.c_str(),nullptr,RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS &&
           std::filesystem::is_regular_file(value))return value;
    }
    auto tail=b==Browser::Edge?L"Microsoft\\Edge\\Application\\msedge.exe":L"Google\\Chrome\\Application\\chrome.exe";
    for(auto env:{L"ProgramFiles(x86)",L"ProgramFiles",L"LOCALAPPDATA"}){
        auto root=Env(env);if(root.empty())continue;auto p=std::filesystem::path(root)/tail;
        if(std::filesystem::is_regular_file(p))return p;
    }
    Fail(L"Selected browser is not installed or could not be located.");
}
void Launch(Browser b,const std::wstring& url){
    auto exe=Executable(b),dir=Profile(b);std::filesystem::create_directories(dir);
    Check(url.find(L'"')==url.npos,L"Invalid URL.");
    std::wstring cmd=L"\""+exe.wstring()+L"\" --user-data-dir=\""+dir.wstring()+
        L"\" --remote-debugging-port=0 --remote-debugging-address=127.0.0.1 --new-window \""+url+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    Check(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)!=FALSE,L"Browser launch failed.");
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
}
struct Internet {
    HINTERNET h=nullptr;
    Internet()=default; explicit Internet(HINTERNET v):h(v){}
    Internet(const Internet&)=delete;Internet& operator=(const Internet&)=delete;
    Internet(Internet&& other) noexcept:h(std::exchange(other.h,nullptr)){}
    Internet& operator=(Internet&& other) noexcept{if(this!=&other){if(h)WinHttpCloseHandle(h);h=std::exchange(other.h,nullptr);}return *this;}
    ~Internet(){if(h)WinHttpCloseHandle(h);}
};
Internet Session(){
    Internet s(WinHttpOpen(L"ChatGPTScheduler/0.1.0",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    Check(s.h!=nullptr,L"WinHTTP initialisation failed.");
    WinHttpSetTimeouts(s.h,3000,3000,5000,5000);return s;
}
std::string ReadHttp(HINTERNET connection,const wchar_t* path){
    Internet req(WinHttpOpenRequest(connection,L"GET",path,nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0));
    Check(req.h && WinHttpSendRequest(req.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)
          && WinHttpReceiveResponse(req.h,nullptr),L"Dedicated browser endpoint not ready.");
    DWORD status{},size=sizeof(status);
    Check(WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&status,&size,nullptr)&&status==200,L"Browser endpoint rejected request.");
    std::string out;char buf[4096];DWORD read{};
    do{Check(WinHttpReadData(req.h,buf,sizeof(buf),&read)!=FALSE,L"Browser response failed.");out.append(buf,read);Check(out.size()<1024*1024,L"Browser endpoint response too large.");}while(read);
    return out;
}
struct Endpoint{INTERNET_PORT port;std::wstring path;};
Endpoint Discover(Browser b){
    std::ifstream f(Profile(b)/L"DevToolsActivePort");std::string port,path;
    Check(bool(std::getline(f,port)&&std::getline(f,path)),L"Dedicated browser port not ready.");
    if(!path.empty()&&path.back()=='\r')path.pop_back();
    if(!port.empty()&&port.back()=='\r')port.pop_back();
    Check(!port.empty()&&port.size()<=5&&std::all_of(port.begin(),port.end(),[](char c){return c>='0'&&c<='9';}),L"Invalid dedicated browser port.");
    int n=std::stoi(port);Check(n>0&&n<=65535,L"Invalid dedicated browser port.");
    Check(path.starts_with("/devtools/browser/")&&path.size()<256,L"Invalid browser endpoint.");
    auto s=Session();Internet c(WinHttpConnect(s.h,L"127.0.0.1",static_cast<INTERNET_PORT>(n),0));
    Check(c.h!=nullptr,L"Browser connection failed.");
    auto o=JsonObject::Parse(winrt::to_hstring(ReadHttp(c.h,L"/json/version")));
    auto ws=Text(o,L"webSocketDebuggerUrl"),p=W(winrt::to_hstring(path));
    std::wstring expected=L"ws://127.0.0.1:"+std::to_wstring(n)+p;
    std::wstring expectedLocal=L"ws://localhost:"+std::to_wstring(n)+p;
    Check(ws==expected||ws==expectedLocal,L"Browser endpoint does not match isolated profile.");
    auto product=Lower(Text(o,L"Browser"));
    Check(b==Browser::Edge?product.find(L"edg/")!=product.npos:product.find(L"chrome/")!=product.npos,L"Unexpected browser product.");
    return {static_cast<INTERNET_PORT>(n),p};
}
Endpoint Ensure(Browser b){
    try{return Discover(b);}catch(...){}
    Launch(b,L"about:blank");
    for(int i=0;i<30;++i){try{return Discover(b);}catch(...){}std::this_thread::sleep_for(500ms);}
    Fail(L"Dedicated browser did not expose its verified debugging endpoint.");
}
class Cdp {
    Internet session_,conn_,socket_;
    int request_=0;
    std::wstring attached_;
public:
    explicit Cdp(const Endpoint& ep):session_(Session()),conn_(WinHttpConnect(session_.h,L"127.0.0.1",ep.port,0)){
        Check(conn_.h!=nullptr,L"Browser connection failed.");
        Internet req(WinHttpOpenRequest(conn_.h,L"GET",ep.path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0));
        Check(req.h&&WinHttpSetOption(req.h,WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,nullptr,0)&&
              WinHttpSendRequest(req.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)&&WinHttpReceiveResponse(req.h,nullptr),L"WebSocket upgrade failed.");
        socket_=Internet(WinHttpWebSocketCompleteUpgrade(req.h,0));Check(socket_.h!=nullptr,L"WebSocket connection failed.");
        DWORD timeout=5000;WinHttpSetOption(socket_.h,WINHTTP_OPTION_RECEIVE_TIMEOUT,&timeout,sizeof(timeout));
    }
    JsonObject Call(const wchar_t* method,JsonObject params=JsonObject(),bool tab=true){
        int id=++request_;
        auto q=J({{L"id",N(id)},{L"method",S(method)},{L"params",params.as<IJsonValue>()}});
        if(tab&&!attached_.empty())q.SetNamedValue(L"sessionId",S(attached_));
        auto wire=winrt::to_string(q.Stringify());
        Check(WinHttpWebSocketSend(socket_.h,WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,wire.data(),static_cast<DWORD>(wire.size()))==NO_ERROR,L"Browser command send failed.");
        const auto deadline=std::chrono::steady_clock::now()+12s;
        while(std::chrono::steady_clock::now()<deadline){
            std::string msg;for(;;){
                char b[16384];DWORD n{};WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
                Check(WinHttpWebSocketReceive(socket_.h,b,sizeof(b),&n,&type)==NO_ERROR,L"Browser response timed out or disconnected.");
                Check(type==WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE||type==WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,L"Unexpected browser response.");
                msg.append(b,n);Check(msg.size()<=16*1024*1024,L"Browser response too large.");
                if(type==WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE)break;
                Check(std::chrono::steady_clock::now()<deadline,L"Browser response timeout.");
            }
            auto o=JsonObject::Parse(winrt::to_hstring(msg));
            if(!o.HasKey(L"id")||o.GetNamedNumber(L"id")!=id)continue;
            if(o.HasKey(L"error"))Fail(L"Browser command rejected.");
            if(o.HasKey(L"result"))return o.GetNamedObject(L"result");
            return JsonObject();
        }
        Fail(L"Browser response deadline exceeded.");
    }
    std::wstring NewTab(const std::wstring& url){
        auto r=Call(L"Target.createTarget",J({{L"url",S(url)}}),false);
        auto target=Text(r,L"targetId");Check(!target.empty(),L"Browser target not created.");
        auto a=Call(L"Target.attachToTarget",J({{L"targetId",S(target)},{L"flatten",B(true)}}),false);
        attached_=Text(a,L"sessionId");Check(!attached_.empty(),L"Browser tab attachment failed.");
        Call(L"DOM.enable");Call(L"Accessibility.enable");return target;
    }
    std::wstring Url(const std::wstring& target){
        auto r=Call(L"Target.getTargetInfo",J({{L"targetId",S(target)}}),false);
        return Text(r.GetNamedObject(L"targetInfo"),L"url");
    }
    void Go(const std::wstring& url){auto r=Call(L"Page.navigate",J({{L"url",S(url)}}));Check(!r.HasKey(L"errorText"),L"Browser navigation failed.");}
    int Root(){return static_cast<int>(Call(L"DOM.getDocument",J({{L"depth",N(0)}})).GetNamedObject(L"root").GetNamedNumber(L"nodeId"));}
    std::vector<int> Find(const wchar_t* selector){
        auto r=Call(L"DOM.querySelectorAll",J({{L"nodeId",N(Root())},{L"selector",S(selector)}}));
        std::vector<int> out;for(auto const& x:r.GetNamedArray(L"nodeIds"))out.push_back(static_cast<int>(x.GetNumber()));return out;
    }
    std::wstring Attr(int node,const wchar_t* name){
        auto r=Call(L"DOM.getAttributes",J({{L"nodeId",N(node)}})).GetNamedArray(L"attributes");
        for(uint32_t i=0;i+1<r.Size();i+=2)if(r.GetStringAt(i)==name)return W(r.GetStringAt(i+1));
        return {};
    }
    JsonObject Describe(int node){return Call(L"DOM.describeNode",J({{L"nodeId",N(node)},{L"depth",N(-1)}})).GetNamedObject(L"node");}
    static void CollectText(JsonObject n,std::wstring& t){
        if(n.GetNamedNumber(L"nodeType",0)==3)t+=Text(n,L"nodeValue");
        if(n.HasKey(L"children"))for(auto const& x:n.GetNamedArray(L"children"))CollectText(x.GetObject(),t);
    }
    std::wstring NodeText(int node){std::wstring s;CollectText(Describe(node),s);return s;}
    std::optional<std::wstring> EditorValue(int node){
        auto r=Call(L"Accessibility.getPartialAXTree",J({{L"nodeId",N(node)},{L"fetchRelatives",B(false)}}));
        for(auto const& v:r.GetNamedArray(L"nodes")){
            auto o=v.GetObject();if(o.HasKey(L"value")){
                auto obj=o.GetNamedObject(L"value");if(obj.HasKey(L"value")&&obj.GetNamedValue(L"value").ValueType()==JsonValueType::String)return Text(obj,L"value");
            }
        }return {};
    }
    struct Control{std::wstring name,role;int backend;};
    std::vector<Control> Controls(){
        std::vector<Control> out;auto r=Call(L"Accessibility.getFullAXTree");
        for(auto const& x:r.GetNamedArray(L"nodes")){
            auto o=x.GetObject();if(o.GetNamedBoolean(L"ignored",false)||!o.HasKey(L"backendDOMNodeId")||!o.HasKey(L"name")||!o.HasKey(L"role"))continue;
            auto name=Text(o.GetNamedObject(L"name"),L"value"),role=Text(o.GetNamedObject(L"role"),L"value");
            if(name.empty())continue;out.push_back({name,role,static_cast<int>(o.GetNamedNumber(L"backendDOMNodeId"))});
        }return out;
    }
    static bool HasBackend(const JsonObject& node,int hit){
        if(static_cast<int>(node.GetNamedNumber(L"backendNodeId",0))==hit)return true;
        if(node.HasKey(L"children"))for(auto const& c:node.GetNamedArray(L"children"))if(HasBackend(c.GetObject(),hit))return true;
        return false;
    }
    bool IsShown(int node){
        try{
            auto r=Call(L"DOM.getBoxModel",J({{L"nodeId",N(node)}})).GetNamedObject(L"model");
            return r.GetNamedNumber(L"width",0)>0 && r.GetNamedNumber(L"height",0)>0;
        }catch(...){return false;}
    }
    std::wstring BackendAttr(int backend,const wchar_t* name){
        auto node=Call(L"DOM.describeNode",J({{L"backendNodeId",N(backend)},{L"depth",N(0)}})).GetNamedObject(L"node");
        if(!node.HasKey(L"attributes"))return {};
        auto a=node.GetNamedArray(L"attributes");
        for(uint32_t i=0;i+1<a.Size();i+=2)if(a.GetStringAt(i)==name)return W(a.GetStringAt(i+1));
        return {};
    }
    void Click(int id,bool backend=false){
        const auto key=backend?L"backendNodeId":L"nodeId";
        Call(L"DOM.scrollIntoViewIfNeeded",J({{key,N(id)}}));
        auto q=Call(L"DOM.getBoxModel",J({{key,N(id)}})).GetNamedObject(L"model").GetNamedArray(L"content");
        Check(q.Size()==8,L"Invalid control bounds.");double x=0,y=0;
        for(uint32_t i=0;i<8;i+=2){x+=q.GetNumberAt(i)/4;y+=q.GetNumberAt(i+1)/4;}
        Check(x>=0&&y>=0,L"Control is not in visible viewport.");
        auto hit=Call(L"DOM.getNodeForLocation",J({{L"x",N(static_cast<int>(x))},{L"y",N(static_cast<int>(y))},{L"includeUserAgentShadowDOM",B(false)}}));
        auto targetNode=Call(L"DOM.describeNode",J({{key,N(id)},{L"depth",N(-1)}})).GetNamedObject(L"node");
        Check(HasBackend(targetNode,static_cast<int>(hit.GetNamedNumber(L"backendNodeId",0))),L"Target control is obstructed or changed; click not performed.");
        Call(L"Input.dispatchMouseEvent",J({{L"type",S(L"mousePressed")},{L"x",N(x)},{L"y",N(y)},{L"button",S(L"left")},{L"clickCount",N(1)}}));
        Call(L"Input.dispatchMouseEvent",J({{L"type",S(L"mouseReleased")},{L"x",N(x)},{L"y",N(y)},{L"button",S(L"left")},{L"clickCount",N(1)}}));
    }
    void Enter(int node,const std::wstring& text){
        Call(L"DOM.focus",J({{L"nodeId",N(node)}}));Call(L"Input.insertText",J({{L"text",S(text)}}));
    }
};
std::wstring Absolute(std::wstring url){if(url.starts_with(L"/")&&!url.starts_with(L"//"))return L"https://chatgpt.com"+url;return url;}
bool IsExactChoice(const std::wstring& n,const std::wstring& value){
    auto a=Lower(n),b=Lower(value);return a==b||a==b+L" (selected)"||a==b+L", selected";
}
bool Selected(Cdp& d,const Cdp::Control& c,const std::wstring& label,const std::wstring& value){
    auto a=Lower(c.name),b=Lower(value),l=Lower(label);
    if(c.role!=L"button")return false;
    // Only exact labels or explicit selector's current value. No partial model match.
    return (a==b && ((l==L"model selector" && d.BackendAttr(c.backend,L"data-testid")==L"model-switcher-dropdown-button") ||
                          (l==L"reasoning effort" && d.BackendAttr(c.backend,L"data-testid")==L"reasoning-effort-button"))) ||
           a==l+L": "+b||a==l+L", current model is "+b||
           a==l+L", current value is "+b||a==l+L", current reasoning effort is "+b;
}
bool VerifyChoice(Cdp& d,const std::wstring& label,const std::wstring& value){
    int matches=0;for(auto const& c:d.Controls())if(Selected(d,c,label,value))++matches;return matches==1;
}
void Choose(Cdp& d,const std::wstring& label,const std::wstring& value){
    if(VerifyChoice(d,label,value))return;
    auto controls=d.Controls();std::vector<int> picker;
    auto l=Lower(label);
    for(auto const& c:controls)if(c.role==L"button"){
        auto a=Lower(c.name);if(a==l||a.starts_with(l+L": ")||a.starts_with(l+L", current ")||
           (l==L"model selector"&&d.BackendAttr(c.backend,L"data-testid")==L"model-switcher-dropdown-button")||
           (l==L"reasoning effort"&&d.BackendAttr(c.backend,L"data-testid")==L"reasoning-effort-button"))picker.push_back(c.backend);
    }
    Check(picker.size()==1,L"Cannot uniquely identify the requested model or reasoning selector; no prompt submitted.");
    d.Click(picker[0],true);std::this_thread::sleep_for(350ms);
    std::vector<int> choices;for(auto const& c:d.Controls())
        if((c.role==L"menuitem"||c.role==L"menuitemradio"||c.role==L"option"||c.role==L"button")&&IsExactChoice(c.name,value))choices.push_back(c.backend);
    Check(choices.size()==1,L"Requested model or reasoning value is not uniquely available; no prompt submitted.");
    d.Click(choices[0],true);std::this_thread::sleep_for(400ms);
    Check(VerifyChoice(d,label,value),L"Selected model or reasoning value could not be verified; no prompt submitted.");
}
std::optional<ChatUrl> WaitUrl(Cdp& d,const std::wstring& target){
    for(int i=0;i<20;++i){auto u=ParseUrl(d.Url(target));if(u)return u;std::this_thread::sleep_for(500ms);}return {};
}
bool SameChat(const ChatUrl& wanted,const ChatUrl& actual,const ChatUrl& project){
    return !wanted.conversation.empty()&&wanted.conversation==actual.conversation&&
        (actual.project.empty()||SameProject(actual,project));
}
std::wstring Normal(std::wstring s){
    for(size_t p=0;(p=s.find(L"\r\n",p))!=s.npos;)s.replace(p,2,L"\n");return s;
}
}
std::filesystem::path LocalDirectory(){
    PWSTR p=nullptr;Check(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&p)),L"Local application data unavailable.");
    std::filesystem::path d(p);CoTaskMemFree(p);d/=L"ChatGPTScheduler";std::filesystem::create_directories(d);return d;
}
bool OpenBrowser(Browser kind,const std::wstring& url,std::wstring& error){
    if(kind==Browser::DesktopApp){error=L"Open ChatGPT Windows app manually, then use Browser > Inspect ChatGPT app.";return false;}
    try{
        auto parsed=ParseUrl(url);
        Check(url==L"https://chatgpt.com/"||parsed.has_value(),L"Only verified ChatGPT project/conversation URLs are allowed.");
        Launch(kind,parsed?parsed->canonical:url);return true;
    }catch(const Failure& f){error=f.message;}catch(...){error=L"Browser launch failed.";}return false;
}
Result RunJob(const Job& job){
    if(job.browser==Browser::DesktopApp)return RunDesktopJob(job);
    bool clickStarted=false;
    try{
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment{~Apartment(){winrt::uninit_apartment();}} apartment;
        Check(ValidJob(job),L"Invalid project, target or task settings.");
        auto project=*ParseUrl(job.projectUrl);
        Cdp d(Ensure(job.browser));
        auto tab=d.NewTab(project.canonical);
        auto page=WaitUrl(d,tab);
        Check(page&&SameProject(*page,project)&&page->conversation.empty(),L"Cannot verify project page. Sign in separately if required.");
        std::optional<ChatUrl> chosen;
        if(!job.latest)chosen=ParseUrl(job.chatUrl);
        // Discover conversation links only in the project main content, not the global sidebar.
        // First displayed conversation is treated as latest only after a unique scoped project-page match.
        bool found=false;
        for(int attempt=0;attempt<16&&!found;++attempt){
            auto links=d.Find(L"main a[href*='/c/']");
            for(int node:links){
                if(!d.IsShown(node))continue;
                auto u=ParseUrl(Absolute(d.Attr(node,L"href")));
                if(!u||u->conversation.empty()||(!u->project.empty()&&!SameProject(*u,project)))continue;
                if(job.latest){chosen=u;found=true;break;}
                if(chosen&&u->conversation==chosen->conversation){found=true;break;}
            }
            if(!found)std::this_thread::sleep_for(500ms);
        }
        Check(chosen&&found,L"Could not verify conversation membership in the project view. No prompt sent.");
        d.Go(chosen->canonical);
        bool loaded=false;
        for(int i=0;i<24;++i){
            auto u=ParseUrl(d.Url(tab));
            if(u&&SameChat(*chosen,*u,project)&&d.Find(L"#prompt-textarea").size()==1){loaded=true;break;}
            std::this_thread::sleep_for(500ms);
        }
        Check(loaded,L"Conversation did not load with the expected identity and composer.");
        Choose(d,L"Model selector",job.task.model);
        Choose(d,L"Reasoning effort",job.task.effort);
        const auto u=ParseUrl(d.Url(tab));Check(u&&SameChat(*chosen,*u,project),L"Conversation changed after model selection.");
        auto editor=d.Find(L"#prompt-textarea");Check(editor.size()==1,L"Composer is ambiguous.");
        const auto existing=d.EditorValue(editor[0]);Check(d.NodeText(editor[0]).empty()&&(!existing||existing->empty()),L"Composer contains an existing draft. Not modified.");
        auto count=d.Find(L"[data-message-author-role='user']").size();
        d.Enter(editor[0],Normal(job.task.prompt));
        auto value=d.EditorValue(editor[0]);
        Check((value&&Normal(*value)==Normal(job.task.prompt))||Normal(d.NodeText(editor[0]))==Normal(job.task.prompt),L"Inserted prompt could not be verified. Draft left in browser; no submission.");
        Check(VerifyChoice(d,L"Model selector",job.task.model)&&VerifyChoice(d,L"Reasoning effort",job.task.effort),L"Model or reasoning changed; draft left unsent.");
        auto finalUrl=ParseUrl(d.Url(tab));Check(finalUrl&&SameChat(*chosen,*finalUrl,project),L"Target changed; draft left unsent.");
        auto send=d.Find(L"button[data-testid='send-button']");Check(send.size()==1,L"Send control unavailable; draft left unsent.");
        auto label=Lower(d.Attr(send[0],L"aria-label"));Check(label==L"send prompt"||label==L"send message"||label==L"send",L"Send control identity not verified.");
        auto attrs=d.Call(L"DOM.getAttributes",J({{L"nodeId",N(send[0])}})).GetNamedArray(L"attributes");
        for(uint32_t i=0;i+1<attrs.Size();i+=2)Check(attrs.GetStringAt(i)!=L"disabled"&&!(attrs.GetStringAt(i)==L"aria-disabled"&&attrs.GetStringAt(i+1)==L"true"),L"Send control disabled.");
        clickStarted=true;d.Click(send[0]);
        for(int i=0;i<20;++i){
            auto messages=d.Find(L"[data-message-author-role='user']");
            if(messages.size()>count&&Normal(d.NodeText(messages.back()))==Normal(job.task.prompt))
                return {JobState::Submitted,L"Submission observed in target conversation. Response completion not monitored."};
            std::this_thread::sleep_for(500ms);
        }
        return {JobState::Uncertain,L"Send attempted once; confirmation not observed. Inspect the conversation; never retried."};
    }catch(const Failure& f){return {clickStarted?JobState::Uncertain:JobState::Failed,f.message};}
    catch(...){return {clickStarted?JobState::Uncertain:JobState::Failed,clickStarted?L"Browser disconnected after send attempt. Inspect chat; no retry.":L"Browser command failed; no submission attempted."};}
}
}

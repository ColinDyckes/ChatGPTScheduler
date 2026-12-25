#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <UIAutomation.h>
#include <wrl/client.h>
#include <oleauto.h>
#include <fstream>
#include <chrono>
#include <thread>
#include <filesystem>
#include <iterator>
#include "Browser.h"
#include "DesktopApp.h"
#pragma comment(lib,"uiautomationcore.lib")
#pragma comment(lib,"oleaut32.lib")
using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

namespace scheduler {
namespace {
using Element=ComPtr<IUIAutomationElement>;
struct Failure { const wchar_t* message; };
void Check(bool ok,const wchar_t* msg){if(!ok)throw Failure{msg};}
struct Apartment {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~Apartment(){if(SUCCEEDED(hr))CoUninitialize();}
};
struct Log {
    std::filesystem::path path=LocalDirectory()/L"DesktopAppDiagnostic.txt";
    std::ofstream out{path,std::ios::binary|std::ios::trunc};
    void line(std::wstring s){
        for(auto& c:s)if(c==L'\r'||c==L'\n'||c==L'\t')c=L' ';
        int count=WideCharToMultiByte(CP_UTF8,0,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);
        if(count>0){std::string bytes(static_cast<size_t>(count),'\0');
            WideCharToMultiByte(CP_UTF8,0,s.data(),static_cast<int>(s.size()),bytes.data(),count,nullptr,nullptr);out<<bytes;}
        out<<"\n";out.flush();
    }
};
std::wstring Str(BSTR b){std::wstring s=b?std::wstring(b,SysStringLen(b)):L"";SysFreeString(b);return s;}
std::wstring Name(const Element& e){BSTR b=nullptr;e->get_CurrentName(&b);return Str(b);}
std::wstring Id(const Element& e){BSTR b=nullptr;e->get_CurrentAutomationId(&b);return Str(b);}
std::wstring Class(const Element& e){BSTR b=nullptr;e->get_CurrentClassName(&b);return Str(b);}
CONTROLTYPEID Type(const Element& e){CONTROLTYPEID t=0;e->get_CurrentControlType(&t);return t;}
bool Enabled(const Element& e){BOOL b=FALSE;return SUCCEEDED(e->get_CurrentIsEnabled(&b))&&b;}
bool Visible(const Element& e){BOOL b=TRUE;return SUCCEEDED(e->get_CurrentIsOffscreen(&b))&&!b;}
template<class T> ComPtr<T> Pattern(const Element& e,PATTERNID id){
    ComPtr<T> p;e->GetCurrentPatternAs(id,__uuidof(T),reinterpret_cast<void**>(p.GetAddressOf()));return p;
}
std::optional<std::wstring> Value(const Element& e){
    if(auto p=Pattern<IUIAutomationValuePattern>(e,UIA_ValuePatternId)){
        BSTR b=nullptr;if(SUCCEEDED(p->get_CurrentValue(&b)))return Str(b);SysFreeString(b);
    }
    return {};
}
std::optional<ChatUrl> Url(const Element& e){
    if(auto v=Value(e))if(auto u=ParseUrl(*v))return u;
    if(auto p=Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId)){
        BSTR b=nullptr;if(SUCCEEDED(p->get_CurrentValue(&b)))return ParseUrl(Str(b));SysFreeString(b);
    }
    return {};
}
bool SameTarget(const ChatUrl& a,const ChatUrl& b){
    // Only scoped URLs prove project membership in this experimental route.
    return SameProject(a,b)&&a.conversation==b.conversation;
}
bool IsAppWindow(HWND hwnd){
    if(!IsWindowVisible(hwnd)||GetWindow(hwnd,GW_OWNER))return false;
    DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
    HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!h)return false;
    wchar_t image[32768]{};DWORD n=static_cast<DWORD>(std::size(image));
    bool ok=QueryFullProcessImageNameW(h,0,image,&n)!=FALSE;
    CloseHandle(h);
    return ok&&_wcsicmp(std::filesystem::path(image).filename().c_str(),L"ChatGPT.exe")==0;
}
BOOL CALLBACK EnumApp(HWND hwnd,LPARAM arg){
    if(IsAppWindow(hwnd))reinterpret_cast<std::vector<HWND>*>(arg)->push_back(hwnd);
    return TRUE;
}
struct Desktop {
    ComPtr<IUIAutomation> automation;
    Element root;
    HWND window{};
    Log& log;
    explicit Desktop(Log& l):log(l){
        HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
        wchar_t desktopName[128]{};DWORD needed=0;
        bool unlocked=input&&GetUserObjectInformationW(input,UOI_NAME,desktopName,sizeof(desktopName),&needed)&&_wcsicmp(desktopName,L"Default")==0;
        if(input)CloseDesktop(input);
        Check(unlocked,L"Interactive Windows desktop is not available; unlock Windows.");
        std::vector<HWND> found;EnumWindows(EnumApp,reinterpret_cast<LPARAM>(&found));
        log.line(L"Visible ChatGPT.exe top-level windows: "+std::to_wstring(found.size()));
        Check(found.size()==1,L"Open the main ChatGPT Windows app and close its companion window; exactly one window is required.");
        window=found[0];
        Check(!IsIconic(window),L"Restore the ChatGPT app before this experimental inspection.");
        Check(SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(automation.GetAddressOf()))),L"Cannot initialise Windows UI Automation.");
        ComPtr<IUIAutomation2> a2;if(SUCCEEDED(automation.As(&a2))){
            a2->put_ConnectionTimeout(2000);a2->put_TransactionTimeout(3000);
        }
        Check(SUCCEEDED(automation->ElementFromHandle(window,root.GetAddressOf()))&&root,L"Cannot access ChatGPT accessibility tree.");
    }
    std::vector<Element> Scan(const Element& from,bool strict=true){
        ComPtr<IUIAutomationCondition> cond;
        Check(SUCCEEDED(automation->get_ControlViewCondition(cond.GetAddressOf())),L"Cannot create UIA condition.");
        ComPtr<IUIAutomationElementArray> arr;
        Check(SUCCEEDED(from->FindAll(TreeScope_Descendants,cond.Get(),arr.GetAddressOf()))&&arr,L"Cannot enumerate ChatGPT controls.");
        int n=0;Check(SUCCEEDED(arr->get_Length(&n)),L"Cannot count ChatGPT controls.");
        if(strict)Check(n<=1600,L"Accessibility tree too large to verify safely.");
        std::vector<Element> v;for(int i=0;i<std::min(n,1600);++i){
            Element e;if(SUCCEEDED(arr->GetElement(i,e.GetAddressOf()))&&e)v.push_back(e);
        }
        if(!strict)log.line(L"UIA descendants: "+std::to_wstring(n)+(n>1600?L" (truncated)":L""));
        return v;
    }
    void Dump(){
        log.line(L"Local diagnostic: interactive labels may include private project/chat names. No composer values or transcript text recorded.");
        for(auto& e:Scan(root,false)){
            auto t=Type(e);
            if(t!=UIA_ButtonControlTypeId&&t!=UIA_HyperlinkControlTypeId&&t!=UIA_EditControlTypeId&&
                t!=UIA_DocumentControlTypeId&&t!=UIA_MenuItemControlTypeId&&t!=UIA_ListItemControlTypeId&&
                t!=UIA_ComboBoxControlTypeId&&t!=UIA_TabItemControlTypeId&&t!=UIA_TreeItemControlTypeId&&
                t!=UIA_GroupControlTypeId&&t!=UIA_PaneControlTypeId)continue;
            std::wstring s=L"type="+std::to_wstring(t)+L" visible="+std::to_wstring(Visible(e))+L" enabled="+std::to_wstring(Enabled(e));
            s+=L" class="+Class(e).substr(0,100)+L" id="+Id(e).substr(0,120);
            if(t!=UIA_EditControlTypeId&&t!=UIA_DocumentControlTypeId&&t!=UIA_GroupControlTypeId&&t!=UIA_PaneControlTypeId)
                s+=L" name="+Name(e).substr(0,120);
            if(Pattern<IUIAutomationInvokePattern>(e,UIA_InvokePatternId))s+=L" Invoke";
            if(Pattern<IUIAutomationValuePattern>(e,UIA_ValuePatternId))s+=L" Value";
            if(Pattern<IUIAutomationTextPattern>(e,UIA_TextPatternId))s+=L" Text";
            if(Pattern<IUIAutomationSelectionItemPattern>(e,UIA_SelectionItemPatternId))s+=L" SelectionItem";
            if(Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId))s+=L" Legacy";
            if((t==UIA_DocumentControlTypeId||t==UIA_HyperlinkControlTypeId)&&Url(e))s+=L" scoped-or-chat-url-present";
            log.line(s);
        }
    }
    bool Current(const ChatUrl& wanted){
        int docs=0,matched=0;
        for(auto& e:Scan(root))if(Type(e)==UIA_DocumentControlTypeId&&Visible(e)){
            if(auto u=Url(e)){++docs;if(SameTarget(*u,wanted))++matched;}
        }
        return docs==1&&matched==1;
    }
    Element Unique(const std::vector<Element>& all,const auto& predicate){
        Element found;for(auto& e:all)if(Visible(e)&&Enabled(e)&&predicate(e)){
            Check(!found,L"Multiple matching UI controls; stopped safely.");found=e;
        }
        Check(static_cast<bool>(found),L"Required UI control not exposed or disabled.");return found;
    }
    void Invoke(const Element& e){auto p=Pattern<IUIAutomationInvokePattern>(e,UIA_InvokePatternId);
        Check(p&&SUCCEEDED(p->Invoke()),L"UI Automation Invoke failed.");}
    void Navigate(const ChatUrl& target){
        if(Current(target))return;
        auto link=Unique(Scan(root),[&](auto& e){auto u=Type(e)==UIA_HyperlinkControlTypeId?Url(e):std::optional<ChatUrl>{};return u&&SameTarget(*u,target);});
        Invoke(link);for(int i=0;i<15;++i){std::this_thread::sleep_for(400ms);if(Current(target))return;}
        throw Failure{L"Cannot verify current app document URL after navigation."};
    }
    Element MainContent(){
        return Unique(Scan(root),[](auto& e){
            VARIANT v;VariantInit(&v);HRESULT hr=e->GetCurrentPropertyValue(UIA_LandmarkTypePropertyId,&v);
            bool match=SUCCEEDED(hr)&&v.vt==VT_I4&&v.lVal==UIA_MainLandmarkTypeId;VariantClear(&v);return match;
        });
    }
    ChatUrl Latest(const ChatUrl& project){
        Navigate(project);
        for(auto& e:Scan(MainContent()))if(Type(e)==UIA_HyperlinkControlTypeId&&Visible(e))
            if(auto u=Url(e);u&&SameProject(*u,project)&&!u->conversation.empty())return *u;
        throw Failure{L"Cannot identify a scoped conversation in the project main content."};
    }
    bool Selected(const std::wstring& label,const std::wstring& choice){
        int count=0;for(auto& e:Scan(root))if(Type(e)==UIA_ButtonControlTypeId&&Visible(e)){
            auto n=Name(e);if(n==label+L": "+choice||n==label+L", current "+choice)++count;
        }
        return count==1;
    }
    void Choose(const std::wstring& label,const std::wstring& choice){
        if(Selected(label,choice))return;
        auto picker=Unique(Scan(root),[&](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==label||n.starts_with(label+L": ")||n.starts_with(label+L", current "));});
        Invoke(picker);std::this_thread::sleep_for(400ms);
        auto option=Unique(Scan(root),[&](auto& e){auto t=Type(e);return (t==UIA_MenuItemControlTypeId||t==UIA_ListItemControlTypeId||t==UIA_RadioButtonControlTypeId)&&Name(e)==choice;});
        Invoke(option);std::this_thread::sleep_for(400ms);
        Check(Selected(label,choice),L"Cannot verify selected model or reasoning effort.");
    }
    Element Composer(){return Unique(Scan(root),[](auto& e){auto n=Name(e);return Type(e)==UIA_EditControlTypeId&&(n==L"Message ChatGPT"||n==L"Ask anything"||Id(e)==L"prompt-textarea");});}
};
}
bool InspectDesktopApp(std::wstring& message){
    try{
        Apartment a;Check(SUCCEEDED(a.hr),L"COM initialization failed.");
        Log log;Check(log.out.good(),L"Cannot open diagnostic file.");
        bool ok=true;try{Desktop d(log);d.Dump();message=L"Read-only UIA inspection completed.\n"; }
        catch(const Failure& f){ok=false;log.line(f.message);message=f.message;message+=L"\n";}
        message+=log.path.wstring();return ok;
    }catch(...){message=L"Could not produce UI Automation diagnostic.";return false;}
}
Result RunDesktopJob(const Job& job){
    bool attempted=false;
    try{
        Apartment a;Check(SUCCEEDED(a.hr),L"COM initialization failed.");
        Log log;Check(log.out.good(),L"Cannot open diagnostic file.");
        try{
            Check(ValidJob(job),L"Invalid project, conversation or task.");
            Desktop d(log);d.Dump();
            auto project=*ParseUrl(job.projectUrl);
            auto target=job.latest?d.Latest(project):*ParseUrl(job.chatUrl);
            Check(SameProject(project,target),L"App route requires an explicitly project-scoped conversation URL.");
            d.Navigate(target);log.line(L"Verified scoped document identity.");
            d.Choose(L"Model selector",job.task.model);d.Choose(L"Reasoning effort",job.task.effort);
            Check(d.Current(target),L"App conversation changed before editing.");
            auto edit=d.Composer();auto old=Value(edit);
            Check(old&&old->empty(),L"Cannot verify empty app composer; no draft changed.");
            auto pattern=Pattern<IUIAutomationValuePattern>(edit,UIA_ValuePatternId);
            BOOL ro=TRUE;Check(pattern&&SUCCEEDED(pattern->get_CurrentIsReadOnly(&ro))&&!ro,L"Composer does not support writable UIA Value.");
            Check(SUCCEEDED(pattern->SetValue(job.task.prompt.c_str())),L"Cannot insert prompt; inspect draft.");
            auto entered=Value(d.Composer());Check(entered&&*entered==job.task.prompt,L"App draft not verified; left unsent.");
            auto send=d.Unique(d.Scan(d.root),[](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==L"Send prompt"||n==L"Send message"||n==L"Send");});
            auto invoke=Pattern<IUIAutomationInvokePattern>(send,UIA_InvokePatternId);
            Check(invoke&&d.Current(target)&&d.Selected(L"Model selector",job.task.model)&&d.Selected(L"Reasoning effort",job.task.effort),L"Final app target or controls not verified; draft left unsent.");
            auto final=Value(d.Composer());Check(final&&*final==job.task.prompt,L"Final app prompt changed; left unsent.");
            // Mark before invoking, never repeat after this point. UIA cannot yet reliably prove delivery.
            log.line(L"Attempting one Send Invoke; no auto retry.");
            attempted=true;HRESULT hr=invoke->Invoke();
            log.line(SUCCEEDED(hr)?L"Send Invoke returned success; delivery not verified.":L"Send Invoke failed; delivery uncertain.");
            return {JobState::Uncertain,L"App Send attempted once. Inspect the conversation; delivery not verified and never retried."};
        }catch(const Failure& f){log.line(f.message);return {attempted?JobState::Uncertain:JobState::Failed,f.message};}
    }catch(...){return {attempted?JobState::Uncertain:JobState::Failed,L"App automation failed; inspect local diagnostic. No automatic retry."};}
}
}

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <UIAutomation.h>
#include <wrl/client.h>
#include <oleauto.h>
#include <oleacc.h>
#include <servprov.h>
#include <fstream>
#include <chrono>
#include <thread>
#include <filesystem>
#include <iterator>
#include "Browser.h"
#include "DesktopApp.h"
#pragma comment(lib,"uiautomationcore.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"oleacc.lib")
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
// AccessibleObjectFromWindow requests WM_GETOBJECT through the documented MSAA API.
// Only probe HWNDs belonging to the already identified app window subtree.
struct ChildWindow {
    HWND hwnd{};
    std::wstring klass;
};
std::wstring WindowClass(HWND hwnd){
    wchar_t name[256]{};GetClassNameW(hwnd,name,static_cast<int>(std::size(name)));return name;
}
BOOL CALLBACK EnumAppChild(HWND hwnd,LPARAM arg){
    auto& children=*reinterpret_cast<std::vector<ChildWindow>*>(arg);
    if(children.size()>=128)return FALSE;
    children.push_back({hwnd,WindowClass(hwnd)});return TRUE;
}
bool RendererClass(const std::wstring& name){return name==L"Chrome_RenderWidgetHostHWND";}
bool HasIA2(const ComPtr<IAccessible>& accessible){
    // Standard IAccessible2 IID; probe availability only, no third-party runtime/header.
    static const GUID ia2={0xe89f726e,0xc4f4,0x4c19,{0xbb,0x19,0xb6,0x47,0xd7,0xfa,0x84,0x78}};
    ComPtr<IUnknown> ext;
    if(SUCCEEDED(accessible.Get()->QueryInterface(ia2,reinterpret_cast<void**>(ext.GetAddressOf())))&&ext)return true;
    ComPtr<IServiceProvider> service;
    if(FAILED(accessible.As(&service))||!service)return false;
    return SUCCEEDED(service->QueryService(IID_IAccessible,ia2,reinterpret_cast<void**>(ext.ReleaseAndGetAddressOf())))&&ext;
}
bool InteractiveRole(long role){
    return role==ROLE_SYSTEM_PUSHBUTTON||role==ROLE_SYSTEM_LINK||role==ROLE_SYSTEM_MENUITEM||
        role==ROLE_SYSTEM_LISTITEM||role==ROLE_SYSTEM_RADIOBUTTON||role==ROLE_SYSTEM_CHECKBUTTON||
        role==ROLE_SYSTEM_COMBOBOX||role==ROLE_SYSTEM_PAGETAB||role==ROLE_SYSTEM_OUTLINEITEM;
}
struct MsaaBudget {int nodes=0;int documents=0;int ia2Objects=0;bool truncated=false;};
void MsaaNode(const ComPtr<IAccessible>& a,VARIANT child,int depth,MsaaBudget& budget,Log& log,bool detail){
    if(budget.nodes>=320||depth>20){budget.truncated=true;return;}
    ++budget.nodes;
    VARIANT role;VariantInit(&role);
    long r=0;if(SUCCEEDED(a->get_accRole(child,&role))&&role.vt==VT_I4)r=role.lVal;VariantClear(&role);
    const bool self=child.vt==VT_I4&&child.lVal==CHILDID_SELF;
    bool ia2=self&&(depth==0||r==ROLE_SYSTEM_DOCUMENT)&&HasIA2(a);
    if(ia2)++budget.ia2Objects;
    if(r==ROLE_SYSTEM_DOCUMENT)++budget.documents;
    if(detail&&(depth==0||r==ROLE_SYSTEM_DOCUMENT||InteractiveRole(r)||r==ROLE_SYSTEM_TEXT)){
        std::wstring line=L"MSAA depth="+std::to_wstring(depth)+L" role="+std::to_wstring(r);
        if(ia2)line+=L" IA2";
        // Never retrieve text/edit/document names or values: they can contain chat content.
        if(InteractiveRole(r)){BSTR b=nullptr;if(SUCCEEDED(a->get_accName(child,&b)))line+=L" name="+Str(b).substr(0,120);else SysFreeString(b);}
        log.line(line);
    }
    if(!self)return;
    long count=0;
    if(FAILED(a->get_accChildCount(&count))||count<=0)return;
    long requested=std::min<long>(count,320-budget.nodes);
    if(requested<count)budget.truncated=true;
    if(requested<=0)return;
    std::vector<VARIANT> children(static_cast<size_t>(requested));
    for(auto& v:children)VariantInit(&v);
    long got=0;
    HRESULT hr=AccessibleChildren(a.Get(),0,requested,children.data(),&got);
    if(SUCCEEDED(hr)){
        for(long i=0;i<std::min(got,requested);++i){
            auto& v=children[static_cast<size_t>(i)];
            if(budget.nodes>=320){budget.truncated=true;break;}
            if(v.vt==VT_DISPATCH&&v.pdispVal){
                ComPtr<IAccessible> nested;
                if(SUCCEEDED(v.pdispVal->QueryInterface(IID_PPV_ARGS(nested.GetAddressOf())))&&nested){
                    VARIANT own;VariantInit(&own);own.vt=VT_I4;own.lVal=CHILDID_SELF;
                    MsaaNode(nested,own,depth+1,budget,log,detail);
                }
            }else if(v.vt==VT_I4&&v.lVal!=CHILDID_SELF)MsaaNode(a,v,depth+1,budget,log,detail);
        }
    }
    for(auto& v:children)VariantClear(&v);
}
ComPtr<IAccessible> RequestMsaa(HWND hwnd,Log& log){
    ComPtr<IAccessible> a;
    DWORD_PTR result=0;
    if(!SendMessageTimeoutW(hwnd,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,500,&result)){
        log.line(L"MSAA request skipped: child window not responsive.");return a;
    }
    const HRESULT hr=AccessibleObjectFromWindow(hwnd,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,reinterpret_cast<void**>(a.GetAddressOf()));
    log.line(L"MSAA OBJID_CLIENT "+WindowClass(hwnd)+L" HRESULT="+std::to_wstring(static_cast<long>(hr))+(a?L" object present":L" no object"));
    return a;
}
struct Desktop {
    ComPtr<IUIAutomation> automation;
    Element root;
    HWND window{};
    std::vector<ChildWindow> children;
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
        DiscoverRenderer();
    }
    std::vector<Element> Scan(const Element& from,bool strict=true,bool raw=false){
        ComPtr<IUIAutomationCondition> cond;
        Check(SUCCEEDED(raw?automation->CreateTrueCondition(cond.GetAddressOf()):automation->get_ControlViewCondition(cond.GetAddressOf())),L"Cannot create UIA condition.");
        ComPtr<IUIAutomationElementArray> arr;
        Check(SUCCEEDED(from->FindAll(TreeScope_Descendants,cond.Get(),arr.GetAddressOf()))&&arr,L"Cannot enumerate ChatGPT controls.");
        int n=0;Check(SUCCEEDED(arr->get_Length(&n)),L"Cannot count ChatGPT controls.");
        if(strict)Check(n<=1600,L"Accessibility tree too large to verify safely.");
        std::vector<Element> v;for(int i=0;i<std::min(n,1600);++i){
            Element e;if(SUCCEEDED(arr->GetElement(i,e.GetAddressOf()))&&e)v.push_back(e);
            else if(strict)throw Failure{L"Accessibility tree changed during scan; stopped safely."};
        }
        if(!strict)log.line(std::wstring(raw?L"UIA raw descendants: ":L"UIA control descendants: ")+std::to_wstring(n)+(n>1600?L" (truncated)":L""));
        return v;
    }
    Element FromWindow(HWND hwnd){
        Element e;automation->ElementFromHandle(hwnd,e.GetAddressOf());return e;
    }
    int Documents(const Element& e,bool raw=false){
        if(!e)return -1;
        try{
            int n=Type(e)==UIA_DocumentControlTypeId&&Visible(e)?1:0;
            for(auto& x:Scan(e,true,raw))if(Type(x)==UIA_DocumentControlTypeId&&Visible(x))++n;
            return n;
        }catch(const Failure& f){log.line(f.message);return -1;}
    }
    void DiscoverRenderer(){
        log.line(L"V0.1.2 renderer probe (read-only accessibility requests).");
        EnumChildWindows(window,EnumAppChild,reinterpret_cast<LPARAM>(&children));
        log.line(L"Child HWNDs: "+std::to_wstring(children.size())+(children.size()>=128?L" (capped)":L""));
        for(auto& c:children){
            DWORD pid=0;GetWindowThreadProcessId(c.hwnd,&pid);
            log.line(L"HWND class="+c.klass+L" pid="+std::to_wstring(pid)+L" visible="+std::to_wstring(IsWindowVisible(c.hwnd)!=FALSE));
        }
        auto initial=Documents(root);
        log.line(L"Outer UIA documents before MSAA request: "+std::to_wstring(initial));
        // Normal accessibility requests can activate Chromium's previously dormant renderer.
        std::vector<HWND> probe{window};
        for(auto& c:children)if(RendererClass(c.klass)&&probe.size()<5)probe.push_back(c.hwnd);
        std::vector<ComPtr<IAccessible>> accessible;
        for(auto hwnd:probe)if(auto a=RequestMsaa(hwnd,log)){
            log.line(std::wstring(L"Root IAccessible2 probe: ")+(HasIA2(a)?L"supported":L"not exposed"));
            long count=0;a->get_accChildCount(&count);
            log.line(L"MSAA initial root child count: "+std::to_wstring(count));
            accessible.push_back(a);
        }
        std::this_thread::sleep_for(700ms);
        // Requery once an accessibility client has connected; re-enumerate newly exposed child HWNDs.
        children.clear();EnumChildWindows(window,EnumAppChild,reinterpret_cast<LPARAM>(&children));
        auto outer=FromWindow(window);
        if(outer)root=outer;
        int outerDocs=Documents(root);
        log.line(L"Outer UIA documents after MSAA request: "+std::to_wstring(outerDocs));
        log.line(L"Outer UIA raw documents: "+std::to_wstring(Documents(root,true)));
        Element uniqueRenderer;int renderersWithDocs=0;
        for(auto& c:children)if(RendererClass(c.klass)){
            if(std::find(probe.begin(),probe.end(),c.hwnd)==probe.end()&&probe.size()<5){
                probe.push_back(c.hwnd);if(auto a=RequestMsaa(c.hwnd,log))accessible.push_back(a);
            }
            auto candidate=FromWindow(c.hwnd);if(!candidate){if(IsWindowVisible(c.hwnd))renderersWithDocs+=2;log.line(L"Renderer UIA root unavailable.");continue;}
            int n=Documents(candidate);
            log.line(L"Renderer UIA documents: "+std::to_wstring(n)+L"; raw: "+std::to_wstring(Documents(candidate,true)));
            if(IsWindowVisible(c.hwnd)){
                if(n==1){uniqueRenderer=candidate;++renderersWithDocs;}
                else if(n>1||n<0)renderersWithDocs+=2;
            }
        }
        for(auto& a:accessible){
            VARIANT own;VariantInit(&own);own.vt=VT_I4;own.lVal=CHILDID_SELF;
            MsaaBudget budget;MsaaNode(a,own,0,budget,log,true);
            log.line(L"MSAA nodes="+std::to_wstring(budget.nodes)+L" documents="+std::to_wstring(budget.documents)+
                L" IA2 root/document objects="+std::to_wstring(budget.ia2Objects)+(budget.truncated?L" (capped)":L""));
        }
        // Only the original control tree or one uniquely identified visible renderer is eligible for the existing UIA route.
        if(outerDocs==0&&renderersWithDocs==1){root=uniqueRenderer;log.line(L"Selected unique renderer UIA root.");}
        else log.line(L"Retaining outer UIA root.");
        if(outerDocs==0&&renderersWithDocs!=1)log.line(L"No unique UIA document found; scheduled route will stop safely.");
    }
    void Dump(){
        log.line(L"Local diagnostic: interactive labels may include private project/chat names. No composer values or transcript text recorded.");
        auto controls=Scan(root,false);
        bool document=Type(root)==UIA_DocumentControlTypeId;
        for(auto& e:controls)document|=Type(e)==UIA_DocumentControlTypeId;
        if(!document){log.line(L"No control-view document; listing raw-view controls for diagnosis only.");controls=Scan(root,false,true);}
        controls.insert(controls.begin(),root);
        for(auto& e:controls){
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
        auto elements=Scan(root);elements.insert(elements.begin(),root);
        for(auto& e:elements)if(Type(e)==UIA_DocumentControlTypeId&&Visible(e)){
            ++docs;if(auto u=Url(e);u&&SameTarget(*u,wanted))++matched;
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
            BSTR bstr=SysAllocString(job.task.prompt.c_str());
            Check(bstr!=nullptr,L"Cannot allocate prompt BSTR.");
            HRESULT setHr=pattern->SetValue(bstr);
            SysFreeString(bstr);
            Check(SUCCEEDED(setHr),L"Cannot insert prompt; inspect draft.");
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

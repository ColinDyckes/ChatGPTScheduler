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
    std::filesystem::path path;
    std::ofstream out;
    explicit Log(const wchar_t* filename=L"DesktopAppDiagnostic.txt"):path(LocalDirectory()/filename),out(path,std::ios::binary|std::ios::trunc){}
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
std::optional<std::wstring> LegacyValue(const Element& e){
    if(auto p=Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId)){
        BSTR b=nullptr;if(SUCCEEDED(p->get_CurrentValue(&b)))return Str(b);SysFreeString(b);
    }
    return {};
}
std::optional<ChatUrl> NativeUrl(const Element& e);
std::optional<ChatUrl> Url(const Element& e){
    if(auto v=Value(e))if(auto u=ParseUrl(*v))return u;
    if(auto v=LegacyValue(e))if(auto u=ParseUrl(*v))return u;
    return NativeUrl(e);
}
std::optional<DWORD> LegacyState(const Element& e){
    if(auto p=Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId)){
        DWORD state=0;if(SUCCEEDED(p->get_CurrentState(&state)))return state;
    }
    return {};
}
std::wstring DefaultAction(const Element& e){
    if(auto p=Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId)){
        BSTR b=nullptr;if(SUCCEEDED(p->get_CurrentDefaultAction(&b)))return Str(b);SysFreeString(b);
    }
    return {};
}
bool KnownDefault(const std::wstring& s){
    return _wcsicmp(s.c_str(),L"click")==0||_wcsicmp(s.c_str(),L"press")==0||
        _wcsicmp(s.c_str(),L"open")==0||_wcsicmp(s.c_str(),L"expand")==0||
        _wcsicmp(s.c_str(),L"select")==0;
}
bool Sidebar(const Element& e){auto c=Class(e);return c.find(L"sidebar-item")!=c.npos||c.find(L"group/folder-row")!=c.npos;}
std::wstring DiagnosticClass(const Element& e){
    auto c=Class(e);
    for(auto name:{L"ProseMirror",L"sidebar-item",L"group/folder-row",L"group/section-toggle",L"Chrome_RenderWidgetHostHWND",L"Chrome_WidgetWin_1",L"ChromeNodeCaptionButton",L"Item-FEWhlK"})
        if(c.find(name)!=c.npos)return name;
    return c.empty()?L"(none)":L"(other)";
}
void SetComposerValue(const Element& edit,const std::wstring& value){
    auto pattern=Pattern<IUIAutomationValuePattern>(edit,UIA_ValuePatternId);
    BOOL ro=TRUE;Check(pattern&&SUCCEEDED(pattern->get_CurrentIsReadOnly(&ro))&&!ro,L"Composer does not support writable UIA Value.");
    BSTR bstr=SysAllocString(value.c_str());Check(bstr!=nullptr,L"Cannot allocate prompt BSTR.");
    HRESULT hr=pattern->SetValue(bstr);SysFreeString(bstr);
    Check(SUCCEEDED(hr),L"Cannot set composer value; inspect draft.");
}
// Probe only the verified editor, not document/transcript text. Null BSTR
// is unavailable, not an empty value. Log no actual non-whitespace content.
struct ComposerReads {
    std::optional<std::wstring> value, legacy, text;
    bool proseMirror=false;
    bool Is(std::wstring_view expected) const {return ComposerEvidence(value,legacy,text,expected,proseMirror);}
};
std::wstring HexCode(unsigned n){
    std::wstring result(n>0xffff?8:4,L'0');
    for(auto it=result.rbegin();it!=result.rend();++it){*it=L"0123456789ABCDEF"[n&15u];n>>=4;}
    return result;
}
void ReportReading(Log& log,const wchar_t* label,HRESULT hr,BSTR b,std::optional<std::wstring>& result){
    std::wstring msg=std::wstring(label)+L" HRESULT=0x"+HexCode(static_cast<unsigned>(hr));
    if(SUCCEEDED(hr)&&b){
        result=std::wstring(b,SysStringLen(b));
        msg+=L" chars="+std::to_wstring(result->size());
        if(result->size()<=32&&std::all_of(result->begin(),result->end(),[](wchar_t c){
            return c==L' '||c==L'\r'||c==L'\n'||c==L'\t'||c==0x00a0||c==0x200b||c==0xfeff;
        })){
            msg+=L" whitespace/format codes:";
            for(wchar_t c:*result)msg+=L" U+"+HexCode(static_cast<unsigned>(c));
        }
    }else msg+=L" unavailable (no string)";
    SysFreeString(b);log.line(msg);
}
ComposerReads ReadComposer(const Element& edit,Log& log,const wchar_t* phase){
    log.line(std::wstring(L"*** Composer ")+phase);
    ComposerReads r;
    r.proseMirror=HasClassToken(Class(edit),L"ProseMirror");
    log.line(r.proseMirror?L"Editor class: ProseMirror":L"Editor class: other");
    BSTR b=nullptr;
    auto p=Pattern<IUIAutomationValuePattern>(edit,UIA_ValuePatternId);
    HRESULT hr=p?p->get_CurrentValue(&b):E_NOINTERFACE;
    ReportReading(log,L"Value",hr,b,r.value);
    BOOL ro=TRUE;hr=p?p->get_CurrentIsReadOnly(&ro):E_NOINTERFACE;
    log.line(L"Value IsReadOnly HRESULT=0x"+HexCode(static_cast<unsigned>(hr))+
        (SUCCEEDED(hr)?(ro?L" true":L" false"):L" unavailable"));
    b=nullptr;
    auto legacy=Pattern<IUIAutomationLegacyIAccessiblePattern>(edit,UIA_LegacyIAccessiblePatternId);
    hr=legacy?legacy->get_CurrentValue(&b):E_NOINTERFACE;
    ReportReading(log,L"Legacy Value",hr,b,r.legacy);
    auto text=Pattern<IUIAutomationTextPattern>(edit,UIA_TextPatternId);
    ComPtr<IUIAutomationTextRange> range;
    hr=text?text->get_DocumentRange(range.GetAddressOf()):E_NOINTERFACE;
    log.line(L"Text DocumentRange HRESULT=0x"+HexCode(static_cast<unsigned>(hr)));
    b=nullptr;
    hr=SUCCEEDED(hr)&&range?range->GetText(4096,&b):FAILED(hr)?hr:E_FAIL;
    ReportReading(log,L"Text GetText (maximum 4096)",hr,b,r.text);
    if(r.text&&r.text->size()>=4096){r.text.reset();log.line(L"Text read capped; not usable for verification.");}
    if(r.proseMirror&&r.value&&r.legacy&&r.text&&*r.value==L"\n"&&*r.legacy==L"\n"&&*r.text==L"\n")
        log.line(L"All three interfaces agree on the single-LF ProseMirror empty signature.");
    return r;
}
HRESULT DiagnosticSetValue(const Element& edit,const std::wstring& value,Log& log){
    auto p=Pattern<IUIAutomationValuePattern>(edit,UIA_ValuePatternId);
    BOOL ro=TRUE;
    HRESULT hr=p?p->get_CurrentIsReadOnly(&ro):E_NOINTERFACE;
    if(FAILED(hr)||ro){log.line(L"Diagnostic SetValue skipped: writable pattern not verified.");return FAILED(hr)?hr:E_ACCESSDENIED;}
    BSTR b=SysAllocString(value.c_str());
    if(!b)return E_OUTOFMEMORY;
    hr=p->SetValue(b);SysFreeString(b);
    log.line(L"Diagnostic SetValue HRESULT=0x"+HexCode(static_cast<unsigned>(hr)));
    return hr;
}
bool SameTarget(const ChatUrl& a,const ChatUrl& b){
    // An explicitly unscoped direct target requires exact conversation identity; scoped targets still require membership.
    return b.project.empty()?SameDirectConversation(b,a):SameProject(a,b)&&a.conversation==b.conversation;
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
// Read-only native IA2 ABI. Method order follows the published IAccessible2
// interface (Linux Foundation specification); only get_attributes is called.
// https://accessibility.linuxfoundation.org/a11yspecs/ia2/docs/html/interface_i_accessible2.html
struct IA2LocaleAbi { BSTR language,country,variant; };
struct __declspec(uuid("E89F726E-C4F4-4C19-BB19-B647D7FA8478")) IA2AttributesAbi : IAccessible {
    virtual HRESULT STDMETHODCALLTYPE get_nRelations(long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_relation(long,IUnknown**)=0;
    virtual HRESULT STDMETHODCALLTYPE get_relations(long,IUnknown**,long*)=0;
    virtual HRESULT STDMETHODCALLTYPE role(long*)=0;
    virtual HRESULT STDMETHODCALLTYPE scrollTo(int)=0;
    virtual HRESULT STDMETHODCALLTYPE scrollToPoint(int,long,long)=0;
    virtual HRESULT STDMETHODCALLTYPE get_groupPosition(long*,long*,long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_states(long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_extendedRole(BSTR*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_localizedExtendedRole(BSTR*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_nExtendedStates(long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_extendedStates(long,BSTR**,long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_localizedExtendedStates(long,BSTR**,long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_uniqueID(long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_windowHandle(HWND*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_indexInParent(long*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_locale(IA2LocaleAbi*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_attributes(BSTR*)=0;
};
ComPtr<IA2AttributesAbi> IA2(const ComPtr<IAccessible>& a){
    ComPtr<IA2AttributesAbi> ext;if(!a)return ext;
    if(SUCCEEDED(a.As(&ext))&&ext)return ext;
    ComPtr<IServiceProvider> service;
    if(SUCCEEDED(a.As(&service))&&service)
        service->QueryService(IID_IAccessible,__uuidof(IA2AttributesAbi),reinterpret_cast<void**>(ext.ReleaseAndGetAddressOf()));
    return ext;
}
bool HasIA2(const ComPtr<IAccessible>& accessible){return static_cast<bool>(IA2(accessible));}
std::optional<std::wstring> IA2Attributes(const ComPtr<IAccessible>& a){
    auto ia2=IA2(a);if(!ia2)return {};
    BSTR b=nullptr;const HRESULT hr=ia2->get_attributes(&b);
    if(SUCCEEDED(hr)&&b&&SysStringLen(b)<=8192)return Str(b);
    SysFreeString(b);return {};
}
std::optional<std::wstring> StringProperty(const Element& e,PROPERTYID id){
    VARIANT v;VariantInit(&v);
    std::optional<std::wstring> result;
    if(SUCCEEDED(e->GetCurrentPropertyValue(id,&v))&&v.vt==VT_BSTR&&v.bstrVal&&SysStringLen(v.bstrVal)<=8192)
        result=std::wstring(v.bstrVal,SysStringLen(v.bstrVal));
    VariantClear(&v);return result;
}
struct NativeAccessible {ComPtr<IAccessible> object;int childId=CHILDID_SELF;};
NativeAccessible LegacyObject(const Element& e){
    NativeAccessible result;
    if(auto p=Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId)){
        if(FAILED(p->GetIAccessible(result.object.GetAddressOf()))||FAILED(p->get_CurrentChildId(&result.childId)))result.object.Reset();
    }
    return result;
}
std::optional<std::wstring> NativeName(const NativeAccessible& a,bool value=false){
    if(!a.object)return {};
    VARIANT child;VariantInit(&child);child.vt=VT_I4;child.lVal=a.childId;
    BSTR b=nullptr;HRESULT hr=value?a.object->get_accValue(child,&b):a.object->get_accName(child,&b);
    if(SUCCEEDED(hr)&&b&&SysStringLen(b)<=8192)return Str(b);
    SysFreeString(b);return {};
}
std::optional<ChatUrl> NativeUrl(const Element& e){
    if(auto v=NativeName(LegacyObject(e),true))return ParseUrl(*v);
    return {};
}
// Direct MSAA walk supplements UIA wrappers that cannot return IAccessible.
// Only known navigation roles and title equality are examined; no raw data logged.
struct ProjectMsaaBudget {size_t nodes=0,matches=0,projects=0;bool capped=false;};
void ProbeMsaaProject(const ComPtr<IAccessible>& a,VARIANT child,int depth,ProjectMsaaBudget& budget,const Job& job,Log& log){
    if(budget.nodes>=1200||depth>40){budget.capped=true;return;}
    ++budget.nodes;
    VARIANT role,state;VariantInit(&role);VariantInit(&state);
    long r=0;bool visible=false;
    if(SUCCEEDED(a->get_accRole(child,&role))&&role.vt==VT_I4)r=role.lVal;
    if(SUCCEEDED(a->get_accState(child,&state))&&state.vt==VT_I4)visible=(state.lVal&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_OFFSCREEN))==0;
    VariantClear(&role);VariantClear(&state);
    bool self=child.vt==VT_I4&&child.lVal==CHILDID_SELF;
    if(visible&&(r==ROLE_SYSTEM_PUSHBUTTON||r==ROLE_SYSTEM_LINK||r==ROLE_SYSTEM_STATICTEXT||r==ROLE_SYSTEM_OUTLINEITEM||r==ROLE_SYSTEM_LISTITEM||r==ROLE_SYSTEM_GROUPING)){
        BSTR b=nullptr;
        if(SUCCEEDED(a->get_accName(child,&b))&&b&&SysStringLen(b)<=2048){
            auto name=Str(b);b=nullptr;
            if(DiagnosticTitleMatch(name,job.chatgptProjectName)||name==L"Projects"){
                bool projectHeader=name==L"Projects";
                if(projectHeader)++budget.projects;else ++budget.matches;
                std::wstring line=projectHeader?L"Direct MSAA Projects header":L"Direct MSAA title match";
                line+=L" depth="+std::to_wstring(depth)+L" role="+std::to_wstring(r);
                if(self){
                    auto attrs=IA2Attributes(a);
                    line+=L" IA2-attributes="+std::wstring(attrs?L"present":L"unavailable");
                    if(auto wanted=ProjectPage(job.projectUrl);attrs&&wanted&&attrs->find(wanted->project)!=attrs->npos)line+=L"(project-key)";
                }
                log.line(line);
            }
        }
        SysFreeString(b);
    }
    if(!self)return;
    long n=0;if(FAILED(a->get_accChildCount(&n))||n<=0)return;
    long take=std::min<long>(n,static_cast<long>(1200-budget.nodes));
    if(take<n)budget.capped=true;if(take<=0)return;
    std::vector<VARIANT> children(static_cast<size_t>(take));for(auto& v:children)VariantInit(&v);
    long got=0;
    if(SUCCEEDED(AccessibleChildren(a.Get(),0,take,children.data(),&got))){
        for(long i=0;i<std::min(got,take);++i){
            auto& v=children[static_cast<size_t>(i)];
            if(budget.nodes>=1200){budget.capped=true;break;}
            if(v.vt==VT_DISPATCH&&v.pdispVal){
                ComPtr<IAccessible> nested;
                if(SUCCEEDED(v.pdispVal->QueryInterface(IID_PPV_ARGS(nested.GetAddressOf())))&&nested){
                    VARIANT own;VariantInit(&own);own.vt=VT_I4;own.lVal=CHILDID_SELF;
                    ProbeMsaaProject(nested,own,depth+1,budget,job,log);
                }
            }else if(v.vt==VT_I4&&v.lVal!=CHILDID_SELF)ProbeMsaaProject(a,v,depth+1,budget,job,log);
        }
    }
    for(auto& v:children)VariantClear(&v);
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
        if(InteractiveRole(r)&&r!=ROLE_SYSTEM_LISTITEM&&r!=ROLE_SYSTEM_OUTLINEITEM){
            BSTR b=nullptr;if(SUCCEEDED(a->get_accName(child,&b))){auto label=Str(b);line+=L" name="+(SafeDiagnosticLabel(label)?label:L"(redacted)");}else SysFreeString(b);
        }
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
// Preserve every enumerated supported format, not just Unicode text.
 // Unknown/owner-display/private handles must never be treated as HGLOBAL.
 // Standard clipboard bitmaps use a separate GDI copy and ownership path.
struct ClipboardSnapshot {
    struct Item { UINT format{}; HANDLE memory{}; bool bitmap{}; };
    std::vector<Item> items;
    HWND owner{};
    DWORD sequence{};
    ClipboardSnapshot()=default;
    ClipboardSnapshot(const ClipboardSnapshot&)=delete;
    ~ClipboardSnapshot(){
        for(auto& item:items)if(item.memory){if(item.bitmap)DeleteObject(item.memory);else GlobalFree(item.memory);}
        if(owner)DestroyWindow(owner);
    }
    bool Open(){
        for(int i=0;i<10;++i){
            if(OpenClipboard(owner))return true;
            std::this_thread::sleep_for(25ms);
        }
        return false;
    }
    struct Close {~Close(){CloseClipboard();}};
    void Capture(Log& log){
        owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
        Check(owner&&Open(),L"Clipboard unavailable; no Copy link action.");
        Close close;
        UINT fmt=0;SIZE_T total=0;
        do{
            SetLastError(ERROR_SUCCESS);
            fmt=EnumClipboardFormats(fmt);
            if(!fmt){Check(GetLastError()==ERROR_SUCCESS,L"Clipboard enumeration failed; no Copy link action.");break;}
            log.line(L"Clipboard backup format ID="+std::to_wstring(fmt));
            if(fmt==CF_BITMAP){
                auto data=GetClipboardData(fmt);BITMAP info{};
                Check(data&&GetObjectW(data,sizeof(info),&info)==sizeof(info)&&
                    info.bmWidth>0&&info.bmHeight>0&&info.bmWidth<=16384&&info.bmHeight<=16384&&
                    static_cast<uint64_t>(info.bmWidth)*info.bmHeight<=16*1024*1024,
                    L"Clipboard bitmap cannot be safely preserved; no Copy link action.");
                auto copy=CopyImage(data,IMAGE_BITMAP,0,0,LR_CREATEDIBSECTION);
                Check(copy!=nullptr,L"Clipboard bitmap backup failed; no Copy link action.");
                items.push_back({fmt,copy,true});continue;
            }
            wchar_t formatName[256]{};
            const int chars=fmt>=0xC000?GetClipboardFormatNameW(fmt,formatName,256):0;
            const bool supported=fmt==CF_UNICODETEXT||fmt==CF_TEXT||fmt==CF_OEMTEXT||fmt==CF_LOCALE||
                fmt==CF_DIB||fmt==CF_DIBV5||fmt==CF_HDROP||
                (chars>0&&chars<255&&SupportedClipboardGlobalName(std::wstring_view(formatName,chars)));
            Check(supported,L"Clipboard contains an unsupported format; no Copy link action.");
            auto data=GetClipboardData(fmt);
            const auto bytes=data?GlobalSize(data):0;
            Check(bytes&&bytes<=64*1024*1024&&total<=128*1024*1024-bytes,L"Clipboard content cannot be safely preserved; no Copy link action.");
            total+=bytes;
            auto copy=GlobalAlloc(GMEM_MOVEABLE,bytes);
            Check(copy!=nullptr,L"Cannot allocate clipboard backup.");
            items.push_back({fmt,copy});
            auto src=GlobalLock(data);auto dst=GlobalLock(copy);
            if(src&&dst)CopyMemory(dst,src,bytes);
            if(dst)GlobalUnlock(copy);
            if(src)GlobalUnlock(data);
            Check(src&&dst,L"Clipboard content cannot be safely preserved; no Copy link action.");
        }while(fmt);
        sequence=GetClipboardSequenceNumber();
    }
    // Compare and restore while the clipboard is locked; never overwrite a
    // newer unrelated clipboard update. All replacement handles preallocated.
    std::optional<std::wstring> ReadAndRestore(DWORD copiedSequence,HWND appOwner){
        Check(Open(),L"Cannot reopen clipboard after Copy link; inspect clipboard manually.");
        Close close;
        Check(GetClipboardSequenceNumber()==copiedSequence&&GetClipboardOwner()==appOwner,
            L"Clipboard changed externally; newer data left untouched, no target verified.");
        std::optional<std::wstring> result;
        if(auto data=GetClipboardData(CF_UNICODETEXT)){
            const auto bytes=GlobalSize(data);
            if(bytes>=sizeof(wchar_t)&&bytes<=4096*sizeof(wchar_t)){
                if(auto value=static_cast<const wchar_t*>(GlobalLock(data))){
                    auto end=std::find(value,value+bytes/sizeof(wchar_t),L'\0');
                    if(end!=value+bytes/sizeof(wchar_t))result=std::wstring(value,end);
                    GlobalUnlock(data);
                }
            }
        }
        Check(EmptyClipboard(),L"Clipboard restoration failed; inspect clipboard manually.");
        bool ok=true;
        for(auto& item:items){
            if(SetClipboardData(item.format,item.memory))item.memory=nullptr;
            else ok=false;
        }
        Check(ok,L"Clipboard restoration incomplete; inspect clipboard manually. No target verified.");
        return result;
    }
};

struct Desktop {
    ComPtr<IUIAutomation> automation;
    Element root;
    HWND window{};
    std::vector<ChildWindow> children;
    Log& log;
    // Canonical and structural evidence are distinct; never construct a URL
    // from a title. Structural proof is native Latest only and job-local.
    struct JobTarget {
        std::optional<ChatUrl> canonical;
        std::wstring projectName,conversationName;
        Element folder,row,document;
        std::optional<ChatUrl> copied;
    };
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
        log.line(L"V0.1.12 renderer probe (read-only accessibility requests).");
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
    void Dump(bool raw=false,bool menuDetails=false){
        log.line(L"V0.1.13 privacy-filtered diagnostic; unknown labels, addresses and transcript text omitted.");
        auto controls=Scan(root,false,raw);
        bool document=Type(root)==UIA_DocumentControlTypeId;
        for(auto& e:controls)document|=Type(e)==UIA_DocumentControlTypeId;
        if(!document&&!raw){log.line(L"No control-view document; listing raw-view controls for diagnosis only.");controls=Scan(root,false,true);}
        controls.insert(controls.begin(),root);
        for(auto& e:controls){
            auto t=Type(e);
            // Delayed menu capture includes sliders and safely labelled static
            // text, plus custom controls exposing the numeric RangeValue pattern.
            auto range=menuDetails?Pattern<IUIAutomationRangeValuePattern>(e,UIA_RangeValuePatternId):ComPtr<IUIAutomationRangeValuePattern>{};
            bool menuText=menuDetails&&t==UIA_TextControlTypeId&&SafeDiagnosticLabel(Name(e))&&!Sidebar(e);
            bool extra=menuDetails&&(t==UIA_SliderControlTypeId||t==UIA_ThumbControlTypeId||t==UIA_ListControlTypeId||t==UIA_MenuBarControlTypeId||menuText||range);
            if(!extra&&t!=UIA_ButtonControlTypeId&&t!=UIA_HyperlinkControlTypeId&&t!=UIA_EditControlTypeId&&
                t!=UIA_DocumentControlTypeId&&t!=UIA_MenuItemControlTypeId&&t!=UIA_ListItemControlTypeId&&
                t!=UIA_ComboBoxControlTypeId&&t!=UIA_TabItemControlTypeId&&t!=UIA_TreeItemControlTypeId&&
                t!=UIA_GroupControlTypeId&&t!=UIA_PaneControlTypeId&&t!=UIA_MenuControlTypeId&&t!=UIA_RadioButtonControlTypeId&&t!=UIA_CheckBoxControlTypeId)continue;
            std::wstring s=L"type="+std::to_wstring(t)+L" visible="+std::to_wstring(Visible(e))+L" enabled="+std::to_wstring(Enabled(e));
            if(!Visible(e)&&t!=UIA_DocumentControlTypeId)continue;
            s+=L" class="+DiagnosticClass(e);
            auto id=Id(e);if(id==L"RootWebArea"||id==L"prompt-textarea")s+=L" id="+id;
            if(t!=UIA_EditControlTypeId&&t!=UIA_DocumentControlTypeId&&t!=UIA_GroupControlTypeId&&t!=UIA_PaneControlTypeId&&!Sidebar(e)&&DiagnosticClass(e)!=L"Item-FEWhlK"){
                auto label=Name(e);s+=L" name="+(SafeDiagnosticLabel(label)?label:L"(redacted)");
            }
            if(Sidebar(e))s+=L" sidebar-entry";
            if(Pattern<IUIAutomationInvokePattern>(e,UIA_InvokePatternId))s+=L" Invoke";
            if(Pattern<IUIAutomationValuePattern>(e,UIA_ValuePatternId))s+=L" Value";
            if(Pattern<IUIAutomationTextPattern>(e,UIA_TextPatternId))s+=L" Text";
            if(range){
                s+=L" RangeValue";
                double x=0;
                if(SUCCEEDED(range->get_CurrentMinimum(&x)))s+=L" min="+std::to_wstring(x);else s+=L" min=unavailable";
                if(SUCCEEDED(range->get_CurrentMaximum(&x)))s+=L" max="+std::to_wstring(x);else s+=L" max=unavailable";
                if(SUCCEEDED(range->get_CurrentValue(&x)))s+=L" current="+std::to_wstring(x);else s+=L" current=unavailable";
                if(SUCCEEDED(range->get_CurrentSmallChange(&x)))s+=L" small-change="+std::to_wstring(x);
                if(SUCCEEDED(range->get_CurrentLargeChange(&x)))s+=L" large-change="+std::to_wstring(x);
                BOOL ro=TRUE;if(SUCCEEDED(range->get_CurrentIsReadOnly(&ro)))s+=ro?L" read-only":L" writable";else s+=L" writable=unknown";
            }
            if(menuDetails&&(t==UIA_SliderControlTypeId||range)){
                auto v=Value(e);auto lv=LegacyValue(e);
                if(v&&SafeDiagnosticLabel(*v))s+=L" value-label="+*v;
                if(lv&&SafeDiagnosticLabel(*lv))s+=L" legacy-label="+*lv;
            }
            if(menuDetails)if(auto p=Pattern<IUIAutomationTogglePattern>(e,UIA_TogglePatternId)){
                ToggleState state{};s+=L" Toggle";
                if(SUCCEEDED(p->get_CurrentToggleState(&state)))s+=L" state="+std::to_wstring(static_cast<int>(state));
            }
            if(auto p=Pattern<IUIAutomationSelectionItemPattern>(e,UIA_SelectionItemPatternId)){
                BOOL selected=FALSE;s+=L" SelectionItem";
                if(SUCCEEDED(p->get_CurrentIsSelected(&selected)))s+=selected?L" selected":L" not-selected";
            }
            if(auto p=Pattern<IUIAutomationExpandCollapsePattern>(e,UIA_ExpandCollapsePatternId)){
                ExpandCollapseState state{};if(SUCCEEDED(p->get_CurrentExpandCollapseState(&state)))s+=L" ExpandCollapse="+std::to_wstring(static_cast<int>(state));
            }
            if(auto state=LegacyState(e)){
                s+=L" Legacy";
                if(*state&STATE_SYSTEM_EXPANDED)s+=L" expanded";
                if(*state&STATE_SYSTEM_COLLAPSED)s+=L" collapsed";
                if(*state&STATE_SYSTEM_CHECKED)s+=L" checked";
                if(*state&STATE_SYSTEM_SELECTED)s+=L" selected";
                if(KnownDefault(DefaultAction(e)))s+=L" default-action";
            }
            if(t==UIA_DocumentControlTypeId||t==UIA_HyperlinkControlTypeId||Sidebar(e)){
                auto v=Value(e),lv=LegacyValue(e);
                s+=L" value-kind=";s+=UrlKind(v);s+=L" legacy-value-kind=";s+=UrlKind(lv);
                if(t==UIA_DocumentControlTypeId){
                    auto route=[&](const std::optional<std::wstring>& value){return value&&(value->find(L"/g/g-p-")!=value->npos||value->find(L"/c/")!=value->npos);};
                    if(route(v)||route(lv))s+=L" route-marker-present";
                }
            }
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
    void InvokeNavigation(const Element& e){
        // Only caller-verified navigation/menu controls; no fallback after a failed action.
        if(auto p=Pattern<IUIAutomationInvokePattern>(e,UIA_InvokePatternId)){Check(SUCCEEDED(p->Invoke()),L"UIA navigation action failed.");return;}
        auto p=Pattern<IUIAutomationLegacyIAccessiblePattern>(e,UIA_LegacyIAccessiblePatternId);
        Check(p&&KnownDefault(DefaultAction(e)),L"No verified UIA or MSAA default action.");
        Check(SUCCEEDED(p->DoDefaultAction()),L"MSAA navigation action failed.");
    }
    bool HasExpansionState(const Element& e){
        if(auto p=Pattern<IUIAutomationExpandCollapsePattern>(e,UIA_ExpandCollapsePatternId)){
            ExpandCollapseState state{};
            if(SUCCEEDED(p->get_CurrentExpandCollapseState(&state))&&
               (state==ExpandCollapseState_Expanded||state==ExpandCollapseState_Collapsed))return true;
        }
        if(auto state=LegacyState(e))return (*state&(STATE_SYSTEM_EXPANDED|STATE_SYSTEM_COLLAPSED))!=0;
        return false;
    }
    Element ProjectsButton(){
        auto all=Scan(root,true,true);
        ComPtr<IUIAutomationTreeWalker> walker;
        Check(SUCCEEDED(automation->get_RawViewWalker(walker.GetAddressOf()))&&walker,L"Raw sidebar tree walker unavailable.");
        std::vector<Element> matches;
        auto add=[&](const Element& e){
            if(std::none_of(matches.begin(),matches.end(),[&](const auto& old){return SameElement(old,e);}))matches.push_back(e);
        };
        for(auto& e:all){
            if(!Visible(e)||Name(e)!=L"Projects")continue;
            Element current=e;
            // Resolve a text label to its closest actionable expandable ancestor.
            // Never use a distant container or infer expansion from the title alone.
            for(int depth=0;current&&depth<=3;++depth){
                if(SameElement(current,root))break;
                auto type=Type(current);
                if((type==UIA_ButtonControlTypeId||type==UIA_TreeItemControlTypeId||type==UIA_GroupControlTypeId)&&
                   Visible(current)&&Enabled(current)){
                    const bool namedToggle=depth==0&&type==UIA_ButtonControlTypeId&&Class(current).find(L"group/section-toggle")!=std::wstring::npos;
                    if(namedToggle||HasExpansionState(current)){add(current);break;}
                    if(type==UIA_ButtonControlTypeId||type==UIA_TreeItemControlTypeId)break;
                }
                Element parent;
                if(FAILED(walker->GetParentElement(current.Get(),parent.GetAddressOf())))break;
                current=parent;
            }
        }
        log.line(L"Raw Projects expansion-control matches: "+std::to_wstring(matches.size()));
        Check(matches.size()==1,L"No unique expandable Projects header exposed.");
        return matches.front();
    }
    bool OpenSidebarIfClosed(){
        std::vector<Element> matches;
        for(auto& e:Scan(root,true,true)){
            if(!Visible(e)||!Enabled(e)||Type(e)!=UIA_ButtonControlTypeId)continue;
            auto label=Name(e);
            if(label==L"Open sidebar"||label==L"Expand sidebar")matches.push_back(e);
        }
        log.line(L"Explicit open-sidebar controls: "+std::to_wstring(matches.size()));
        if(matches.size()!=1)return false;
        Check(Foreground(),L"ChatGPT lost foreground before sidebar expansion.");
        InvokeNavigation(matches.front());
        std::this_thread::sleep_for(500ms);return true;
    }
    bool ExpandProjects(bool explicitProbe=false){
        auto e=ProjectsButton();
        Check(Foreground(),L"ChatGPT lost foreground before Projects expansion.");
        if(auto p=Pattern<IUIAutomationExpandCollapsePattern>(e,UIA_ExpandCollapsePatternId)){
            ExpandCollapseState state{};if(SUCCEEDED(p->get_CurrentExpandCollapseState(&state))){
                if(state==ExpandCollapseState_Expanded)return false;
                if(state==ExpandCollapseState_Collapsed){Check(SUCCEEDED(p->Expand()),L"Projects expansion failed.");return true;}
            }
        }
        if(auto state=LegacyState(e)){
            if(*state&STATE_SYSTEM_EXPANDED)return false;
            if(*state&STATE_SYSTEM_COLLAPSED){InvokeNavigation(e);return true;}
        }
        if(explicitProbe&&Type(e)==UIA_ButtonControlTypeId&&Name(e)==L"Projects"&&Class(e).find(L"group/section-toggle")!=std::wstring::npos){
            log.line(L"Projects expansion state unavailable; user-requested single toggle for inspection.");
            InvokeNavigation(e);return true;
        }
        log.line(L"Projects expansion state unavailable: no automatic toggle.");return false;
    }
    Element ModelPicker(){
        return Unique(Scan(root),[](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==L"Select ChatGPT model"||n.starts_with(L"Select ChatGPT model: "));});
    }
    void InspectMenus(){
        log.line(L"*** Projects section probe (may change sidebar expansion; no task submission).");
        try{ExpandProjects(true);std::this_thread::sleep_for(500ms);Dump();}catch(const Failure& f){log.line(f.message);}
        log.line(L"*** Model menu probe (opens menu only; no selection).");
        try{
            auto picker=ModelPicker();bool open=false;
            if(auto state=LegacyState(picker))open=(*state&STATE_SYSTEM_EXPANDED)!=0;
            if(auto p=Pattern<IUIAutomationExpandCollapsePattern>(picker,UIA_ExpandCollapsePatternId)){
                ExpandCollapseState state{};if(SUCCEEDED(p->get_CurrentExpandCollapseState(&state)))open=state==ExpandCollapseState_Expanded;
            }
            if(!open)InvokeNavigation(picker);
            std::this_thread::sleep_for(500ms);Dump();
        }catch(const Failure& f){log.line(f.message);}
        log.line(L"Inspection ended; any opened menu is left for manual dismissal.");
    }
    bool Navigate(const ChatUrl& target,bool allowMissing=false){
        Check(Foreground(),L"ChatGPT lost foreground before target navigation.");
        if(Current(target))return true;
        auto findTarget=[&](const auto& all){
            std::vector<Element> matches;
            for(auto& e:all)if(Visible(e)&&Enabled(e)&&(Type(e)==UIA_HyperlinkControlTypeId||
               ((Type(e)==UIA_ButtonControlTypeId||Type(e)==UIA_TreeItemControlTypeId)&&Sidebar(e))))
                if(auto u=Url(e);u&&SameTarget(*u,target))matches.push_back(e);
            return matches;
        };
        // Raw view includes nested navigation elements omitted from control view.
        // A scoped URL on the actionable element is still mandatory.
        auto matches=findTarget(Scan(root,true,true));
        if(matches.empty()){
            if(OpenSidebarIfClosed())matches=findTarget(Scan(root,true,true));
            if(matches.empty())try{if(ExpandProjects()){
                std::this_thread::sleep_for(500ms);matches=findTarget(Scan(root,true,true));
            }}catch(const Failure& f){log.line(f.message);}
        }
        log.line(L"Exact accessible target URL matches: "+std::to_wstring(matches.size()));
        if(allowMissing&&matches.empty())return false;
        Check(matches.size()==1,L"No unique accessible conversation/project URL; identity not verified. The Windows app may not expose the copied link.");
        Check(Foreground(),L"ChatGPT lost foreground before navigation.");
        // Re-read target evidence on the exact action element, no title-only navigation.
        auto candidate=matches.front();auto confirm=Url(candidate);
        Check(confirm&&SameTarget(*confirm,target)&&Visible(candidate)&&Enabled(candidate),L"Scoped target changed before navigation.");
        InvokeNavigation(candidate);for(int i=0;i<15;++i){std::this_thread::sleep_for(400ms);Check(Foreground(),L"ChatGPT lost foreground during navigation.");if(Current(target))return true;}
        throw Failure{L"Cannot verify current app document URL after navigation."};
    }
    Element MainContent(){
        return Unique(Scan(root,true,true),[](auto& e){
            VARIANT v;VariantInit(&v);HRESULT hr=e->GetCurrentPropertyValue(UIA_LandmarkTypePropertyId,&v);
            bool match=SUCCEEDED(hr)&&v.vt==VT_I4&&v.lVal==UIA_MainLandmarkTypeId;VariantClear(&v);return match;
        });
    }
    ChatUrl Latest(const ChatUrl& project){
        Navigate(project);
        for(auto& e:Scan(MainContent(),true,true))if(Type(e)==UIA_HyperlinkControlTypeId&&Visible(e))
            if(auto u=Url(e);u&&!u->conversation.empty()){
                Check(SameProject(*u,project),L"First displayed conversation link is not scoped to the requested project.");
                Check(Current(project),L"Project changed during latest-conversation resolution.");
                log.line(L"Latest displayed scoped conversation found in project main content.");return *u;
            }
        throw Failure{L"Cannot identify a scoped conversation in the project main content."};
    }
    bool Selected(const std::wstring& label,const std::wstring& choice){
        int count=0;for(auto& e:Scan(root))if(Type(e)==UIA_ButtonControlTypeId&&Visible(e)){
            auto n=Name(e);if(n==label+L": "+choice||n==label+L", current "+choice||(label==L"Model selector"&&(n==L"Select ChatGPT model: "+choice||n==L"Select ChatGPT model, current "+choice)))++count;
        }
        return count==1;
    }
    void Choose(const std::wstring& label,const std::wstring& choice){
        if(Selected(label,choice))return;
        auto picker=Unique(Scan(root),[&](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==label||n.starts_with(label+L": ")||n.starts_with(label+L", current ")||(label==L"Model selector"&&(n==L"Select ChatGPT model"||n.starts_with(L"Select ChatGPT model: "))));});
        InvokeNavigation(picker);std::this_thread::sleep_for(400ms);
        auto option=Unique(Scan(root),[&](auto& e){auto t=Type(e);return (t==UIA_MenuItemControlTypeId||t==UIA_RadioButtonControlTypeId)&&Name(e)==choice;});
        InvokeNavigation(option);std::this_thread::sleep_for(400ms);
        Check(Selected(label,choice),L"Cannot verify selected model or reasoning effort.");
    }
    Element Composer(){return Unique(Scan(root),[](auto& e){auto n=Name(e);return Type(e)==UIA_EditControlTypeId&&(n==L"Message ChatGPT"||n==L"Ask anything"||Id(e)==L"prompt-textarea"||Class(e)==L"ProseMirror");});}
    bool SameElement(const Element& a,const Element& b){
        BOOL same=FALSE;return SUCCEEDED(automation->CompareElements(a.Get(),b.Get(),&same))&&same;
    }
    // Shared verified composer selector. Scheduled callers additionally check
    // the scoped document identity before any setting or draft mutation.
    Element DiagnosticComposerOnce(const Element& original,bool raw){
        Element found;
        int marked=0,eligible=0;
        for(auto& e:Scan(root,true,raw)){
            auto type=Type(e);
            bool editorClass=HasClassToken(Class(e),L"ProseMirror");
            bool editorId=Id(e)==L"prompt-textarea";
            bool same=original&&type==UIA_EditControlTypeId&&SameElement(original,e);
            if(type!=UIA_EditControlTypeId&&!editorClass&&!editorId)continue;
            auto name=type==UIA_EditControlTypeId?Name(e):L"";
            bool known=editorClass||editorId||name==L"Message ChatGPT"||name==L"Ask anything"||same;
            if(!known)continue;
            ++marked;
            bool visible=Visible(e),enabled=Enabled(e);
            log.line(L"Composer candidate type="+std::to_wstring(type)+
                L" ProseMirror="+std::to_wstring(editorClass)+L" known-id="+std::to_wstring(editorId)+
                L" visible="+std::to_wstring(visible)+L" enabled="+std::to_wstring(enabled)+
                L" original="+std::to_wstring(same));
            if(type==UIA_EditControlTypeId&&visible&&enabled){++eligible;found=e;}
        }
        log.line(std::wstring(raw?L"Raw":L"Control")+L" view composer candidates="+std::to_wstring(marked)+
            L"; eligible="+std::to_wstring(eligible));
        Check(eligible<=1,L"Multiple matching diagnostic editors; no further mutation.");
        if(found&&original)Check(SameElement(original,found),L"Diagnostic editor identity changed; no further mutation.");
        return found;
    }
    Element WaitDiagnosticComposer(const Element& original,const wchar_t* phase){
        log.line(std::wstring(L"*** Composer rediscovery: ")+phase);
        // Bounded number of read-only scans; no repeat SetValue or Send.
        const int attempts=original?6:1;
        for(int i=0;i<attempts;++i){
            if(i)std::this_thread::sleep_for(250ms);
            if(auto e=DiagnosticComposerOnce(original,false))return e;
        }
        // Raw view may retain an editor temporarily excluded from control view.
        if(auto e=DiagnosticComposerOnce(original,true))return e;
        throw Failure{L"Diagnostic editor not rediscovered; inspect any test draft manually."};
    }
    void ProbeOriginal(const Element& edit,const wchar_t* phase,const std::wstring& expected){
        // Read the retained reference for evidence only, even if the tree changed.
        auto reading=ReadComposer(edit,log,phase);
        log.line(reading.Is(expected)?L"Original reference matches expected diagnostic text.":L"Original reference does not verify expected diagnostic text.");
    }
    // Disabled Send is corroboration, never proof of emptiness by itself.
    bool DiagnosticSendState(bool wantEnabled){
        int count=0;bool matched=false;
        for(auto& e:Scan(root))if(Visible(e)&&Type(e)==UIA_ButtonControlTypeId){
            auto n=Name(e);if(n!=L"Send"&&n!=L"Send message"&&n!=L"Send prompt")continue;
            ++count;BOOL enabled=FALSE;matched=SUCCEEDED(e->get_CurrentIsEnabled(&enabled))&&(enabled!=FALSE)==wantEnabled;
        }
        log.line(L"Visible Send controls: "+std::to_wstring(count)+
            (count==1&&matched?(wantEnabled?L" (enabled)":L" (disabled)"):L" (state not verified)"));
        return count==1&&matched;
    }
    // Model controls never call Send or mutate the prompt.
    struct ModelOption {
        std::wstring name;
        bool older=false,selected=false,enabled=false;
        Element element;
    };
    struct EffortRange {
        Element element;
        double lo=0,hi=0,step=0,current=0;
        std::vector<double> positions;
    };
    bool Foreground(){
        auto fg=GetForegroundWindow();
        return fg&&(fg==window||GetAncestor(fg,GA_ROOTOWNER)==window);
    }
    void ModelGuard(const Element& editor){
        Check(Foreground(),L"ChatGPT lost foreground; stop model discovery and inspect settings manually.");
        auto found=DiagnosticComposerOnce(editor,false);
        Check(found&&SameElement(editor,found),L"Original conversation editor cannot be verified; stopped.");
    }
    Element NamedModelMenu(const wchar_t* name=L"Select ChatGPT model"){
        return Unique(Scan(root),[&](auto& e){return Type(e)==UIA_MenuControlTypeId&&Name(e)==name;});
    }
    std::optional<bool> PickerExpanded(){
        auto p=Pattern<IUIAutomationExpandCollapsePattern>(ModelPicker(),UIA_ExpandCollapsePatternId);
        ExpandCollapseState state{};
        if(p&&SUCCEEDED(p->get_CurrentExpandCollapseState(&state))){
            if(state==ExpandCollapseState_Expanded)return true;
            if(state==ExpandCollapseState_Collapsed)return false;
        }
        return {};
    }
    void TogglePicker(const Element& editor,bool expanded){
        auto state=PickerExpanded();Check(state.has_value(),L"Model picker state unavailable.");
        if(*state==expanded)return;
        ModelGuard(editor);
        auto picker=ModelPicker();
        HRESULT focusHr=picker->SetFocus();
        log.line(L"Picker SetFocus HRESULT="+std::to_wstring(static_cast<long>(focusHr)));
        std::this_thread::sleep_for(150ms);
        ModelGuard(editor);
        state=PickerExpanded();Check(state.has_value(),L"Picker state unavailable after focus.");
        if(*state==expanded){log.line(L"Picker reached requested state after focus.");return;}
        picker=ModelPicker();
        BOOL focused=FALSE;HRESULT focusRead=picker->get_CurrentHasKeyboardFocus(&focused);
        log.line(SUCCEEDED(focusRead)?(focused?L"Picker keyboard focus verified.":L"Picker keyboard focus not reported."):L"Picker focus state unavailable.");
        // Chromium accepted Collapse in V0.1.8 without updating the popup.
        // Prefer the exact picker button's directional/default action instead.
        auto legacy=Pattern<IUIAutomationLegacyIAccessiblePattern>(picker,UIA_LegacyIAccessiblePatternId);
        auto action=DefaultAction(picker);
        bool toggle=_wcsicmp(action.c_str(),L"click")==0||_wcsicmp(action.c_str(),L"press")==0||
            _wcsicmp(action.c_str(),L"toggle")==0||
            (expanded&&(_wcsicmp(action.c_str(),L"expand")==0||_wcsicmp(action.c_str(),L"open")==0))||
            (!expanded&&_wcsicmp(action.c_str(),L"collapse")==0);
        HRESULT hr=E_FAIL;
        if(legacy&&toggle){
            log.line(std::wstring(L"Picker default action requested: ")+(expanded?L"open":L"close"));
            hr=legacy->DoDefaultAction();
        }else if(auto invoke=Pattern<IUIAutomationInvokePattern>(picker,UIA_InvokePatternId)){
            log.line(std::wstring(L"Picker Invoke requested: ")+(expanded?L"open":L"close"));
            hr=invoke->Invoke();
        }else{
            auto p=Pattern<IUIAutomationExpandCollapsePattern>(picker,UIA_ExpandCollapsePatternId);
            Check(static_cast<bool>(p),L"No verified picker navigation action.");
            log.line(L"Picker ExpandCollapse requested.");
            hr=expanded?p->Expand():p->Collapse();
        }
        log.line(L"Picker action HRESULT="+std::to_wstring(static_cast<long>(hr)));
        Check(SUCCEEDED(hr),L"Model picker action failed.");
        // A single UI action, followed solely by bounded read-only state checks.
        for(int i=0;i<25;++i){
            std::this_thread::sleep_for(200ms);
            Check(Foreground(),L"ChatGPT lost foreground while waiting for picker.");
            try{state=PickerExpanded();}catch(const Failure&){state.reset();}
            if(state&&*state==expanded){log.line(L"Picker requested state verified.");return;}
        }
        throw Failure{L"Model picker did not reach requested state; no repeat toggle."};
    }
    Element FreshEffortMenu(const Element& editor){
        auto expanded=PickerExpanded();Check(expanded.has_value(),L"Model picker state unavailable.");
        if(*expanded){
            auto menu=NamedModelMenu();
            auto menuChildren=Scan(menu);
            if(std::any_of(menuChildren.begin(),menuChildren.end(),[](auto& e){return Visible(e)&&Enabled(e)&&Type(e)==UIA_MenuItemControlTypeId&&Name(e)==L"Select model";}))return menu;
            TogglePicker(editor,false);
        }
        TogglePicker(editor,true);
        return NamedModelMenu();
    }
    static bool TopModelName(const std::wstring& name){
        return name==L"Default"||name==L"GPT-6.3 Astra"||name==L"GPT-6.2 Sol"||name==L"GPT-6.1 Terra"||name==L"GPT-6 Luna";
    }
    std::vector<ModelOption> ReadModelOptions(const Element& menu,bool older,bool report=false){
        std::vector<ModelOption> result;
        for(auto& e:Scan(menu))if(Visible(e)&&Type(e)==UIA_RadioButtonControlTypeId){
            auto name=Name(e);
            if(older&&TopModelName(name))continue;
            auto p=Pattern<IUIAutomationSelectionItemPattern>(e,UIA_SelectionItemPatternId);
            BOOL selected=FALSE;
            Check(p&&SUCCEEDED(p->get_CurrentIsSelected(&selected)),L"Model radio selection state unavailable.");
            // Names are read only from radio buttons scoped to the exact model menu.
            Check(!name.empty()&&name.size()<=100&&name.find_first_of(L"\r\n\t")==name.npos,L"Unexpected model radio label.");
            Check(std::none_of(result.begin(),result.end(),[&](auto& x){return x.name==name;}),L"Duplicate model radio label.");
            bool enabled=Enabled(e)&&static_cast<bool>(Pattern<IUIAutomationInvokePattern>(e,UIA_InvokePatternId));
            result.push_back({name,older,selected!=FALSE,enabled,e});
            if(report)log.line(L"Model option: "+name+(selected?L" selected":L" not-selected")+(enabled?L" invokable":L" unavailable"));
        }
        Check(result.size()<=24,L"Unexpectedly large model list.");
        return result;
    }
    Element OpenTopModelList(const Element& editor){
        auto state=PickerExpanded();Check(state.has_value(),L"Cannot read model picker expansion.");
        if(*state){
            auto menu=NamedModelMenu();
            auto rows=ReadModelOptions(menu,false);
            if(std::any_of(rows.begin(),rows.end(),[](auto& x){return x.name==L"Default";})){
                bool olderExpanded=false;
                for(auto& e:Scan(menu))if(Visible(e)&&Type(e)==UIA_MenuItemControlTypeId&&Name(e)==L"Older models"){
                    auto p=Pattern<IUIAutomationExpandCollapsePattern>(e,UIA_ExpandCollapsePatternId);ExpandCollapseState olderState{};
                    olderExpanded=p&&SUCCEEDED(p->get_CurrentExpandCollapseState(&olderState))&&olderState==ExpandCollapseState_Expanded;
                }
                if(!olderExpanded)return menu;
            }
        }
        auto menu=FreshEffortMenu(editor);
        auto chevron=Unique(Scan(menu),[](auto& e){return Type(e)==UIA_MenuItemControlTypeId&&Name(e)==L"Select model";});
        ModelGuard(editor);Invoke(chevron);std::this_thread::sleep_for(400ms);
        menu=NamedModelMenu();
        auto rows=ReadModelOptions(menu,false);
        Check(std::any_of(rows.begin(),rows.end(),[](auto& x){return x.name==L"Default";}),L"Chevron model list not verified.");
        return menu;
    }
    Element OpenOlderModelList(const Element& editor){
        auto menu=OpenTopModelList(editor);
        auto older=Unique(Scan(menu),[](auto& e){return Type(e)==UIA_MenuItemControlTypeId&&Name(e)==L"Older models";});
        auto p=Pattern<IUIAutomationExpandCollapsePattern>(older,UIA_ExpandCollapsePatternId);
        ExpandCollapseState state{};
        Check(p&&SUCCEEDED(p->get_CurrentExpandCollapseState(&state)),L"Older models expansion state unavailable.");
        if(state==ExpandCollapseState_Collapsed){
            ModelGuard(editor);Check(SUCCEEDED(p->Expand()),L"Older models expansion failed.");std::this_thread::sleep_for(400ms);
        }else Check(state==ExpandCollapseState_Expanded,L"Older models cannot be expanded.");
        // Accept a named child menu, or older radio items remaining in the verified outer model menu.
        Element submenu;
        for(auto& e:Scan(root))if(Visible(e)&&Enabled(e)&&Type(e)==UIA_MenuControlTypeId&&Name(e)==L"Older models"){
            Check(!submenu,L"Multiple older model menus.");submenu=e;
        }
        return submenu?submenu:NamedModelMenu();
    }
    Element OpenModelList(const Element& editor,bool older){
        return older?OpenOlderModelList(editor):OpenTopModelList(editor);
    }
    void SelectDiagnosticModel(const Element& editor,const ModelOption& wanted){
        auto rows=ReadModelOptions(OpenModelList(editor,wanted.older),wanted.older);
        auto i=std::find_if(rows.begin(),rows.end(),[&](auto& x){return x.name==wanted.name;});
        Check(i!=rows.end()&&i->enabled,L"Requested diagnostic model is no longer available.");
        if(!i->selected){
            ModelGuard(editor);log.line(L"Invoking model radio: "+wanted.name);Invoke(i->element);std::this_thread::sleep_for(500ms);
        }
        rows=ReadModelOptions(OpenModelList(editor,wanted.older),wanted.older);
        Check(std::count_if(rows.begin(),rows.end(),[](auto& x){return x.selected;})==1&&
            std::any_of(rows.begin(),rows.end(),[&](auto& x){return x.selected&&x.name==wanted.name;}),L"Model selection not verified.");
        log.line(L"Verified selected model: "+wanted.name);
    }
    std::wstring PickerLabels(){
        std::wstring labels;bool modelSeen=false,effortSeen=false;
        for(auto& e:Scan(ModelPicker()))if(Visible(e)&&Type(e)==UIA_TextControlTypeId){
            auto n=Name(e);if(!SafeDiagnosticLabel(n))continue;
            if(!labels.empty())labels+=L" / ";labels+=n;
            modelSeen|=n.find(L"Sol")!=n.npos||n.find(L"Astra")!=n.npos||n.find(L"Terra")!=n.npos||n.find(L"Luna")!=n.npos||n.starts_with(L"GPT-");
            for(auto effort:{L"Instant",L"Low",L"Light",L"Lite",L"Medium",L"High",L"Extra High",L"Max",L"Maximum",L"Standard",L"Extended",L"Thinking",L"Pro",L"Fast",L"Auto"})
                effortSeen|=n==effort||n.ends_with(std::wstring(L" ")+effort);
        }
        log.line(L"Picker descendant labels: "+(labels.empty()?L"(not exposed)":labels));
        return (labels==L"Instant"||(modelSeen&&effortSeen))?labels:L"";
    }
    void InspectPower(const Element& power){
        log.line(L"*** Power menu item properties (read-only)");
        log.line(std::wstring(L"Power patterns:")+
            (Pattern<IUIAutomationInvokePattern>(power,UIA_InvokePatternId)?L" Invoke":L"")+
            (Pattern<IUIAutomationValuePattern>(power,UIA_ValuePatternId)?L" Value":L"")+
            (Pattern<IUIAutomationRangeValuePattern>(power,UIA_RangeValuePatternId)?L" RangeValue":L"")+
            (Pattern<IUIAutomationSelectionItemPattern>(power,UIA_SelectionItemPatternId)?L" SelectionItem":L"")+
            (Pattern<IUIAutomationTogglePattern>(power,UIA_TogglePatternId)?L" Toggle":L"")+
            (Pattern<IUIAutomationExpandCollapsePattern>(power,UIA_ExpandCollapsePatternId)?L" ExpandCollapse":L""));
        auto report=[&](const wchar_t* field,const std::optional<std::wstring>& v){
            if(!v){log.line(std::wstring(field)+L": unavailable");return;}
            // This is the unique exact Power menu item, never a transcript/editor.
            if(v->size()<=120&&v->find_first_of(L"\r\n\t")==v->npos)log.line(std::wstring(field)+L": "+*v);
            else log.line(std::wstring(field)+L": (redacted or over limit)");
        };
        report(L"Power Value",Value(power));report(L"Power Legacy Value",LegacyValue(power));
        if(auto p=Pattern<IUIAutomationValuePattern>(power,UIA_ValuePatternId)){
            BOOL ro=TRUE;if(SUCCEEDED(p->get_CurrentIsReadOnly(&ro)))log.line(ro?L"Power Value read-only":L"Power Value writable");
        }
        auto legacy=Pattern<IUIAutomationLegacyIAccessiblePattern>(power,UIA_LegacyIAccessiblePatternId);
        if(legacy){
            DWORD role=0,state=0;
            if(SUCCEEDED(legacy->get_CurrentRole(&role)))log.line(L"Power Legacy role="+std::to_wstring(role));
            if(SUCCEEDED(legacy->get_CurrentState(&state)))log.line(L"Power Legacy state="+std::to_wstring(state));
            BSTR b=nullptr;
            if(SUCCEEDED(legacy->get_CurrentDefaultAction(&b)))report(L"Power Legacy default action",Str(b));else SysFreeString(b);
            b=nullptr;if(SUCCEEDED(legacy->get_CurrentDescription(&b)))report(L"Power Legacy description",Str(b));else SysFreeString(b);
            b=nullptr;if(SUCCEEDED(legacy->get_CurrentKeyboardShortcut(&b)))report(L"Power Legacy shortcut",Str(b));else SysFreeString(b);
            ComPtr<IAccessible> a;HRESULT hr=legacy->GetIAccessible(a.GetAddressOf());
            log.line(L"Power GetIAccessible HRESULT="+std::to_wstring(static_cast<long>(hr)));
            if(SUCCEEDED(hr)&&a)log.line(HasIA2(a)?L"Power IAccessible2 available":L"Power IAccessible2 unavailable");
        }
        auto raw=Scan(power,false,true);
        for(auto& e:raw)if(Visible(e)){
            auto n=Name(e);
            log.line(L"Power child type="+std::to_wstring(Type(e))+
                L" name="+(SafeDiagnosticLabel(n)?n:L"(redacted)")+
                (Pattern<IUIAutomationRangeValuePattern>(e,UIA_RangeValuePatternId)?L" RangeValue":L"")+
                (Pattern<IUIAutomationInvokePattern>(e,UIA_InvokePatternId)?L" Invoke":L"")+
                (Pattern<IUIAutomationValuePattern>(e,UIA_ValuePatternId)?L" Value":L""));
        }
        log.line(L"Power metadata inspection only; no Invoke in this inspection.");
    }
    std::optional<EffortRange> ReadEffortRange(const Element& menu){
        std::optional<EffortRange> result;
        auto elements=Scan(menu,true,true);
        Element power;
        for(auto& e:elements)if(Visible(e)&&Enabled(e)&&Type(e)==UIA_MenuItemControlTypeId&&Name(e)==L"Power"){
            Check(!power,L"Ambiguous Power menu item.");power=e;
        }
        if(power)InspectPower(power);
        for(auto& e:elements)if(Visible(e)){
            auto t=Type(e);
            if(t==UIA_MenuItemControlTypeId){
                auto n=Name(e); // Only menu items under the exact model popup.
                if(n.size()<=100&&n.find_first_of(L"\r\n\t")==n.npos)log.line(L"Model popup menu item: "+n);
            }
            auto p=Pattern<IUIAutomationRangeValuePattern>(e,UIA_RangeValuePatternId);
            if(!p||!Enabled(e))continue;
            auto n=Name(e);
            if(t!=UIA_SliderControlTypeId&&n!=L"Reasoning effort"&&n!=L"Select reasoning effort"&&n!=L"Reasoning"&&!(power&&SameElement(power,e))){
                log.line(L"Range exposed on unverified control; read-only.");continue;
            }
            EffortRange r;r.element=e;BOOL ro=TRUE;
            if(FAILED(p->get_CurrentIsReadOnly(&ro))||ro||FAILED(p->get_CurrentMinimum(&r.lo))||
                FAILED(p->get_CurrentMaximum(&r.hi))||FAILED(p->get_CurrentSmallChange(&r.step))||
                FAILED(p->get_CurrentValue(&r.current)))continue;
            r.positions=DiscreteEffortPositions(r.lo,r.hi,r.step,r.current);
            log.line(L"Model popup range min="+std::to_wstring(r.lo)+L" max="+std::to_wstring(r.hi)+
                L" step="+std::to_wstring(r.step)+L" current="+std::to_wstring(r.current));
            if(r.positions.empty())continue;
            Check(!result,L"Multiple writable discrete effort ranges; no slider mutation.");
            result=std::move(r);
        }
        if(!result)log.line(L"No unique writable discrete effort range exposed; effort enumeration unavailable.");
        return result;
    }
    void SetDiagnosticEffort(const Element& editor,const EffortRange& original,double value){
        auto current=ReadEffortRange(NamedModelMenu());
        Check(current&&SameElement(current->element,original.element)&&current->lo==original.lo&&
            current->hi==original.hi&&current->step==original.step,L"Effort range identity or bounds changed.");
        Check(std::find(original.positions.begin(),original.positions.end(),value)!=original.positions.end()||
            value==original.current,L"Requested effort is outside verified positions.");
        auto p=Pattern<IUIAutomationRangeValuePattern>(current->element,UIA_RangeValuePatternId);
        if(std::abs(current->current-value)>1e-6){
            ModelGuard(editor);Check(p&&SUCCEEDED(p->SetValue(value)),L"Effort SetValue failed.");std::this_thread::sleep_for(300ms);
        }
        double readback=0;
        Check(p&&SUCCEEDED(p->get_CurrentValue(&readback))&&std::abs(readback-value)<=1e-6,L"Effort numeric readback not verified.");
        log.line(L"Verified effort range position: "+std::to_wstring(value));
        PickerLabels();
    }
    Element WaitForModelPopup(){
        log.line(L"Waiting up to 30 seconds for ChatGPT foreground and open slider popup, read-only.");
        auto deadline=std::chrono::steady_clock::now()+30s;
        do{
            if(Foreground())try{
                auto expanded=PickerExpanded();
                if(expanded&&*expanded){
                    auto menu=NamedModelMenu();
                    auto controls=Scan(menu);
                    int powers=0,chevrons=0;
                    for(auto& e:controls)if(Visible(e)&&Enabled(e)&&Type(e)==UIA_MenuItemControlTypeId){
                        auto name=Name(e);if(name==L"Power")++powers;if(name==L"Select model")++chevrons;
                    }
                    if(powers==1&&chevrons==1){
                        log.line(L"Foreground slider popup verified; beginning test.");
                        return menu;
                    }
                }
            }catch(const Failure&){/* transient UIA tree while user opens the popup */}
            std::this_thread::sleep_for(250ms);
        }while(std::chrono::steady_clock::now()<deadline);
        throw Failure{L"Timed out waiting for the open slider popup; no settings changed."};
    }
    Element VerifiedSliderPopup(){
        auto expanded=PickerExpanded();
        if(!expanded||!*expanded)return {};
        auto menu=NamedModelMenu();int powers=0,chevrons=0;
        for(auto& e:Scan(menu))if(Visible(e)&&Enabled(e)&&Type(e)==UIA_MenuItemControlTypeId){
            auto name=Name(e);if(name==L"Power")++powers;if(name==L"Select model")++chevrons;
        }
        return powers==1&&chevrons==1?menu:Element{};
    }
    void SliderKey(const Element& editor,WORD key,bool shortcut=false){
        ModelGuard(editor);
        Element focus;
        Check(SUCCEEDED(automation->GetFocusedElement(focus.GetAddressOf()))&&focus,L"Keyboard focus unavailable; no key sent.");
        if(shortcut){
            auto open=PickerExpanded();
            Check(open&&!*open&&SameElement(editor,focus),L"Closed picker or composer focus not verified; no shortcut sent.");
        }else{
            auto menu=VerifiedSliderPopup();Check(static_cast<bool>(menu),L"Slider popup not verified; no key sent.");
            bool scoped=SameElement(focus,menu)||SameElement(focus,ModelPicker());
            for(auto& e:Scan(menu,true,true))if(SameElement(focus,e)){scoped=true;break;}
            auto focusName=Name(focus);
            log.line(L"Slider focus type="+std::to_wstring(Type(focus))+L" name="+
                (SafeDiagnosticLabel(focusName)?focusName:L"(redacted)"));
            Check(scoped,L"Keyboard focus is outside the verified slider popup; no key sent.");
            if(key==VK_LEFT||key==VK_RIGHT)Check(Type(focus)==UIA_MenuItemControlTypeId&&focusName==L"Power",
                L"Keyboard focus is not the verified Power item; no arrow sent.");
        }
        std::vector<INPUT> inputs;
        auto append=[&](WORD vk,bool up){
            INPUT in{};in.type=INPUT_KEYBOARD;in.ki.wVk=vk;
            in.ki.dwFlags=(up?KEYEVENTF_KEYUP:0)|((vk==VK_LEFT||vk==VK_RIGHT)?KEYEVENTF_EXTENDEDKEY:0);
            inputs.push_back(in);
        };
        if(shortcut){append(VK_CONTROL,false);append(VK_SHIFT,false);}
        append(key,false);append(key,true);
        if(shortcut){append(VK_SHIFT,true);append(VK_CONTROL,true);}
        for(int vk:{VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN,VK_LBUTTON,VK_RBUTTON,VK_MBUTTON})
            Check(!(GetAsyncKeyState(vk)&0x8000),L"User input held; no diagnostic key sent.");
        Element finalFocus;
        Check(SUCCEEDED(automation->GetFocusedElement(finalFocus.GetAddressOf()))&&SameElement(focus,finalFocus)&&Foreground(),L"Focus changed before keyboard action; no key sent.");
        log.line(shortcut?L"Sending Ctrl+Shift+M once.":key==VK_LEFT?L"Sending Left once.":key==VK_RIGHT?L"Sending Right once.":L"Sending Escape once.");
        const UINT n=static_cast<UINT>(inputs.size());
        const UINT done=SendInput(n,inputs.data(),sizeof(INPUT));
        log.line(L"SendInput events accepted: "+std::to_wstring(done)+L" / "+std::to_wstring(n));
        if(done!=n){
            // Release only keys whose injected down event may have been accepted.
            std::vector<INPUT> releases;
            for(UINT i=0;i<done&&i<n;++i)if(!(inputs[i].ki.dwFlags&KEYEVENTF_KEYUP)){
                bool released=false;
                for(UINT j=i+1;j<done&&j<n;++j)if(inputs[j].ki.wVk==inputs[i].ki.wVk&&(inputs[j].ki.dwFlags&KEYEVENTF_KEYUP))released=true;
                if(!released){auto up=inputs[i];up.ki.dwFlags|=KEYEVENTF_KEYUP;releases.push_back(up);}
            }
            if(!releases.empty())SendInput(static_cast<UINT>(releases.size()),releases.data(),sizeof(INPUT));
            throw Failure{L"Keyboard action incomplete; inspect settings manually. No repeat."};
        }
    }
    Element AwaitSliderPopup(){
        auto deadline=std::chrono::steady_clock::now()+5s;
        do{
            Check(Foreground(),L"ChatGPT lost foreground; no further keyboard input.");
            try{if(auto menu=VerifiedSliderPopup())return menu;}catch(const Failure&){}
            std::this_thread::sleep_for(150ms);
        }while(std::chrono::steady_clock::now()<deadline);
        throw Failure{L"Shortcut did not produce a verified slider popup; no repeat."};
    }
    void OpenSliderFromClosed(const Element& editor,const std::wstring& expected){
        ModelGuard(editor);
        auto open=PickerExpanded();
        Check(open&&!*open&&PickerLabels()==expected,L"Closed picker labels not verified; no shortcut sent.");
        Check(SUCCEEDED(editor->SetFocus()),L"Cannot focus original composer.");
        std::this_thread::sleep_for(150ms);
        SliderKey(editor,L'M',true);
        AwaitSliderPopup();
        log.line(L"Shortcut opened verified slider popup.");
        auto openLabels=PickerLabels();
        // V0.1.11 showed that the closed button's text is hidden in the popup.
        // Treat unavailable labels as unavailable, not as a change.
        Check(openLabels.empty()||openLabels==expected,L"Conflicting open picker labels; no arrow sent.");
        if(openLabels.empty())log.line(L"Open picker labels unavailable; will verify after closing.");
    }
    std::wstring CloseSliderAndRead(const Element& editor){
        // Some popup implementations dismiss themselves after a selection.
        ModelGuard(editor);
        auto open=PickerExpanded();
        Check(open.has_value(),L"Picker state unavailable after arrow; inspect manually.");
        if(*open){
            SliderKey(editor,VK_ESCAPE);
        }else log.line(L"Picker already closed after arrow.");
        auto deadline=std::chrono::steady_clock::now()+5s;
        std::wstring previous;
        do{
            ModelGuard(editor);
            open=PickerExpanded();
            if(open&&!*open){
                auto labels=PickerLabels();
                if(!labels.empty()&&labels==previous){
                    log.line(L"Closed picker labels verified: "+labels);
                    return labels;
                }
                previous=labels;
            }else previous.clear();
            std::this_thread::sleep_for(150ms);
        }while(std::chrono::steady_clock::now()<deadline);
        throw Failure{L"Closed picker labels not verified; inspect manually. No repeat."};
    }
    void BringForeground(bool diagnostic){
        if(!Foreground()){
            BOOL raised=SetForegroundWindow(window);
            log.line(raised?L"SetForegroundWindow returned true.":L"SetForegroundWindow returned false.");
        }
        auto deadline=std::chrono::steady_clock::now()+(diagnostic?15s:3s);
        while(!Foreground()&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(200ms);
        Check(Foreground(),L"ChatGPT did not reach foreground; no picker action.");
    }
    std::wstring ClosedDefaultLabels(const Element& editor){
        ModelGuard(editor);
        auto open=PickerExpanded();
        Check(open&&!*open,L"Start with the model picker closed; no action.");
        auto labels=PickerLabels();
        Check(DefaultSliderPosition(labels).has_value(),L"Closed picker is not a supported Default slider state.");
        return labels;
    }
    std::wstring MoveDefaultSlider(const Element& editor,std::wstring labels,int wanted,const JobTarget* target=nullptr){
        auto position=DefaultSliderPosition(labels);
        Check(position&&wanted>=0&&wanted<5,L"Unsupported Default slider position.");
        for(int i=0;i<4&&*position!=wanted;++i){
            if(target)Check(CurrentJobTarget(*target),L"Conversation changed before slider action.");
            const int next=*position+(wanted>*position?1:-1);
            OpenSliderFromClosed(editor,labels);
            if(target)Check(CurrentJobTarget(*target),L"Conversation changed before slider arrow.");
            SliderKey(editor,next>*position?VK_RIGHT:VK_LEFT);
            std::this_thread::sleep_for(350ms);
            labels=CloseSliderAndRead(editor);
            position=DefaultSliderPosition(labels);
            Check(position&&*position==next,L"Unexpected slider transition; no repeat. Inspect model settings manually.");
            if(target)Check(CurrentJobTarget(*target),L"Conversation changed after slider action.");
        }
        Check(*position==wanted,L"Requested Default slider position not verified.");
        return labels;
    }
    bool SelectedDefaultSlider(const Element& editor,int wanted){
        auto labels=ClosedDefaultLabels(editor);
        return DefaultSliderPosition(labels)==wanted;
    }
    void TestSlider(){
        log.line(L"*** Five-position Default keyboard slider diagnostic. No chevron, prompt or Send.");
        BringForeground(true);
        auto editor=WaitDiagnosticComposer({},L"Slider test");
        auto original=ClosedDefaultLabels(editor);
        const int start=*DefaultSliderPosition(original);
        try{
            auto labels=MoveDefaultSlider(editor,original,0);
            labels=MoveDefaultSlider(editor,labels,4);
            labels=MoveDefaultSlider(editor,labels,start);
            Check(labels==original,L"Original labels not restored; inspect manually.");
            log.line(L"All five positions verified; original picker labels restored. No Send attempted.");
        }catch(const Failure& f){
            log.line(f.message);log.line(L"*** Failure control views (read-only). No Send attempted.");
            Dump(false,true);Dump(true,true);throw;
        }
    }
    // Physical click is restricted to verified project/first-conversation
    // navigation (manual or native Latest). The hit must be the same sidebar entry (or its non-actionable
    // text descendant), not a menu, another window or a nested action button.
    template<class Refresh>
    void ClickSidebarDiagnostic(const Element& row,Refresh refresh,bool right=false){
        auto actionable=[&](const Element& e){
            Check(e&&Visible(e),L"Sidebar row not visible; no click.");
            Check(Enabled(e),L"Sidebar row disabled; no click.");
            Check(Sidebar(e),L"Sidebar row class changed; no click.");
            Check(GetForegroundWindow()==window,L"ChatGPT lost exact foreground; no click.");
        };
        actionable(row);
        auto clickable=[](const Element& e)->std::optional<POINT>{
            POINT point{};BOOL got=FALSE;RECT bounds{};
            if(FAILED(e->GetClickablePoint(&point,&got))||!got||
               FAILED(e->get_CurrentBoundingRectangle(&bounds))||!PtInRect(&bounds,point))return {};
            return point;
        };
        POINT point{};
        ComPtr<IUIAutomationTreeWalker> walker;
        Check(SUCCEEDED(automation->get_RawViewWalker(walker.GetAddressOf()))&&walker,L"Raw hit-test walker unavailable.");
        auto checkHit=[&](const Element& expected,POINT probe){
            Check(GetForegroundWindow()==window,L"Hit-test: ChatGPT lost exact foreground; no click.");
            auto hwnd=WindowFromPoint(probe);
            if(!hwnd||GetAncestor(hwnd,GA_ROOT)!=window)return false;
            Element hit;
            if(FAILED(automation->ElementFromPoint(probe,hit.GetAddressOf()))||!hit)return false;
            for(int depth=0;hit&&depth<=8;++depth){
                if(SameElement(hit,expected)){
                    log.line(L"Hit-test: verified sidebar row at ancestry depth "+std::to_wstring(depth));
                    return true;
                }
                auto type=Type(hit);
                const bool text=type==UIA_TextControlTypeId;
                if(!text&&type!=UIA_GroupControlTypeId&&type!=UIA_ImageControlTypeId&&type!=UIA_CustomControlTypeId){
                    log.line(L"Hit-test: rejected independent control type "+std::to_wstring(type));return false;
                }
                // A scrolling exact-title Text element may expose an inherited
                // Invoke or a sidebar CSS substring; its raw ancestry must
                // still reach this exact row. Never accept a button/link.
                const bool exactLabel=text&&!Name(expected).empty()&&Name(hit)==Name(expected);
                if((Pattern<IUIAutomationInvokePattern>(hit,UIA_InvokePatternId)||Sidebar(hit))&&!exactLabel){
                    log.line(L"Hit-test: rejected nested action or sidebar class, type "+std::to_wstring(type));return false;
                }
                if(Pattern<IUIAutomationTogglePattern>(hit,UIA_TogglePatternId)||
                   Pattern<IUIAutomationExpandCollapsePattern>(hit,UIA_ExpandCollapsePatternId)||
                   Pattern<IUIAutomationSelectionItemPattern>(hit,UIA_SelectionItemPatternId))return false;
                Element parent;if(FAILED(walker->GetParentElement(hit.Get(),parent.GetAddressOf())))return false;
                hit=parent;
            }
            return false;
        };
        auto points=[&](const Element& e){
            RECT bounds{};Check(SUCCEEDED(e->get_CurrentBoundingRectangle(&bounds))&&bounds.right>bounds.left&&bounds.bottom>bounds.top,
                L"Sidebar row bounds unavailable; no click.");
            std::vector<POINT> result;
            if(auto exposed=clickable(e))result.push_back(*exposed);
            for(int x:SidebarTextOffsets(bounds.right-bounds.left)){
                POINT p{bounds.left+x,bounds.top+(bounds.bottom-bounds.top)/2};
                if(std::none_of(result.begin(),result.end(),[&](POINT old){return old.x==p.x&&old.y==p.y;}))result.push_back(p);
            }
            return result;
        };
        auto checkInput=[](){
            for(int vk:{VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN,VK_LBUTTON,VK_RBUTTON,VK_MBUTTON})
                Check(!(GetAsyncKeyState(vk)&0x8000),L"Input guard: modifier or mouse button pressed; no click.");
        };
        auto checkPointer=[&](){
            POINT actual{};
            Check(GetCursorPos(&actual)!=FALSE,L"Pointer guard: cursor position unavailable; no click.");
            Check(actual.x==point.x&&actual.y==point.y,L"Pointer guard: cursor moved; no click.");
        };
        // Try bounded geometrical alternatives, never a speculative click.
        // Reacquire and hit-test after each hover because scrolling text
        // and newly revealed actions can change the accessibility target.
        bool verified=false,moved=false;auto current=row;
        auto candidates=points(row);
        for(size_t i=0;i<candidates.size();++i){
            checkInput();
            if(moved)checkPointer(); // never override intervening user movement
            current=refresh();
            Check(current&&SameElement(row,current),L"Identity guard: sidebar row changed during hover; no click.");
            actionable(current);
            auto fresh=points(current);
            if(i>=fresh.size())break;
            POINT proposed=fresh[i];
            if(!checkHit(current,proposed))continue;
            point=proposed;
            Check(SetCursorPos(point.x,point.y)!=FALSE,L"Could not position pointer for diagnostic click.");moved=true;
            std::this_thread::sleep_for(400ms);
            checkPointer();checkInput();
            current=refresh();
            Check(current&&SameElement(row,current),L"Identity guard: sidebar row changed during hover; no click.");
            actionable(current);
            RECT bounds{};
            if(SUCCEEDED(current->get_CurrentBoundingRectangle(&bounds))&&PtInRect(&bounds,point)&&checkHit(current,point)){
                verified=true;break;
            }
            log.line(L"Hover changed the hit target; trying another verified text-side point.");
        }
        Check(verified,L"Hit-test: no safe post-hover sidebar point; no click.");
        Check(checkHit(current,point),L"Hit-test changed immediately before click; no click.");
        checkPointer();checkInput();actionable(current);
        log.line(L"Pre-click guards passed: identity, bounds, exact foreground, hit-test, pointer and input.");
        INPUT events[2]{};events[0].type=INPUT_MOUSE;events[0].mi.dwFlags=right?MOUSEEVENTF_RIGHTDOWN:MOUSEEVENTF_LEFTDOWN;
        events[1].type=INPUT_MOUSE;events[1].mi.dwFlags=right?MOUSEEVENTF_RIGHTUP:MOUSEEVENTF_LEFTUP;
        auto count=SendInput(2,events,sizeof(INPUT));
        if(count==1)SendInput(1,&events[1],sizeof(INPUT));
        log.line(L"Diagnostic sidebar mouse events accepted: "+std::to_wstring(count)+L"/2");
        Check(count==2,L"Mouse click incomplete; no further action.");
    }
    struct NavigationEvidence {
        Element document;
        std::optional<ChatUrl> url;
        std::wstring documentName;
        int documents=0;
        std::optional<bool> selected,legacySelected,focused;
    };
    NavigationEvidence ReadNavigationEvidence(const Element& row,const wchar_t* phase){
        NavigationEvidence evidence;
        auto controls=Scan(root,true,true);controls.insert(controls.begin(),root);
        for(auto& e:controls)if(Type(e)==UIA_DocumentControlTypeId&&Visible(e)){
            ++evidence.documents;evidence.document=e;
        }
        if(evidence.documents==1){
            evidence.url=Url(evidence.document);
            evidence.documentName=Name(evidence.document);
        }else evidence.document.Reset();
        if(row){
            BOOL flag=FALSE;
            if(auto p=Pattern<IUIAutomationSelectionItemPattern>(row,UIA_SelectionItemPatternId))
                if(SUCCEEDED(p->get_CurrentIsSelected(&flag)))evidence.selected=flag!=FALSE;
            if(auto state=LegacyState(row))evidence.legacySelected=(*state&STATE_SYSTEM_SELECTED)!=0;
            if(SUCCEEDED(row->get_CurrentHasKeyboardFocus(&flag)))evidence.focused=flag!=FALSE;
        }
        auto flagText=[](const std::optional<bool>& v){return !v?L"unavailable":*v?L"true":L"false";};
        log.line(std::wstring(phase)+L": visible documents="+std::to_wstring(evidence.documents)+
            L"; canonical URL="+(evidence.url?L"present":L"unavailable")+
            L"; target selected="+flagText(evidence.selected)+L"; legacy selected="+flagText(evidence.legacySelected)+
            L"; target focused="+flagText(evidence.focused));
        return evidence;
    }
    void CompareNavigationEvidence(const NavigationEvidence& before,const NavigationEvidence& after){
        auto change=[](const std::optional<bool>& a,const std::optional<bool>& b){
            return !a||!b?L"unavailable":*a==*b?L"unchanged":L"changed";
        };
        log.line(L"Navigation comparison (diagnostic only): document element="+
            std::wstring(!before.document||!after.document?L"unavailable":SameElement(before.document,after.document)?L"same":L"changed")+
            L"; document title="+(!before.document||!after.document||before.documentName.empty()||after.documentName.empty()?L"unavailable":before.documentName==after.documentName?L"unchanged":L"changed")+
            L"; canonical URL="+(!before.url||!after.url?L"unavailable":before.url->canonical==after.url->canonical?L"unchanged":L"changed")+
            L"; target selection="+change(before.selected,after.selected)+
            L"; legacy selection="+change(before.legacySelected,after.legacySelected)+
            L"; keyboard focus="+change(before.focused,after.focused));
    }
    static const wchar_t* TitleRelationLabel(DocumentTitleRelation value){
        switch(value){
        case DocumentTitleRelation::Exact:return L"exact";
        case DocumentTitleRelation::Normalized:return L"normalized equality";
        case DocumentTitleRelation::AppSuffix:return L"equality after recognized app suffix";
        case DocumentTitleRelation::Different:return L"different";
        default:return L"unavailable";
        }
    }
    // Inspect only visible, actionable labels. No clipboard access, menu
    // activation, Share, Copy link or other command is performed here.
    void ProbeConversationLinkControls(const Element& row={}){
        size_t copyLinks=0,shareItems=0,options=0;
        auto controls=Scan(root,false,true);
        for(auto& e:controls){
            const auto type=Type(e);
            if(!Visible(e)||!Enabled(e)||Sidebar(e)||
                (type!=UIA_MenuItemControlTypeId&&type!=UIA_ButtonControlTypeId&&type!=UIA_HyperlinkControlTypeId))continue;
            const auto n=Name(e);
            if(CopyConversationLinkLabel(n))++copyLinks;
            if(n==L"Share")++shareItems;
        }
        if(row){
            for(auto& e:Scan(row,false,true)){
                if(!Visible(e)||!Enabled(e)||Type(e)!=UIA_ButtonControlTypeId)continue;
                const auto n=Name(e);
                if(n==L"More options"||n==L"Conversation options"||n==L"Chat options"||n==L"More actions")++options;
            }
        }
        log.line(L"Read-only conversation-menu evidence: visible enabled Copy link labels="+std::to_wstring(copyLinks)+
            L"; Share labels="+std::to_wstring(shareItems)+L"; target row named options buttons="+
            (row?std::to_wstring(options):L"not inspected")+L". No commands invoked.");
        log.line(L"Zero labels with the menu closed is not proof the command is unavailable. Inspect app after 5 seconds with the conversation menu open.");
    }
    enum class ManualNavigationEvidence { None, Clicked, TitleMatched, ScopedUrl };
    std::optional<bool> ProjectExpanded(const Element& row){
        std::optional<bool> result;
        if(auto pattern=Pattern<IUIAutomationExpandCollapsePattern>(row,UIA_ExpandCollapsePatternId)){
            ExpandCollapseState state{};if(SUCCEEDED(pattern->get_CurrentExpandCollapseState(&state))){
                if(state==ExpandCollapseState_Expanded)result=true;
                else if(state==ExpandCollapseState_Collapsed)result=false;
            }
        }
        if(auto state=LegacyState(row)){
            bool expanded=(*state&STATE_SYSTEM_EXPANDED)!=0,collapsed=(*state&STATE_SYSTEM_COLLAPSED)!=0;
            if(expanded&&collapsed)return {};
            if(expanded||collapsed){if(result&&*result!=expanded)return {};result=expanded;}
        }
        return result;
    }
    // Walk only the nearest project-specific container. Reject a container
    // which also includes another expandable folder or a Projects section.
    // Never infer scope from a flat sequence of unrelated sidebar rows.
    Element FirstProjectConversation(const Element& folder,std::vector<Element>* scopedRows=nullptr){
        ComPtr<IUIAutomationTreeWalker> walker;
        Check(SUCCEEDED(automation->get_RawViewWalker(walker.GetAddressOf()))&&walker,L"Raw project scope walker unavailable.");
        auto action=[](const Element& e){auto t=Type(e);return Sidebar(e)&&(t==UIA_ButtonControlTypeId||t==UIA_HyperlinkControlTypeId||t==UIA_TreeItemControlTypeId);};
        RECT folderBounds{};Check(SUCCEEDED(folder->get_CurrentBoundingRectangle(&folderBounds)),L"Project row bounds unavailable.");
        Element scope=folder;
        for(int depth=0;scope&&depth<=4;++depth){
            if(SameElement(scope,root)||Type(scope)==UIA_DocumentControlTypeId||Type(scope)==UIA_WindowControlTypeId)break;
            auto nodes=Scan(scope,true,true);nodes.insert(nodes.begin(),scope);
            std::vector<Element> chats,seen;int folders=0,duplicateRepresentations=0;bool after=false,boundary=false;
            for(auto& e:nodes){
                if(Name(e)==L"Projects")boundary=true;
                if(!action(e))continue;
                // Only UIA's positive CompareElements identity is sufficient
                // to merge representations. Never deduplicate by name or bounds.
                if(std::any_of(seen.begin(),seen.end(),[&](const auto& prior){return SameElement(prior,e);})){++duplicateRepresentations;continue;}
                seen.push_back(e);
                if(SameElement(e,folder)){++folders;after=true;continue;}
                if(HasExpansionState(e)||Class(e).find(L"group/folder-row")!=std::wstring::npos){++folders;continue;}
                if(!after){boundary=true;continue;}
                chats.push_back(e);
            }
            log.line(L"Project scope depth="+std::to_wstring(depth)+L"; folders="+std::to_wstring(folders)+
                L"; conversation-like rows="+std::to_wstring(chats.size())+L"; boundary="+std::to_wstring(boundary)+
                L"; duplicate UIA identities="+std::to_wstring(duplicateRepresentations));
            if(boundary||folders!=1)break;
            if(!chats.empty()){
                auto first=chats.front();
                RECT firstBounds{};Check(Visible(first)&&Enabled(first)&&!Name(first).empty()&&
                    SUCCEEDED(first->get_CurrentBoundingRectangle(&firstBounds))&&firstBounds.top>=folderBounds.bottom,
                    L"First project conversation is not a verified visible row below the folder.");
                for(size_t i=1;i<chats.size();++i)if(Visible(chats[i])){
                    RECT bounds{};Check(SUCCEEDED(chats[i]->get_CurrentBoundingRectangle(&bounds))&&bounds.top>=firstBounds.bottom,
                        L"Conversation rows are not in an unambiguous vertical order.");
                }
                if(scopedRows)*scopedRows=std::move(chats);
                return first;
            }
            Element parent;if(FAILED(walker->GetParentElement(scope.Get(),parent.GetAddressOf())))break;
            scope=parent;
        }
        throw Failure{L"No isolated project conversation container exposed; no title-based click."};
    }
    // Diagnostic-only title/attribute evidence. Even a unique match does not
    // establish project membership; never used to authorize a scheduled Send.
    ManualNavigationEvidence ProbeProjectTitle(const Job& job,bool invoke){
        if(job.chatgptProjectName.empty()){log.line(L"ChatGPT project name not available in snapshot.");return ManualNavigationEvidence::None;}
        auto exact=[&](std::wstring_view name){return name==job.chatgptProjectName;};
        auto normalized=[&](std::wstring_view name){return DiagnosticTitleMatch(name,job.chatgptProjectName);};
        std::vector<Element> matches;
        size_t sidebarCount=0;
        for(auto& e:Scan(root))if(Sidebar(e)&&Visible(e)&&Enabled(e)&&Type(e)==UIA_ButtonControlTypeId){
            ++sidebarCount;if(exact(Name(e)))matches.push_back(e);
        }
        log.line(L"Visible sidebar buttons: "+std::to_wstring(sidebarCount)+L"; exact configured project-title candidates: "+std::to_wstring(matches.size()));
        log.line(L"V0.1.21 raw sidebar and IA2 project discovery. No prompt, model or Send.");
        // The configured title can occur on a text descendant, not on its parent
        // control. Do not log any actual title, URL, identifier or attribute data.
        auto all=Scan(root,true,true);
        size_t rawTitleCount=0,projectsHeaders=0;std::vector<Element> headers;
        for(auto& e:all)if(Visible(e)){
            auto n=Name(e);
            if(normalized(n)){++rawTitleCount;log.line(L"Raw exact normalized project title: type="+std::to_wstring(Type(e))+L" class="+DiagnosticClass(e));}
            if(n==L"Projects"){
                ++projectsHeaders;log.line(L"Raw Projects label: type="+std::to_wstring(Type(e))+L" class="+DiagnosticClass(e));
                if(Type(e)==UIA_ButtonControlTypeId&&Enabled(e))headers.push_back(e);
            }
        }
        log.line(L"Raw title matches="+std::to_wstring(rawTitleCount)+L"; Projects labels="+std::to_wstring(projectsHeaders));
        // A collapsed exact Projects-labelled button may be safely expanded
        // during this explicitly requested no-send test. Never toggle unknown state.
        if(invoke&&headers.size()==1&&Foreground()){
            auto header=headers.front();
            auto expand=Pattern<IUIAutomationExpandCollapsePattern>(header,UIA_ExpandCollapsePatternId);
            ExpandCollapseState state{};
            if(expand&&SUCCEEDED(expand->get_CurrentExpandCollapseState(&state))&&state==ExpandCollapseState_Collapsed){
                log.line(L"Expanding the unique collapsed Projects header for diagnostic.");
                if(SUCCEEDED(expand->Expand())){std::this_thread::sleep_for(600ms);all=Scan(root,true,true);}
            }
        }
        auto wanted=ProjectPage(job.projectUrl);
        auto report=[&](const Element& e,const std::wstring& prefix,bool inspectNative){
            auto name=Name(e);auto legacy=StringProperty(e,UIA_LegacyIAccessibleNamePropertyId);
            size_t match=normalized(name)||(legacy&&normalized(*legacy));
            std::wstring line=prefix+L" type="+std::to_wstring(Type(e))+L" class="+DiagnosticClass(e)+
                L" uia-name="+(name.empty()?L"empty":exact(name)?L"exact":normalized(name)?L"normalized":L"other")+
                L" legacy-name="+(!legacy?L"unavailable":legacy->empty()?L"empty":normalized(*legacy)?L"match":L"other");
            for(auto id:{UIA_AutomationIdPropertyId,UIA_AriaRolePropertyId,UIA_AriaPropertiesPropertyId,UIA_HelpTextPropertyId}){
                auto v=StringProperty(e,id);
                if(v&&!v->empty()){
                    line+=L" prop-"+std::to_wstring(id)+L"=present";
                    if(wanted&&v->find(wanted->project)!=v->npos)line+=L"(project-key)";
                    if(auto u=ParseUrl(*v);u&&wanted&&SameProject(*u,*wanted))line+=L"(scoped-url)";
                }
            }
            if(inspectNative){
                auto a=LegacyObject(e);auto nn=NativeName(a);auto nv=NativeName(a,true);
                line+=L" MSAA-name="+std::wstring(!nn?L"unavailable":nn->empty()?L"empty":normalized(*nn)?L"match":L"other");
                if(nn&&normalized(*nn))match=1;
                line+=L" MSAA-value-kind="+std::wstring(UrlKind(nv));
                if(nv){if(auto u=ParseUrl(*nv);u&&wanted&&SameProject(*u,*wanted))line+=L"(target-project)";}
                if(a.childId==CHILDID_SELF){
                    auto attrs=IA2Attributes(a.object);
                    line+=L" IA2-attributes="+std::wstring(!attrs?L"unavailable":attrs->empty()?L"empty":L"present");
                    if(attrs&&wanted){
                        if(attrs->find(wanted->project)!=attrs->npos)line+=L"(project-key)";
                        if(attrs->find(L"/g/g-p-")!=attrs->npos)line+=L"(project-route-marker)";
                        if(attrs->find(L"/c/")!=attrs->npos)line+=L"(conversation-route-marker)";
                    }
                }
            }
            log.line(line);return match!=0;
        };
        std::vector<Element> candidates;size_t rows=0,descendants=0;bool capped=false;
        for(auto& e:all){
            if(Type(e)==UIA_DocumentControlTypeId&&Visible(e))report(e,L"Document",true);
            if(!(Sidebar(e)&&Visible(e)&&Enabled(e)&&Type(e)==UIA_ButtonControlTypeId))continue;
            if(++rows>40){capped=true;break;}
            bool match=report(e,L"Sidebar row "+std::to_wstring(rows),true);
            auto descendantsOfRow=Scan(e,true,true);
            size_t count=0;
            for(auto& c:descendantsOfRow){
                if(++count>24||++descendants>250){capped=true;break;}
                if(!Visible(c))continue;
                // Child labels from UIA/MSAA can be exposed even when parent name is empty.
                if(report(c,L"  descendant",true))match=true;
            }
            if(match)candidates.push_back(e);
            if(capped)break;
        }
        log.line(L"Raw sidebar rows="+std::to_wstring(rows)+L"; inspected descendants="+std::to_wstring(descendants)+
            L"; title-bearing rows="+std::to_wstring(candidates.size())+(capped?L" (capped; no title invocation)":L""));
        if(candidates.size()!=1){
            std::vector<HWND> windows{window};for(auto& c:children)if(RendererClass(c.klass)&&windows.size()<3)windows.push_back(c.hwnd);
            for(auto hwnd:windows)if(auto a=RequestMsaa(hwnd,log)){
                VARIANT own;VariantInit(&own);own.vt=VT_I4;own.lVal=CHILDID_SELF;
                ProjectMsaaBudget budget;ProbeMsaaProject(a,own,0,budget,job,log);
                log.line(L"Direct MSAA nodes="+std::to_wstring(budget.nodes)+L"; title matches="+std::to_wstring(budget.matches)+
                    L"; Projects headers="+std::to_wstring(budget.projects)+(budget.capped?L" (capped)":L""));
            }
        }
        if(!invoke||capped||candidates.size()!=1||!Foreground())return ManualNavigationEvidence::None;
        auto candidate=candidates.front();
        // Require a fresh exact named expandable project, not a matched chat.
        auto freshFolder=[&](){
            return Unique(Scan(root,true,true),[&](auto& e){
                return Sidebar(e)&&Type(e)==UIA_ButtonControlTypeId&&exact(Name(e))&&ProjectExpanded(e).has_value();
            });
        };
        auto folder=freshFolder();
        Check(SameElement(folder,candidate),L"Project row identity changed; no click.");
        auto expanded=ProjectExpanded(folder);Check(expanded.has_value(),L"Project expansion state unavailable.");
        if(!*expanded){
            log.line(L"Expanding uniquely matched collapsed project (diagnostic only).");
            ClickSidebarDiagnostic(folder,[&](){auto e=freshFolder();Check(ProjectExpanded(e)==false,L"Project expansion changed during hover; no click.");return e;});std::this_thread::sleep_for(700ms);
            folder=freshFolder();
            Check(ProjectExpanded(folder)==true,L"Project did not expand; stopped without retry.");
        }
        log.line(L"Project is expanded; checking direct conversation scope.");
        auto conversation=FirstProjectConversation(folder);
        auto confirmFolder=freshFolder();
        Check(SameElement(folder,confirmFolder)&&ProjectExpanded(confirmFolder)==true&&
            SameElement(conversation,FirstProjectConversation(confirmFolder)),L"Project or first conversation changed before click.");
        auto target=Url(conversation);
        if(target&&wanted)Check(SameProject(*target,*wanted)&&!target->conversation.empty(),
            L"First row has conflicting scoped URL; no click.");
        log.line(L"Open target diagnostic: clicking first structurally associated row; no prompt, model change or Send.");
        const auto before=ReadNavigationEvidence(conversation,L"Before conversation click");
        const auto conversationName=Name(conversation);
        ClickSidebarDiagnostic(conversation,[&](){
            auto e=freshFolder();
            Check(SameElement(folder,e)&&ProjectExpanded(e)==true,L"Project scope changed during hover; no click.");
            auto first=FirstProjectConversation(e);
            if(auto u=Url(first);u&&wanted)Check(SameProject(*u,*wanted)&&!u->conversation.empty(),
                L"Refreshed row has conflicting scoped URL; no click.");
            return first;
        });
        std::this_thread::sleep_for(1000ms);
        Element afterRow;
        try{
            auto e=freshFolder();
            if(ProjectExpanded(e)==true){
                auto first=FirstProjectConversation(e);
                if(Name(first)==conversationName)afterRow=first;
            }
        }catch(const Failure& f){log.line(f.message);}
        if(!afterRow)log.line(L"Post-click target row unavailable or changed; selection evidence not available.");
        const auto after=ReadNavigationEvidence(afterRow,L"After conversation click");
        CompareNavigationEvidence(before,after);
        const auto beforeMatch=CompareDocumentTitle(before.documentName,conversationName);
        const auto afterMatch=CompareDocumentTitle(after.documentName,conversationName);
        const bool titleMatched=afterRow&&(afterMatch==DocumentTitleRelation::Exact||
            afterMatch==DocumentTitleRelation::Normalized||afterMatch==DocumentTitleRelation::AppSuffix);
        size_t titleRows=0;
        for(auto& e:Scan(root,true,true))if(Sidebar(e)&&Visible(e)&&Enabled(e)&&
            !HasExpansionState(e)&&DiagnosticTitleMatch(Name(e),conversationName))++titleRows;
        log.line(L"Selected first-row title compared with document: before="+std::wstring(TitleRelationLabel(beforeMatch))+
            L"; after="+TitleRelationLabel(afterMatch)+L"; visible matching sidebar rows="+std::to_wstring(titleRows)+
            L". Title evidence only; not canonical identity.");
        ProbeConversationLinkControls(afterRow);
        log.line(L"Post-conversation navigation control view (read-only).");Dump();
        const bool scoped=target&&wanted&&Current(*target);
        log.line(scoped?L"Scoped conversation URL verified after diagnostic click.":L"Conversation still not URL-verified; no submission authorised.");
        return scoped?ManualNavigationEvidence::ScopedUrl:titleMatched?ManualNavigationEvidence::TitleMatched:ManualNavigationEvidence::Clicked;
    }
    ChatUrl ResolveTarget(const Job& job){
        if(job.projectUrl.empty()&&!job.latest){
            auto target=ParseUrl(job.chatUrl);
            Check(target&&!target->conversation.empty(),L"Invalid direct conversation URL.");
            log.line(L"Resolving direct conversation by exact accessible URL; no project URL required.");
            Navigate(*target);
            Check(Current(*target),L"Cannot verify current direct conversation URL.");
            return *target;
        }
        const auto project=ProjectPage(job.projectUrl);
        Check(project.has_value(),L"Invalid project URL.");
        log.line(job.latest?L"Resolving latest displayed project conversation.":L"Resolving explicit project conversation.");
        auto target=job.latest?Latest(*project):*ParseUrl(job.chatUrl);
        Check(SameProject(*project,target)&&!target.conversation.empty(),L"App route requires an explicitly project-scoped conversation URL.");
        Navigate(target);
        Check(Current(target),L"Cannot verify current scoped conversation.");
        log.line(L"Verified scoped document identity.");
        return target;
    }
    // Project-name ambiguity is checked globally, including offscreen rows.
    // Conversation-name ambiguity is checked in the verified project scope.
    std::vector<Element> NamedSidebarRows(std::wstring_view name){
        std::vector<Element> matches;
        for(auto& e:Scan(root,true,true)){
            const auto type=Type(e);
            if(Sidebar(e)&&(type==UIA_ButtonControlTypeId||type==UIA_HyperlinkControlTypeId||type==UIA_TreeItemControlTypeId)&&
                DiagnosticTitleMatch(Name(e),name)&&
                !std::any_of(matches.begin(),matches.end(),[&](const auto& prior){return SameElement(prior,e);}))matches.push_back(e);
        }
        return matches;
    }
    Element StructuralFolder(std::wstring_view name){
        auto matches=NamedSidebarRows(name);
        Check(matches.size()==1,L"Structural Latest: project title missing or ambiguous; stopped.");
        auto folder=matches.front();
        Check(Name(folder)==name&&Type(folder)==UIA_ButtonControlTypeId&&Visible(folder)&&Enabled(folder)&&
            ProjectExpanded(folder).has_value(),L"Structural Latest: exact actionable expandable project not verified.");
        return folder;
    }
    void VerifyStructuralRow(const JobTarget& target,const Element& folder,const Element& row){
        Check(folder&&row&&SameElement(folder,target.folder)&&SameElement(row,target.row)&&
            ProjectExpanded(folder)==true&&Name(row)==target.conversationName,
            L"Structural Latest: project or first conversation changed; stopped.");
        // The exact, globally unique project anchors the search. A Recents
        // alias or same-titled chat in another project is not a second row
        // within this isolated project container. All exposed distinct rows
        // within the container (including offscreen) still count.
        std::vector<Element> scopedRows;
        auto first=FirstProjectConversation(folder,&scopedRows);
        Check(SameElement(first,row),L"Structural Latest: first conversation changed during scoped verification; stopped.");
        std::vector<std::wstring> scopedTitles;scopedTitles.reserve(scopedRows.size());
        bool matchedRow=false;
        for(auto& e:scopedRows){
            auto title=Name(e);
            if(DiagnosticTitleMatch(title,target.conversationName)&&SameElement(e,row))matchedRow=true;
            scopedTitles.push_back(std::move(title));
        }
        const auto matches=CountScopedConversationTitleMatches(scopedTitles,target.conversationName);
        log.line(L"Structural Latest: isolated project conversation rows="+std::to_wstring(scopedRows.size())+
            L"; distinct matching title rows="+std::to_wstring(matches)+L"; first row identity matched="+std::to_wstring(matchedRow));
        Check(matches==1&&matchedRow,L"Structural Latest: conversation title missing or ambiguous within verified project; stopped.");
        // If canonical evidence appears, do not silently downgrade it to a
        // title. Resolve the job again using the canonical route next time.
        Check(!Url(folder)&&!Url(row),L"Structural Latest: canonical navigation evidence appeared; stopped without downgrade.");
    }
    // Only visible real conversation rows; never folders, menus, or title
    // guesses. No scrolling or expanding unnamed projects in this fallback.
    std::vector<Element> DirectRows(){
        std::vector<Element> rows;
        for(auto& e:Scan(root,true,true)){
            const auto t=Type(e);
            if(!Visible(e)||!Enabled(e)||!HasClassToken(Class(e),L"sidebar-item")||
                Class(e).find(L"group/folder-row")!=std::wstring::npos||
                HasExpansionState(e)||Name(e).empty()||
                (t!=UIA_ButtonControlTypeId&&t!=UIA_HyperlinkControlTypeId&&t!=UIA_TreeItemControlTypeId))continue;
            if(std::none_of(rows.begin(),rows.end(),[&](const auto& r){return SameElement(r,e);}))rows.push_back(e);
        }
        return rows;
    }
    Element FreshDirectRow(const Element& row){
        for(auto& e:DirectRows())if(SameElement(row,e))return e;
        throw Failure{L"Copy link: conversation row identity changed; stopped."};
    }
    std::vector<Element> VisibleCopyCommands(){
        std::vector<Element> result;
        for(auto& e:Scan(root,true,true))if(Visible(e)&&Enabled(e)&&
            Type(e)==UIA_MenuItemControlTypeId&&CopyConversationLinkLabel(Name(e))&&
            std::none_of(result.begin(),result.end(),[&](const auto& old){return SameElement(old,e);}))result.push_back(e);
        return result;
    }
    bool ClipboardOwnerIsApp(HWND owner){
        if(!owner)return false;
        DWORD pid=0,app=0;GetWindowThreadProcessId(owner,&pid);GetWindowThreadProcessId(window,&app);
        if(pid&&pid==app)return true;
        for(auto& child:children){
            DWORD childPid=0;GetWindowThreadProcessId(child.hwnd,&childPid);
            if(pid&&pid==childPid)return true;
        }
        return false;
    }
    std::wstring CopyDirectRowLink(const Element& row){
        Check(GetForegroundWindow()==window&&VisibleCopyCommands().empty(),
            L"Copy link: exact foreground and closed conversation menu required.");
        ClipboardSnapshot clipboard;clipboard.Capture(log);
        auto originalName=Name(row);
        ClickSidebarDiagnostic(row,[&](){
            auto fresh=FreshDirectRow(row);
            Check(Name(fresh)==originalName,L"Copy link: row changed before context click.");
            return fresh;
        },true);
        std::vector<Element> commands;
        const auto menuDeadline=std::chrono::steady_clock::now()+1500ms;
        do{
            std::this_thread::sleep_for(100ms);
            Check(GetForegroundWindow()==window,L"Copy link: foreground lost after context click.");
            commands=VisibleCopyCommands();
            if(!commands.empty())break;
        }while(std::chrono::steady_clock::now()<menuDeadline);
        log.line(L"Copy link: newly visible exact menu commands="+std::to_wstring(commands.size()));
        Check(commands.size()==1,L"Copy link menu command missing or ambiguous; no command invoked.");
        auto command=commands.front();
        auto invoke=Pattern<IUIAutomationInvokePattern>(command,UIA_InvokePatternId);
        auto current=VisibleCopyCommands();
        Check(invoke&&current.size()==1&&SameElement(current.front(),command)&&
            Name(FreshDirectRow(row))==originalName&&GetForegroundWindow()==window&&
            GetClipboardSequenceNumber()==clipboard.sequence,
            L"Copy link: menu, row or clipboard changed; no command invoked.");
        // The one exact Copy link command is the only menu action allowed.
        const auto hr=invoke->Invoke();
        const auto deadline=std::chrono::steady_clock::now()+2s;
        DWORD seq=clipboard.sequence;
        do{
            std::this_thread::sleep_for(50ms);
            seq=GetClipboardSequenceNumber();
            if(seq!=clipboard.sequence)break;
        }while(std::chrono::steady_clock::now()<deadline);
        Check(seq!=clipboard.sequence,L"Copy link did not produce fresh clipboard data; no target verified.");
        auto owner=GetClipboardOwner();
        Check(ClipboardOwnerIsApp(owner),L"Clipboard update not owned by ChatGPT; newer data left intact.");
        auto copied=clipboard.ReadAndRestore(seq,owner);
        log.line(L"Copy link: prior supported clipboard formats restored.");
        Check(SUCCEEDED(hr)&&copied.has_value()&&GetForegroundWindow()==window,
            L"Copy link action or fresh Unicode text unavailable; no target verified.");
        Check(VisibleCopyCommands().empty(),L"Copy link menu did not close; no navigation.");
        return *copied;
    }
    bool CurrentCopiedTarget(const JobTarget& target){
        Check(target.copied&&target.row&&target.document&&GetForegroundWindow()==window,
            L"Copy link: exact foreground or job-local target evidence missing.");
        auto row=FreshDirectRow(target.row);
        auto now=ReadNavigationEvidence(row,L"Copy link active conversation revalidation");
        Check(Name(row)==target.conversationName&&now.documents==1&&now.document&&
            SameElement(now.document,target.document)&&
            CompareDocumentTitle(now.documentName,target.conversationName)==DocumentTitleRelation::Exact,
            L"Copy link: active document or exact row title changed; stopped.");
        if(now.url)Check(SameTarget(*now.url,*target.copied),L"Copy link: conflicting document URL; stopped.");
        if(auto u=Url(row))Check(SameTarget(*u,*target.copied),L"Copy link: conflicting row URL; stopped.");
        Check(PositiveConversationSelection(now.selected,now.legacySelected),
            L"Copy link: matching row is not positively selected; active conversation unverified.");
        for(auto& other:DirectRows())if(!SameElement(other,row)){
            if(auto p=Pattern<IUIAutomationSelectionItemPattern>(other,UIA_SelectionItemPatternId)){
                BOOL selected=FALSE;
                Check(FAILED(p->get_CurrentIsSelected(&selected))||!selected,L"Copy link: another conversation row is selected.");
            }
            if(auto state=LegacyState(other))Check(!(*state&STATE_SYSTEM_SELECTED),L"Copy link: another legacy row is selected.");
        }
        return GetForegroundWindow()==window;
    }
    JobTarget ResolveCopiedTarget(const ChatUrl& wanted){
        Check(ConversationUuid(wanted.conversation),L"Copy link fallback requires a conversation UUID.");
        auto rows=DirectRows();
        log.line(L"Copy link fallback: visible candidate rows="+std::to_wstring(rows.size()));
        Check(!rows.empty()&&rows.size()<=24,L"Copy link: no visible rows or more than 24 candidates; open the target project and retry manually.");
        for(auto& original:rows){
            auto row=FreshDirectRow(original);
            // A non-matching accessible URL is not eligible for Copy link.
            if(Url(row))continue;
            auto copied=CopyDirectRowLink(row);
            auto parsed=ParseUrl(copied);
            Check(parsed&&ConversationUuid(parsed->conversation),L"Copy link did not return a valid conversation UUID.");
            const bool matched=CopiedConversationMatches(wanted,copied);
            log.line(matched?L"Copy link: exact requested conversation UUID and required scope matched.":L"Copy link: candidate UUID or scope did not match.");
            if(!matched)continue;
            JobTarget target;target.copied=wanted;target.row=row;target.conversationName=Name(row);
            auto before=ReadNavigationEvidence(row,L"Copy link before navigation");
            const bool already=before.documents==1&&before.document&&
                CompareDocumentTitle(before.documentName,target.conversationName)==DocumentTitleRelation::Exact&&
                PositiveConversationSelection(before.selected,before.legacySelected);
            if(!already){
                ClickSidebarDiagnostic(row,[&](){
                    auto fresh=FreshDirectRow(row);
                    Check(Name(fresh)==target.conversationName,L"Copy link: matched row changed before navigation.");
                    return fresh;
                });
            }
            const auto deadline=std::chrono::steady_clock::now()+8s;
            do{
                std::this_thread::sleep_for(250ms);
                Check(GetForegroundWindow()==window,L"Copy link: foreground lost during navigation.");
                auto now=ReadNavigationEvidence(FreshDirectRow(row),L"Copy link waiting for selected destination");
                if(now.documents==1&&now.document&&
                    CompareDocumentTitle(now.documentName,target.conversationName)==DocumentTitleRelation::Exact){
                    if(now.url)Check(SameTarget(*now.url,wanted),L"Copy link: conflicting destination URL.");
                    if(PositiveConversationSelection(now.selected,now.legacySelected)){
                        target.document=now.document;
                        Check(CurrentCopiedTarget(target),L"Copy link: active target not stable.");
                        RecheckCopiedLink(target);
                        return target;
                    }
                }
            }while(std::chrono::steady_clock::now()<deadline);
            throw Failure{L"Copy link UUID matched but selected active document cannot be verified; no submission."};
        }
        throw Failure{L"No visible conversation Copy link matched the requested UUID and scope. Open the target project/conversation and retry manually."};
    }
    void RecheckCopiedLink(const JobTarget& target){
        if(!target.copied)return;
        Check(CurrentCopiedTarget(target),L"Copy link: active target changed before UUID recheck.");
        auto copied=CopyDirectRowLink(FreshDirectRow(target.row));
        Check(CopiedConversationMatches(*target.copied,copied)&&CurrentCopiedTarget(target),
            L"Copy link: active UUID recheck failed; no submission.");
        log.line(L"Copy link: active conversation UUID reverified.");
    }
    bool CurrentJobTarget(const JobTarget& target){
        if(target.canonical)return Current(*target.canonical);
        if(target.copied)return CurrentCopiedTarget(target);
        Check(GetForegroundWindow()==window&&target.folder&&target.row&&target.document&&
            !target.projectName.empty()&&!target.conversationName.empty(),L"Structural Latest: target or exact foreground unavailable.");
        auto folder=StructuralFolder(target.projectName);
        Check(ProjectExpanded(folder)==true,L"Structural Latest: project is no longer expanded.");
        auto row=FirstProjectConversation(folder);
        VerifyStructuralRow(target,folder,row);
        auto now=ReadNavigationEvidence(row,L"Structural Latest revalidation");
        Check(now.documents==1&&now.document&&SameElement(now.document,target.document)&&
            CompareDocumentTitle(now.documentName,target.conversationName)==DocumentTitleRelation::Exact&&
            !now.url&&GetForegroundWindow()==window,L"Structural Latest: document changed, ambiguous or URL appeared; stopped.");
        log.line(L"Structural Latest verified: same exact project, first row and destination document. No canonical URL claim.");
        return true;
    }
    JobTarget ResolveJobTarget(const Job& job){
        if(!job.latest&&job.projectUrl.empty()){
            auto wanted=ParseUrl(job.chatUrl);
            Check(wanted&&!wanted->conversation.empty(),L"Invalid direct conversation URL.");
            log.line(L"Resolving direct conversation by exact accessible URL; no project URL required.");
            if(Navigate(*wanted,true)){
                Check(Current(*wanted),L"Cannot verify current direct conversation URL.");
                JobTarget result;result.canonical=*wanted;return result;
            }
            return ResolveCopiedTarget(*wanted);
        }
        const auto project=ProjectPage(job.projectUrl);
        Check(project.has_value(),L"Invalid project URL.");
        // Specific conversations and legacy jobs without an exact remote
        // project name retain the strict canonical resolver. A scoped route
        // exposed for this project also takes precedence; never fall back
        // after a canonical identity error.
        auto canonical=[&](){JobTarget result;result.canonical=ResolveTarget(job);return result;};
        if(!job.latest||job.chatgptProjectName.empty())return canonical();
        auto hasScopedRoute=[&](){
            auto nodes=Scan(root,true,true);nodes.insert(nodes.begin(),root);
            for(auto& e:nodes)if(Visible(e)&&(Sidebar(e)||Type(e)==UIA_DocumentControlTypeId||Type(e)==UIA_HyperlinkControlTypeId))
                if(auto u=Url(e);u&&SameProject(*u,*project))return true;
            return false;
        };
        if(hasScopedRoute())return canonical();
        Check(GetForegroundWindow()==window,L"Structural Latest: exact ChatGPT foreground required.");
        if(NamedSidebarRows(job.chatgptProjectName).empty()){
            OpenSidebarIfClosed();
            if(NamedSidebarRows(job.chatgptProjectName).empty()){
                if(ExpandProjects())std::this_thread::sleep_for(500ms);
            }
        }
        if(hasScopedRoute())return canonical();
        JobTarget result;result.projectName=job.chatgptProjectName;
        auto folder=StructuralFolder(result.projectName);
        Check(!Url(folder),L"Structural Latest: project row exposes conflicting canonical URL; stopped.");
        if(ProjectExpanded(folder)==false){
            log.line(L"Structural Latest: expanding exact uniquely matched collapsed project.");
            ClickSidebarDiagnostic(folder,[&](){auto e=StructuralFolder(result.projectName);Check(ProjectExpanded(e)==false&&!Url(e),L"Structural Latest: project expansion changed; no click.");return e;});
            std::this_thread::sleep_for(700ms);
            folder=StructuralFolder(result.projectName);
            Check(ProjectExpanded(folder)==true,L"Structural Latest: project did not expand; stopped without retry.");
        }
        if(hasScopedRoute())return canonical();
        result.folder=folder;result.row=FirstProjectConversation(folder);result.conversationName=Name(result.row);
        VerifyStructuralRow(result,StructuralFolder(result.projectName),result.row);
        auto before=ReadNavigationEvidence(result.row,L"Structural Latest before click");
        Check(before.documents==1&&before.document&&!before.documentName.empty(),L"Structural Latest: source document unavailable; stopped.");
        // If the source already has the same title, require positive selection
        // evidence; otherwise a click on an identically named document could
        // be indistinguishable from failed navigation (e.g. hidden duplicate).
        const bool positiveSelection=before.selected==true||before.legacySelected==true;
        Check(StructuralLatestTitleEvidence(before.documentName,result.conversationName,result.conversationName,positiveSelection),
            L"Structural Latest: destination already has matching title but selection is not proven; start from a different conversation.");
        log.line(L"Structural Latest: clicking first verified conversation; no settings or draft yet.");
        ClickSidebarDiagnostic(result.row,[&](){auto f=StructuralFolder(result.projectName);auto r=FirstProjectConversation(f);VerifyStructuralRow(result,f,r);return r;});
        // Read-only settle window: never click again, accept a fuzzy title,
        // or fall back after canonical evidence. Recheck identity each sample.
        const auto deadline=std::chrono::steady_clock::now()+8s;
        NavigationEvidence after;
        do {
            std::this_thread::sleep_for(250ms);
            Check(GetForegroundWindow()==window,L"Structural Latest: foreground lost while awaiting destination.");
            auto refreshedFolder=StructuralFolder(result.projectName);
            auto refreshedRow=FirstProjectConversation(refreshedFolder);
            VerifyStructuralRow(result,refreshedFolder,refreshedRow);
            after=ReadNavigationEvidence(refreshedRow,L"Structural Latest waiting for destination");
            Check(!after.url,L"Structural Latest: destination canonical URL appeared; stopped without downgrade.");
            const auto relation=CompareDocumentTitle(after.documentName,result.conversationName);
            log.line(L"Structural Latest: destination title relation="+std::wstring(TitleRelationLabel(relation)));
            if(after.documents==1&&after.document&&
                StructuralLatestTitleEvidence(before.documentName,after.documentName,result.conversationName,positiveSelection))break;
        }while(std::chrono::steady_clock::now()<deadline);
        CompareNavigationEvidence(before,after);
        Check(after.documents==1&&after.document,L"Structural Latest: destination document missing or ambiguous after settle timeout.");
        Check(StructuralLatestTitleEvidence(before.documentName,after.documentName,result.conversationName,positiveSelection),
            L"Structural Latest: exact destination title not verified after settle timeout.");
        result.document=after.document;
        Check(CurrentJobTarget(result),L"Structural Latest: initial proof not stable.");
        log.line(L"Resolved native Latest using exact structural evidence, not canonical URL.");
        return result;
    }
    // Scope text evidence to a single explicitly labelled user turn. The
    // immediate raw parent may contain only the heading; allow a few enclosing
    // wrappers, stopping before main content or any other turn/editor.
    bool TurnHeading(const Element& e){
        if(Type(e)!=UIA_TextControlTypeId)return false;
        VARIANT v;VariantInit(&v);
        HRESULT hr=e->GetCurrentPropertyValue(UIA_HeadingLevelPropertyId,&v);
        bool heading=SUCCEEDED(hr)&&v.vt==VT_I4&&v.lVal>=HeadingLevel1&&v.lVal<=HeadingLevel9;
        VariantClear(&v);return heading;
    }
    std::optional<size_t> MatchingUserTurns(std::wstring_view prompt){
        try{
            auto main=MainContent();
            ComPtr<IUIAutomationTreeWalker> walker;
            Check(SUCCEEDED(automation->get_RawViewWalker(walker.GetAddressOf()))&&walker,L"Submission: raw walker unavailable.");
            auto nodes=Scan(main,true,true);
            size_t headings=0,matches=0,exactMatches=0,whitespaceMatches=0,fragmentMatches=0;
            const auto expected=NormalizeSubmissionText(prompt);
            for(auto& e:nodes){
                if(Type(e)!=UIA_TextControlTypeId||Name(e)!=L"You said:"||!TurnHeading(e))continue;
                ++headings;
                Element scope=e;
                for(int depth=1;depth<=3;++depth){
                    Element parent;
                    Check(SUCCEEDED(walker->GetParentElement(scope.Get(),parent.GetAddressOf()))&&parent,L"Submission: user turn parent unavailable.");
                    if(SameElement(parent,main)||SameElement(parent,root))break;
                    scope=parent;
                    if(Type(scope)==UIA_DocumentControlTypeId||Type(scope)==UIA_EditControlTypeId)break;
                    auto scopeChildren=Scan(scope,true,true);
                    size_t roles=0,candidates=0,nearestLength=0,nearestNormalized=0;
                    size_t nearestDelta=static_cast<size_t>(-1);
                    bool ownHeading=false,unsafe=false;
                    SubmissionTextMatch best=SubmissionTextMatch::None;
                    std::wstring joined;
                    for(auto& child:scopeChildren){
                        auto type=Type(child);
                        if(type==UIA_EditControlTypeId||type==UIA_DocumentControlTypeId){unsafe=true;break;}
                        if(type!=UIA_TextControlTypeId)continue;
                        auto label=Name(child);
                        if((label==L"You said:"||label==L"ChatGPT said:")&&TurnHeading(child)){
                            ++roles;ownHeading|=SameElement(child,e);continue;
                        }
                        auto normalized=NormalizeSubmissionText(label);
                        if(normalized.empty())continue;
                        ++candidates;
                        const auto delta=normalized.size()>expected.size()?normalized.size()-expected.size():expected.size()-normalized.size();
                        if(delta<nearestDelta){nearestDelta=delta;nearestLength=label.size();nearestNormalized=normalized.size();}
                        auto match=CompareSubmissionText(prompt,label);
                        if(match==SubmissionTextMatch::Exact||best==SubmissionTextMatch::None)best=match;
                        // A complete concatenation only, with word boundaries.
                        // Nested duplicate labels or extra static text cause a
                        // conservative non-match rather than substring matching.
                        if(!joined.empty())joined+=L' ';
                        joined+=normalized;
                    }
                    if(unsafe||roles!=1||!ownHeading)break;
                    log.line(L"Submission: user heading="+std::to_wstring(headings)+
                        L"; scope depth="+std::to_wstring(depth)+L"; text candidates="+std::to_wstring(candidates)+
                        L"; expected raw/normalised="+std::to_wstring(prompt.size())+L"/"+std::to_wstring(expected.size())+
                        L"; closest raw/normalised="+std::to_wstring(nearestLength)+L"/"+std::to_wstring(nearestNormalized)+
                        L"; combined normalised="+std::to_wstring(joined.size()));
                    if(best==SubmissionTextMatch::Exact){++matches;++exactMatches;break;}
                    if(best==SubmissionTextMatch::Whitespace){++matches;++whitespaceMatches;break;}
                    if(candidates>1&&!expected.empty()&&joined==expected){++matches;++fragmentMatches;break;}
                }
            }
            log.line(L"Submission: explicit user headings="+std::to_wstring(headings)+L"; matching user turns="+std::to_wstring(matches)+
                L"; exact="+std::to_wstring(exactMatches)+L"; whitespace="+std::to_wstring(whitespaceMatches)+
                L"; combined fragments="+std::to_wstring(fragmentMatches));
            return matches;
        }catch(const Failure& f){log.line(f.message);return {};}
    }
    SubmissionEvidence ReadSubmissionEvidence(const JobTarget& target,const Element& original,
                                               std::wstring_view prompt,bool after){
        SubmissionEvidence result;
        if(!Foreground()||!CurrentJobTarget(target))return result;
        result.targetVerified=true;
        // Read only. Never set focus, edit the composer, or press controls here.
        try{
            size_t stops=0;
            for(auto& e:Scan(root))if(Visible(e)&&Enabled(e)&&Type(e)==UIA_ButtonControlTypeId){
                auto label=Name(e);
                if(label==L"Stop generating"||label==L"Stop streaming"||label==L"Stop response")++stops;
            }
            result.stopControls=stops;
            log.line(L"Submission: visible enabled generation-stop controls="+std::to_wstring(stops));
        }catch(const Failure& f){log.line(f.message);}
        result.matchingUserTurns=MatchingUserTurns(prompt);
        if(after){
            if(auto edit=DiagnosticComposerOnce(original,false)){
                auto reads=ReadComposer(edit,log,L"submission readback");
                result.composerEmpty=reads.value&&reads.legacy&&reads.text&&reads.Is(L"");
            }
        }
        // Sample the same target again after the read-only scan.
        result.targetVerified=Foreground()&&CurrentJobTarget(target);
        log.line(L"Submission: target verified="+std::to_wstring(result.targetVerified)+
                 L"; composer empty="+std::to_wstring(result.composerEmpty));
        return result;
    }
    bool VerifySubmission(const JobTarget& target,const Element& original,std::wstring_view prompt,
                          const SubmissionEvidence& before){
        if(!before.targetVerified)return false;
        const auto deadline=std::chrono::steady_clock::now()+10s;
        for(int sample=0;sample<5&&std::chrono::steady_clock::now()<deadline;++sample){
            std::this_thread::sleep_for(250ms);
            auto now=ReadSubmissionEvidence(target,original,prompt,true);
            if(!now.targetVerified)return false;
            if(SubmissionConfirmed(before,now)){
                log.line(L"Submission verified by empty composer and new user-turn or active generation evidence. Response completion not monitored.");
                return true;
            }
        }
        log.line(L"Submission evidence incomplete; no retry.");
        return false;
    }
    void DiscoverModels(){
        log.line(L"*** Model discovery. No prompt insertion or Send.");
        auto initialMenu=WaitForModelPopup();
        auto editor=WaitDiagnosticComposer({},L"model discovery");
        auto originalLabels=PickerLabels();
        auto startRange=ReadEffortRange(initialMenu);
        auto top=ReadModelOptions(OpenTopModelList(editor),false,true);
        std::vector<ModelOption> older;
        bool olderRead=false,complete=true,restored=false;
        auto readOlder=[&](){
            older=ReadModelOptions(OpenOlderModelList(editor),true,true);olderRead=true;
            if(older.empty()){complete=false;log.line(L"No older model radio options exposed.");}
        };
        // If a top model is selected, do not enter the Older submenu until
        // main model testing is finished. This avoids the previous blocker.
        auto topSelected=std::count_if(top.begin(),top.end(),[](auto& x){return x.selected;});
        if(topSelected==0)readOlder();
        std::vector<ModelOption> known=top;
        known.insert(known.end(),older.begin(),older.end());
        Check(std::count_if(known.begin(),known.end(),[](auto& x){return x.selected;})==1,L"Original model selection not uniquely known; no model changes.");
        ModelOption original=*std::find_if(known.begin(),known.end(),[](auto& x){return x.selected;});
        Check(original.enabled,L"Original model cannot be restored via Invoke; no model changes.");
        log.line(L"Original model: "+original.name);
        auto sweep=[&](const std::vector<ModelOption>& models){
            for(const auto& model:models){
                if(!model.enabled){complete=false;continue;}
                log.line(L"*** Discovering "+model.name);
                if(model.name==original.name&&!startRange){
                    log.line(L"Original model effort already inspected; no writable range exposed.");
                    complete=false;continue;
                }
                SelectDiagnosticModel(editor,model);
                auto range=ReadEffortRange(FreshEffortMenu(editor));PickerLabels();
                if(!range){complete=false;continue;}
                for(double v:range->positions)SetDiagnosticEffort(editor,*range,v);
                SetDiagnosticEffort(editor,*range,range->current);
            }
        };
        try{
            sweep(top);
            if(!olderRead)readOlder();
            sweep(older);
        }catch(const Failure& f){complete=false;log.line(f.message);log.line(L"Model/effort sweep stopped; attempting original selection restoration.");}
        try{
            SelectDiagnosticModel(editor,original);
            if(startRange){
                auto endRange=ReadEffortRange(FreshEffortMenu(editor));
                Check(endRange&&startRange->lo==endRange->lo&&startRange->hi==endRange->hi&&startRange->step==endRange->step,
                    L"Original effort range cannot be restored.");
                SetDiagnosticEffort(editor,*endRange,startRange->current);
            }
            auto endLabels=PickerLabels();
            restored=!originalLabels.empty()&&originalLabels==endLabels;
            log.line(restored?L"Original selected model and picker labels restored.":L"Original model selection checked; original effort not fully verified.");
        }catch(const Failure& f){log.line(f.message);log.line(L"Restoration incomplete; inspect ChatGPT settings manually.");}
        log.line(L"No Send attempted.");
        Check(complete&&restored,L"Discovery incomplete or restoration not fully verified; inspect log and settings manually.");
    }
    void TestComposer(){
        try{TestComposerCore();}catch(const Failure& f){
            log.line(f.message);log.line(L"*** Composer failure: fresh privacy-filtered control tree (read-only).");
            try{Dump();}catch(const Failure& dumpFailure){log.line(dumpFailure.message);}
            throw;
        }
    }
    void TestComposerCore(){
        static const std::wstring sample=L"Scheduler diagnostic draft (not submitted)";
        auto edit=WaitDiagnosticComposer({},L"initial");
        auto initial=ReadComposer(edit,log,L"initial");
        log.line(initial.Is(sample)?L"Initial text matches fixed diagnostic sample; left untouched.":L"Initial text does not verifiably match diagnostic sample.");
        bool sendDisabled=DiagnosticSendState(false);
        Check(initial.Is(L"")&&sendDisabled,L"Composer not verifiably empty; no diagnostic draft inserted.");
        auto current=WaitDiagnosticComposer(edit,L"before insertion");
        Check(SameElement(edit,current)&&ReadComposer(current,log,L"before insertion").Is(L"")&&DiagnosticSendState(false),
            L"Composer changed before insertion; no diagnostic draft inserted.");
        HRESULT setHr=DiagnosticSetValue(current,sample,log);
        std::this_thread::sleep_for(350ms);
        ProbeOriginal(edit,L"retained reference after insertion",sample);
        auto after=WaitDiagnosticComposer(edit,L"after insertion");
        Check(SameElement(edit,after),L"Composer changed: inspect any diagnostic draft manually.");
        auto readback=ReadComposer(after,log,L"after insertion");
        if(readback.Is(L""))throw Failure{L"UIA insertion not observed; composer remains empty. No keyboard input attempted."};
        Check(readback.Is(sample),L"Unexpected composer value; not overwritten; inspect draft manually.");
        log.line(L"Exact diagnostic draft readback verified.");
        bool sendEnabled=false;
        try{sendEnabled=DiagnosticSendState(true);}catch(const Failure& f){log.line(f.message);}
        // Restore only the original verified editor with exact test content.
        current=WaitDiagnosticComposer(edit,L"before cleanup");
        Check(SameElement(edit,current)&&ReadComposer(current,log,L"before cleanup").Is(sample),
            L"Draft changed during test; not overwritten. Inspect draft manually.");
        HRESULT clearHr=DiagnosticSetValue(current,L"",log);
        std::this_thread::sleep_for(350ms);
        ProbeOriginal(edit,L"retained reference after cleanup",L"");
        auto restored=WaitDiagnosticComposer(edit,L"after cleanup");
        Check(SameElement(edit,restored)&&ReadComposer(restored,log,L"after cleanup").Is(L"")&&DiagnosticSendState(false),
            L"Could not verify restored empty editor; inspect draft manually.");
        log.line(L"Empty composer restored. No Send attempted.");
        Check(SUCCEEDED(setHr)&&SUCCEEDED(clearHr)&&sendEnabled,L"Draft restored but provider status or Send state not verified.");
    }

};
}
bool InspectDesktopApp(std::wstring& message,bool menus,bool composer,bool delayed,bool models,bool power){
    try{
        Apartment a;Check(SUCCEEDED(a.hr),L"COM initialization failed.");
        Log log(power?L"DesktopAppSliderDiagnostic.txt":models?L"DesktopAppModelDiscovery.txt":delayed?L"DesktopAppForegroundDiagnostic.txt":composer?L"DesktopAppComposerDiagnostic.txt":menus?L"DesktopAppMenuDiagnostic.txt":L"DesktopAppDiagnostic.txt");Check(log.out.good(),L"Cannot open diagnostic file.");
        bool ok=true;try{
            Check(static_cast<int>(menus)+static_cast<int>(composer)+static_cast<int>(delayed)+static_cast<int>(models)+static_cast<int>(power)<=1,L"Conflicting diagnostic modes.");
            if(delayed){
                log.line(L"Waiting five seconds for foreground menu inspection.");std::this_thread::sleep_for(5s);
            }
            Desktop d(log);
            if(power){d.TestSlider();}
            else if(models){d.DiscoverModels();}
            else if(delayed){
                auto fg=GetForegroundWindow();
                bool foreground=fg&&(fg==d.window||GetAncestor(fg,GA_ROOTOWNER)==d.window);
                log.line(foreground?L"ChatGPT is foreground at capture.":L"ChatGPT is not foreground at capture; menu may be closed.");
                log.line(L"*** Foreground control view (read-only).");d.Dump(false,true);
                log.line(L"*** Foreground raw view (read-only).");d.Dump(true,true);
                if(foreground)d.ProbeConversationLinkControls();
            }else{d.Dump();if(menus)d.InspectMenus();if(composer)d.TestComposer();}
            message=power?L"Slider popup diagnostic completed; nothing sent. See log for slider availability.\n":models?L"Model discovery completed; original settings restored, nothing sent.\n":delayed?L"Foreground inspection complete; no controls changed.\n":composer?L"Composer test completed; empty draft restored, nothing sent.\n":menus?L"Menu inspection completed; dismiss open menus manually.\n":L"Read-only UIA inspection completed.\n"; }
        catch(const Failure& f){ok=false;log.line(f.message);message=f.message;message+=L"\n";}
        message+=log.path.wstring();return ok;
    }catch(...){message=L"Could not produce UI Automation diagnostic.";return false;}
}
bool VerifyDesktopTarget(const Job& job,std::wstring& message){
    try{
        Apartment a;Check(SUCCEEDED(a.hr),L"COM initialization failed.");
        Log log(L"DesktopAppTargetDiagnostic.txt");Check(log.out.good(),L"Cannot open target diagnostic.");
        bool ok=false;
        try{
            Check(ValidJob(job),L"Invalid project, conversation or task.");
            Desktop d(log);d.BringForeground(true);d.Dump();
            Desktop::JobTarget target;
            try{target=d.ResolveJobTarget(job);}
            catch(const Failure& original){
                if(job.latest){try{d.ProbeProjectTitle(job,false);}catch(const Failure& probe){log.line(probe.message);}}
                throw original;
            }
            auto edit=d.WaitDiagnosticComposer({},L"target only");
            Check(d.CurrentJobTarget(target)&&d.Foreground()&&edit,L"Conversation or composer not verified.");
            message=target.copied?L"Verified Copy link UUID, selected conversation and composer. No model change, prompt or Send.":target.canonical?L"Verified exact conversation URL and composer. No model change, prompt or Send.":
                L"Verified native Latest structure, exact document title and composer (not canonical URL). No model change, prompt or Send.";
            ok=true;
        }catch(const Failure& f){log.line(f.message);message=f.message;}
        message+=L"\n"+log.path.wstring();return ok;
    }catch(...){message=L"Could not run target diagnostic. Nothing sent.";return false;}
}
Result RunDesktopJob(const Job& job){
    bool attempted=false;
    try{
        Apartment a;Check(SUCCEEDED(a.hr),L"COM initialization failed.");
        Log log(L"DesktopAppJobDiagnostic.txt");Check(log.out.good(),L"Cannot open diagnostic file.");
        try{
            Check(ValidJob(job),L"Invalid project, conversation or task.");
            auto wanted=DefaultSliderTask(job.task.model,job.task.effort);
            Check(wanted.has_value(),L"Task model/reasoning is not one of the five supported Default slider positions.");
            Desktop d(log);d.BringForeground(false);d.Dump();
            Desktop::JobTarget target;
            try{target=d.ResolveJobTarget(job);}
            catch(const Failure& original){
                // Collect the same bounded diagnostic after failure, but do not
                // invoke a title candidate, alter settings, or retry the job.
                if(job.latest||!job.projectUrl.empty()){try{d.ProbeProjectTitle(job,false);}catch(const Failure& probe){log.line(probe.message);}}
                throw original;
            }
            auto edit=d.WaitDiagnosticComposer({},L"scheduled target");
            Check(d.CurrentJobTarget(target)&&d.Foreground()&&ReadComposer(edit,log,L"scheduled initial").Is(L"")&&d.DiagnosticSendState(false),
                L"Target or empty app composer not verified; no settings or draft changed.");
            auto labels=d.ClosedDefaultLabels(edit);
            d.MoveDefaultSlider(edit,labels,*wanted,&target);
            auto current=d.WaitDiagnosticComposer(edit,L"scheduled before insertion");
            Check(d.SelectedDefaultSlider(current,*wanted)&&d.CurrentJobTarget(target)&&d.Foreground()&&
                ReadComposer(current,log,L"scheduled before insertion").Is(L"")&&d.DiagnosticSendState(false),
                L"Target, mode or empty app composer not verified; no draft changed.");
            SetComposerValue(current,job.task.prompt);
            std::this_thread::sleep_for(350ms);
            auto entered=d.WaitDiagnosticComposer(edit,L"scheduled after insertion");
            Check(ReadComposer(entered,log,L"scheduled readback").Is(job.task.prompt)&&d.DiagnosticSendState(true),
                L"App draft or Send control not verified; left unsent.");
            auto send=d.Unique(d.Scan(d.root),[](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==L"Send prompt"||n==L"Send message"||n==L"Send");});
            auto invoke=Pattern<IUIAutomationInvokePattern>(send,UIA_InvokePatternId);
            auto final=d.WaitDiagnosticComposer(edit,L"scheduled final");
            Check(invoke&&d.SelectedDefaultSlider(final,*wanted)&&ReadComposer(final,log,L"scheduled final").Is(job.task.prompt)&&
                d.DiagnosticSendState(true)&&d.CurrentJobTarget(target)&&d.Foreground(),
                L"Final target, mode, prompt or Send not verified; draft left unsent.");
            auto freshSend=d.Unique(d.Scan(d.root),[](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==L"Send prompt"||n==L"Send message"||n==L"Send");});
            Check(d.SameElement(send,freshSend)&&d.CurrentJobTarget(target)&&d.Foreground(),L"Send or target changed; draft left unsent.");
            // Capture pre-send evidence before the single Invoke, then retain
            // the same final guards after the extra read-only observation.
            SubmissionEvidence baseline;
            try{baseline=d.ReadSubmissionEvidence(target,final,job.task.prompt,false);}
            catch(const Failure& f){log.line(f.message);}
            d.RecheckCopiedLink(target);
            auto checked=d.WaitDiagnosticComposer(final,L"scheduled pre-Invoke recheck");
            auto checkedSend=d.Unique(d.Scan(d.root),[](auto& e){auto n=Name(e);return Type(e)==UIA_ButtonControlTypeId&&(n==L"Send prompt"||n==L"Send message"||n==L"Send");});
            Check(d.SameElement(send,checkedSend)&&d.SelectedDefaultSlider(checked,*wanted)&&
                ReadComposer(checked,log,L"scheduled pre-Invoke recheck").Is(job.task.prompt)&&
                d.DiagnosticSendState(true)&&d.CurrentJobTarget(target)&&d.Foreground(),
                L"Target, prompt, mode or Send changed during baseline observation; draft left unsent.");
            // Mark before invoking, never repeat after this point.
            log.line(L"Attempting one Send Invoke; no auto retry.");
            attempted=true;HRESULT hr=invoke->Invoke();
            log.line(SUCCEEDED(hr)?L"Send Invoke returned success; checking read-only submission evidence.":L"Send Invoke failed; delivery uncertain.");
            if(SUCCEEDED(hr)&&d.VerifySubmission(target,checked,job.task.prompt,baseline))
                return {JobState::Submitted,L"App submission verified. Response completion not monitored; never retried."};
            return {JobState::Uncertain,L"App Send attempted once. Inspect the conversation; delivery not verified and never retried."};
        }catch(const Failure& f){log.line(f.message);return {attempted?JobState::Uncertain:JobState::Failed,f.message};}
    }catch(...){return {attempted?JobState::Uncertain:JobState::Failed,L"App automation failed; inspect local diagnostic. No automatic retry."};}
}
}

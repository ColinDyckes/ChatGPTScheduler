#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <afxwin.h>
#include <afxext.h>
#include <afxcmn.h>
#include <afxcontrolbars.h>
#include <afxdlgs.h>
#include <afxdialogex.h>
#include <afxmdiclientareawnd.h>
#include <afxvisualmanagerwindows.h>
#include <shellapi.h>
#include <chrono>
#include <future>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include "Core.h"
#include "Store.h"
#include "Catalogue.h"
#include "CatalogueBridge.h"
#include "Browser.h"
#include "DesktopApp.h"
#include "resource.h"

using namespace scheduler;
namespace {
int Px(HWND hwnd,int logical){const UINT dpi=::GetDpiForWindow(hwnd);return MulDiv(logical,static_cast<int>(dpi?dpi:96),96);}
int64_t Now(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
CString Cs(const std::wstring& s){return CString(s.c_str());}
std::wstring Get(CWnd& w){CString s;w.GetWindowText(s);return s.GetString();}
void Message(const std::wstring& text,UINT flags=MB_OK|MB_ICONINFORMATION){AfxMessageBox(Cs(text),flags);}
std::wstring Trim(std::wstring s){auto a=s.find_first_not_of(L" \t\r\n");if(a==s.npos)return {};return s.substr(a,s.find_last_not_of(L" \t\r\n")-a+1);}
CString DateLabel(int64_t t){return CTime(static_cast<__time64_t>(t)).Format(L"%Y-%m-%d %H:%M:%S");}
bool UiMenuActive(){
    GUITHREADINFO info{};info.cbSize=sizeof(info);
    return CMFCPopupMenu::GetActiveMenu()!=nullptr||
        (GetGUIThreadInfo(GetCurrentThreadId(),&info)&&(info.flags&(GUI_INMENUMODE|GUI_SYSTEMMENUMODE|GUI_POPUPMENUMODE)));
}
void UiTrace(const char* event){
    static const auto started=std::chrono::steady_clock::now();
    try{
        std::ofstream out(LocalDirectory()/L"SchedulerUiDiagnostic.txt",std::ios::app);
        const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
        out<<Now()<<" pid="<<GetCurrentProcessId()<<" elapsed_ms="<<elapsed<<" "<<event<<"\n";
    }catch(...){}
}
class ProjectView;class MainFrame;

class SchedulerApp:public CWinAppEx{
public:
    Store store;
    std::filesystem::path statePath;
    CMultiDocTemplate* docTemplate=nullptr;
    std::future<Result> running;
    uint64_t runningId=0;
    bool pumping=false;
    HANDLE mutex=nullptr;
    BOOL InitInstance() override;
    int ExitInstance() override;
    bool Save(bool notify=true);
    void Refresh();
    void OpenProject(uint64_t id,int task=-1);
    bool Queue(Job job);
    void Pump();
    bool Cancel(uint64_t id);
    void DeleteProject(uint64_t id);
    bool FlushProjects();
    bool Busy() const{return running.valid();}
    afx_msg void NewProject();
    afx_msg void ImportProjects();
    afx_msg void ImportCatalog();
    afx_msg void ExportCatalog();
    afx_msg void RefreshCatalog();
    afx_msg void ConnectCatalog();
    std::filesystem::path CataloguePath() const{return statePath.parent_path()/L"catalogue.sqlite";}
    afx_msg void About();
    afx_msg void LoginEdge();
    afx_msg void LoginChrome();
    afx_msg void InspectApp();
    afx_msg void InspectAppMenus();
    afx_msg void InspectAppDelayed();
    afx_msg void DiscoverAppModels();
    afx_msg void TestAppSlider();
    afx_msg void TestAppComposer();
    void AppDiagnostic(bool menus,bool composer,bool delayed=false,bool models=false,bool power=false);
    DECLARE_MESSAGE_MAP()
} app;

class ProjectDoc:public CDocument{
    DECLARE_DYNCREATE(ProjectDoc)
public:
    uint64_t projectId=0;
    void SetProject(uint64_t id){projectId=id;if(auto p=app.store.Find(id))SetTitle(Cs(p->name));UpdateAllViews(nullptr);}
    BOOL OnNewDocument()override{if(!CDocument::OnNewDocument())return FALSE;SetModifiedFlag(FALSE);return TRUE;}
    BOOL SaveModified() override;
    void Serialize(CArchive&)override{} // Runtime storage is managed centrally; docs are project views.
};
IMPLEMENT_DYNCREATE(ProjectDoc, CDocument)

class ChildFrame:public CMDIChildWndEx{
    DECLARE_DYNCREATE(ChildFrame)
public:
    BOOL PreCreateWindow(CREATESTRUCT& cs)override{
        if(!CMDIChildWndEx::PreCreateWindow(cs))return FALSE;
        // Keep initial window reachable on a high-DPI or small desktop.
        HWND parent=cs.hwndParent;
        RECT available{};if(parent)::GetClientRect(parent,&available);
        int wantedW=parent?Px(parent,850):850,wantedH=parent?Px(parent,850):850;
        cs.cx=available.right>0?std::min(wantedW,static_cast<int>(available.right)):wantedW;
        cs.cy=available.bottom>0?std::min(wantedH,static_cast<int>(available.bottom)):wantedH;return TRUE;
    }
};
IMPLEMENT_DYNCREATE(ChildFrame,CMDIChildWndEx)

class JobStatusDialog:public CDialogEx{
    uint64_t id;
    CString previous;
public:
    JobStatusDialog(uint64_t jobId,CWnd* parent):CDialogEx(IDD_JOB_STATUS,parent),id(jobId){}
protected:
    void UpdateStatus(){
        for(const auto& j:app.store.jobs)if(j.id==id){
            CString s;s.Format(L"%s\r\n%s\r\nDue: %s\r\nStarted: %s\r\nFinished: %s\r\n\r\n%s",
                Cs(j.name).GetString(),StateName(j.state),DateLabel(j.due).GetString(),
                j.started?DateLabel(j.started).GetString():L"—",j.finished?DateLabel(j.finished).GetString():L"—",Cs(j.message).GetString());
            if(s!=previous){SetDlgItemText(IDC_JOB_DETAILS,s);previous=s;}
            GetDlgItem(IDC_CANCEL_JOB)->EnableWindow(j.state==JobState::Pending);return;
        }
        GetDlgItem(IDC_CANCEL_JOB)->EnableWindow(FALSE);
    }
    BOOL OnInitDialog()override{CDialogEx::OnInitDialog();UpdateStatus();SetTimer(1,250,nullptr);return TRUE;}
    afx_msg void OnTimer(UINT_PTR n){if(n==1)UpdateStatus();else CDialogEx::OnTimer(n);}
    afx_msg void OnCancelTask(){app.Cancel(id);UpdateStatus();}
    DECLARE_MESSAGE_MAP()
};
BEGIN_MESSAGE_MAP(JobStatusDialog,CDialogEx)
    ON_WM_TIMER()
    ON_BN_CLICKED(IDC_CANCEL_JOB,OnCancelTask)
END_MESSAGE_MAP()


class ProjectPane:public CDockablePane{
    CTreeCtrl tree;
    CListCtrl jobs;
    CStatic heading;
    std::vector<std::pair<uint64_t,int>> entries;
public:
    void Refresh(){
        if(!tree.GetSafeHwnd())return;
        UiTrace("Project pane refresh begin");
        const auto selectedJob=SelectedJob();
        std::optional<std::pair<uint64_t,int>> selectedTree;
        auto oldTree=tree.GetSelectedItem();auto oldIndex=oldTree?tree.GetItemData(oldTree):0;
        if(oldIndex>0&&oldIndex<=entries.size())selectedTree=entries[oldIndex-1];
        HTREEITEM restoreTree=nullptr;
        tree.SetRedraw(FALSE);tree.DeleteAllItems();entries.clear();
        for(const auto& p:app.store.projects){
            auto root=tree.InsertItem(Cs(p.name));
            entries.emplace_back(p.id,-1);tree.SetItemData(root,static_cast<DWORD_PTR>(entries.size()));
            if(selectedTree&&*selectedTree==entries.back())restoreTree=root;
            for(size_t i=0;i<p.tasks.size();++i){
                auto node=tree.InsertItem(Cs(p.tasks[i].name),root);entries.emplace_back(p.id,static_cast<int>(i));
                tree.SetItemData(node,static_cast<DWORD_PTR>(entries.size()));
                if(selectedTree&&*selectedTree==entries.back())restoreTree=node;
            }
            tree.Expand(root,TVE_EXPAND);
        }
        if(restoreTree)tree.SelectItem(restoreTree);
        tree.SetRedraw(TRUE);tree.Invalidate();
        jobs.SetRedraw(FALSE);jobs.DeleteAllItems();
        for(auto it=app.store.jobs.rbegin();it!=app.store.jobs.rend();++it){
            int row=jobs.InsertItem(jobs.GetItemCount(),Cs(it->name));
            jobs.SetItemText(row,1,StateName(it->state));
            jobs.SetItemData(row,static_cast<DWORD_PTR>(it->id));
            if(it->id==selectedJob)jobs.SetItemState(row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        }
        jobs.SetRedraw(TRUE);jobs.Invalidate();
        UiTrace("Project pane refresh end");
    }
    uint64_t SelectedJob()const{
        int row=jobs.GetNextItem(-1,LVNI_SELECTED);return row<0?0:static_cast<uint64_t>(jobs.GetItemData(row));
    }
protected:
    afx_msg int OnCreate(LPCREATESTRUCT cs){
        if(CDockablePane::OnCreate(cs)==-1)return -1;
        tree.Create(WS_CHILD|WS_VISIBLE|WS_TABSTOP|TVS_HASLINES|TVS_LINESATROOT|TVS_HASBUTTONS|TVS_SHOWSELALWAYS,CRect(),this,IDC_PROJECT_TREE);
        heading.Create(L"Scheduled tasks / execution history",WS_CHILD|WS_VISIBLE,CRect(),this);
        jobs.Create(WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,CRect(),this,IDC_JOB_LIST);
        jobs.SetExtendedStyle(LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        jobs.InsertColumn(0,L"Project / task",LVCFMT_LEFT,Px(m_hWnd,170));jobs.InsertColumn(1,L"State",LVCFMT_LEFT,Px(m_hWnd,90));
        Refresh();return 0;
    }
    afx_msg void OnSize(UINT type,int cx,int cy){
        CDockablePane::OnSize(type,cx,cy);if(!tree.GetSafeHwnd())return;
        auto d=[&](int n){return Px(m_hWnd,n);};
        int split=std::max(d(70),cy*55/100);
        tree.MoveWindow(d(2),d(2),std::max(0,cx-d(4)),std::max(0,split-d(4)));
        heading.MoveWindow(d(5),split+d(5),std::max(0,cx-d(10)),d(22));
        jobs.MoveWindow(d(2),split+d(30),std::max(0,cx-d(4)),std::max(0,cy-split-d(32)));
        jobs.SetColumnWidth(0,std::max(d(80),cx-d(100)));jobs.SetColumnWidth(1,d(90));
    }
    afx_msg void OnTreeDblClick(NMHDR*,LRESULT* r){
        auto h=tree.GetSelectedItem();auto n=h?tree.GetItemData(h):0;
        if(n>0&&n<=entries.size()){auto [id,task]=entries[n-1];app.OpenProject(id,task);}*r=0;
    }
    afx_msg void OnJobDblClick(NMHDR* hdr,LRESULT*r){
        *r=0;
        UiTrace("Job list NM_DBLCLK");
        auto hit=reinterpret_cast<NMITEMACTIVATE*>(hdr);
        if(!hit||hit->hdr.hwndFrom!=jobs.GetSafeHwnd()||hit->iItem<0||hit->iItem>=jobs.GetItemCount()||UiMenuActive()){
            UiTrace("Job details suppressed: invalid row or active menu");return;
        }
        LVHITTESTINFO test{};test.pt=hit->ptAction;
        if(jobs.SubItemHitTest(&test)!=hit->iItem||!(test.flags&LVHT_ONITEM)){
            UiTrace("Job details suppressed: pointer did not hit notified row");return;
        }
        // Require a physical mouse-message position over the same job row.
        DWORD packed=GetMessagePos();
        CPoint actual(static_cast<short>(LOWORD(packed)),static_cast<short>(HIWORD(packed)));
        jobs.ScreenToClient(&actual);
        LVHITTESTINFO actualHit{};actualHit.pt=actual;
        if(jobs.SubItemHitTest(&actualHit)!=hit->iItem||!(actualHit.flags&LVHT_ONITEM)){
            UiTrace("Job details suppressed: message position outside notified row");return;
        }
        UiTrace("Opening job details from verified double click");
        auto id=static_cast<uint64_t>(jobs.GetItemData(hit->iItem));
        // Dedicated dialog: no timed message-box dismissal, retains stable job ID.
        JobStatusDialog dialog(id,AfxGetMainWnd());dialog.DoModal();
    }
    afx_msg void OnTreeRightClick(NMHDR*,LRESULT* r){
        *r=0;CPoint point;GetCursorPos(&point);CPoint client=point;tree.ScreenToClient(&client);
        UINT flags=0;auto node=tree.HitTest(client,&flags);if(!node||!(flags&TVHT_ONITEM))return;
        auto n=tree.GetItemData(node);if(!n||n>entries.size()||entries[n-1].second!=-1)return;
        auto id=entries[n-1].first;tree.SelectItem(node);
        CMenu menu;menu.CreatePopupMenu();menu.AppendMenu(MF_STRING,ID_PROJECT_DELETE,L"Delete project");
        if(menu.TrackPopupMenu(TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,point.x,point.y,this)==ID_PROJECT_DELETE)app.DeleteProject(id);
    }
    DECLARE_MESSAGE_MAP()
};
BEGIN_MESSAGE_MAP(ProjectPane,CDockablePane)
    ON_WM_CREATE()
    ON_WM_SIZE()
    ON_NOTIFY(NM_DBLCLK,IDC_PROJECT_TREE,OnTreeDblClick)
    ON_NOTIFY(NM_RCLICK,IDC_PROJECT_TREE,OnTreeRightClick)
    ON_NOTIFY(NM_DBLCLK,IDC_JOB_LIST,OnJobDblClick)
END_MESSAGE_MAP()

class MainFrame:public CMDIFrameWndEx{
    DECLARE_DYNCREATE(MainFrame)
    CMFCToolBar toolbar;
    CStatusBar status;
    static constexpr UINT_PTR kSchedulerTimer=0x53434844;
    bool paneRefreshPending=false;
    bool menuObserved=false;
    bool MenuActive(){return UiMenuActive();}

public:
    void RefreshPane(){
        if(MenuActive()){UiTrace("Project pane refresh deferred: menu active");paneRefreshPending=true;return;}
        paneRefreshPending=false;pane.Refresh();
    }
    ProjectPane pane;
    void Status(const std::wstring&s){if(status.GetSafeHwnd())status.SetPaneText(0,Cs(s));}
protected:
    afx_msg int OnCreate(LPCREATESTRUCT cs){
        if(CMDIFrameWndEx::OnCreate(cs)==-1)return -1;
        if(!toolbar.CreateEx(this,TBSTYLE_FLAT,WS_CHILD|WS_VISIBLE|CBRS_TOP|CBRS_TOOLTIPS|CBRS_FLYBY|CBRS_SIZE_DYNAMIC))return -1;
        UINT ids[]={ID_PROJECT_NEW,ID_PROJECT_OPEN_BROWSER,ID_PROJECT_SAVE,ID_TASK_SUBMIT,ID_TASK_SCHEDULE,ID_TASK_CANCEL};
        toolbar.SetButtons(ids,static_cast<int>(std::size(ids)),TRUE);
        const wchar_t* texts[]={L"New project",L"Open target",L"Save",L"Submit now",L"Schedule",L"Cancel"};
        for(int i=0;i<static_cast<int>(std::size(ids));++i)if(auto b=toolbar.GetButton(i)){b->m_bText=TRUE;b->m_bImage=FALSE;b->m_strText=texts[i];}
        toolbar.SetSizes(CSize(Px(m_hWnd,105),Px(m_hWnd,33)),CSize(Px(m_hWnd,16),Px(m_hWnd,16)));toolbar.SetPaneStyle(toolbar.GetPaneStyle()|CBRS_TOOLTIPS|CBRS_FLYBY);
        toolbar.EnableDocking(CBRS_ALIGN_TOP);EnableDocking(CBRS_ALIGN_ANY);DockPane(&toolbar);
        UINT indicators[]={ID_SEPARATOR};
        if(!status.Create(this)||!status.SetIndicators(indicators,1))return -1;
        if(!pane.Create(L"Projects",this,CRect(0,0,Px(m_hWnd,250),Px(m_hWnd,600)),TRUE,ID_PROJECTS_PANE,WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|WS_CLIPCHILDREN|CBRS_LEFT))return -1;
        pane.EnableDocking(CBRS_ALIGN_ANY);DockPane(&pane);
        // Native MFC tab groups retain genuine document/view and child frames.
        CMDITabInfo tabInfo;
        tabInfo.m_style=CMFCTabCtrl::STYLE_3D_SCROLLED;
        tabInfo.m_tabLocation=CMFCTabCtrl::LOCATION_TOP;
        tabInfo.m_bTabIcons=FALSE;
        tabInfo.m_bTabCloseButton=FALSE;
        tabInfo.m_bActiveTabCloseButton=TRUE;
        tabInfo.m_bDocumentMenu=TRUE;
        EnableMDITabbedGroups(TRUE,tabInfo);
        Status(L"Ready — open a project to begin");
        UiTrace("Main frame created; starting scheduler timer");
        if(!SetTimer(kSchedulerTimer,500,nullptr))return -1;UiTrace("Scheduler timer started");return 0;
    }
    afx_msg void OnTimer(UINT_PTR id){
        if(id==kSchedulerTimer){
            static bool firstTick=true;if(firstTick){firstTick=false;UiTrace("First scheduler timer tick");}
            const bool active=MenuActive();
            if(active!=menuObserved){UiTrace(active?"Menu tracking began":"Menu tracking ended");menuObserved=active;}
            // Do not launch a due job or process any refresh during modal menu tracking.
            if(active)return;
            app.Pump();
            if(paneRefreshPending&&!MenuActive())RefreshPane();
            return;
        }
        CMDIFrameWndEx::OnTimer(id);
    }
    afx_msg void OnClose(){
        if(app.Busy()){Message(L"A browser operation is in progress. Wait for it to finish before exiting.");return;}
        if(!app.FlushProjects()||!app.Save())return;
        WINDOWPLACEMENT wp{};wp.length=sizeof(wp);
        if(GetWindowPlacement(&wp))app.WriteProfileBinary(L"Window",L"Placement",reinterpret_cast<LPBYTE>(&wp),sizeof(wp));
        CMDIFrameWndEx::OnClose();
    }
    afx_msg void OnCancel(){auto id=pane.SelectedJob();if(!id){Message(L"Select a pending job in the execution history.");return;}app.Cancel(id);}
    afx_msg void OnViewProjects(){pane.ShowPane(!pane.IsVisible(),FALSE,TRUE);RecalcLayout();}
    afx_msg void OnUpdateViewProjects(CCmdUI* p){p->SetCheck(pane.IsVisible());}
    DECLARE_MESSAGE_MAP()
};
IMPLEMENT_DYNCREATE(MainFrame,CMDIFrameWndEx)
BEGIN_MESSAGE_MAP(MainFrame,CMDIFrameWndEx)
    ON_WM_CREATE()
    ON_WM_TIMER()
    ON_WM_CLOSE()
    ON_COMMAND(ID_TASK_CANCEL,OnCancel)
    ON_COMMAND(ID_VIEW_PROJECTS,OnViewProjects)
    ON_UPDATE_COMMAND_UI(ID_VIEW_PROJECTS,OnUpdateViewProjects)
END_MESSAGE_MAP()

class ProjectView:public CScrollView{
    DECLARE_DYNCREATE(ProjectView)
    CFont font;
    CStatic labels[16], status;
    CEdit name,chatgptName,projectUrl,chatUrl,taskName,prompt,delay;
    CComboBox target,projectChoice,browser,task,model,effort,when,accountChoice;
    ImportedCatalog catalog;
    bool hasLatest=false;
    int lastConversationSelection=0;
    static constexpr DWORD_PTR kConversationHeading=static_cast<DWORD_PTR>(-2);
    CDateTimeCtrl datetime;
    CButton saveProject,openBrowser,newTask,saveTask,deleteTask,submit,schedule,refreshList,pasteUrl;
    int taskIndex=0;
    bool ready=false,refreshing=false,layingOut=false,dirty=false;
    static constexpr UINT_PTR kSaveTimer=0x53415645,kCatalogueTimer=0x43415441;
    std::filesystem::file_time_type catalogueStamp{};
    uint64_t Id()const{return static_cast<ProjectDoc*>(m_pDocument)->projectId;}
    Project* P()const{return app.store.Find(Id());}
    void Text(CWnd& w,const std::wstring& s){w.SetWindowText(Cs(s));}
    void AddCombo(CComboBox& c,UINT id,bool edit=false){c.Create(WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|(edit?CBS_DROPDOWN:CBS_DROPDOWNLIST),CRect(),this,id);c.SetFont(&font);}
    void AddEdit(CEdit& e,UINT id,bool multi=false){e.Create(WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_BORDER|(multi?(ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL):ES_AUTOHSCROLL),CRect(),this,id);e.SetFont(&font);e.SetLimitText(multi?32000:2048);}
    void AddButton(CButton& b,UINT id,const wchar_t* caption){b.Create(caption,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,CRect(),this,id);b.SetFont(&font);}
    void Layout(){
        if(!ready||layingOut)return;layingOut=true;
        CRect rect;GetClientRect(&rect);
        const UINT dpi=::GetDpiForWindow(m_hWnd);
        auto d=[&](int n){return MulDiv(n,static_cast<int>(dpi?dpi:96),96);};
        int w=std::max(620,MulDiv(rect.Width(),96,static_cast<int>(dpi?dpi:96)));
        const bool manualProject=projectChoice.GetCurSel()==1;
        const bool manualChat=target.GetCurSel()==(hasLatest?1:0);
        SetScrollSizes(MM_TEXT,CSize(d(620),d(732+(manualProject?68:0))));
        auto scroll=GetScrollPosition();int f=188,r=w-18,full=r-f;
        auto move=[&](CWnd& c,int x,int y,int width,int h){c.MoveWindow(d(x)-scroll.x,d(y)-scroll.y,std::max(1,d(width)),std::max(1,d(h)));};
        auto field=[&](int i,CWnd& c,int y,int width,int h=30){move(labels[i],18,y+5,167,26);move(c,f,y,width,h);};
        auto show=[](CWnd& c,bool visible){c.ShowWindow(visible?SW_SHOW:SW_HIDE);};
        auto showField=[&](int i,CWnd& c,bool visible){show(labels[i],visible);show(c,visible);};
        int y=16;
        field(0,name,y,full-121);move(saveProject,r-111,y,111,30);y+=34;
        field(15,accountChoice,y,full-121,180);move(refreshList,r-111,y,111,30);y+=34;
        field(14,projectChoice,y,full,250);y+=34;
        showField(1,chatgptName,manualProject);showField(2,projectUrl,manualProject);
        if(manualProject){field(1,chatgptName,y,full);y+=34;field(2,projectUrl,y,full);y+=34;}
        field(4,target,y,full-155,250);move(pasteUrl,r-145,y,145,30);y+=34;
        move(openBrowser,r-145,y,145,30);y+=34;
        showField(3,chatUrl,true);chatUrl.SetReadOnly(!manualChat);field(3,chatUrl,y,full);y+=34;
        field(5,browser,y,full,180);y+=34;
        field(6,task,y,full-242,220);
        move(newTask,r-234,y,74,30);move(saveTask,r-154,y,74,30);move(deleteTask,r-74,y,74,30);y+=34;
        field(7,taskName,y,full);y+=34;
        move(labels[8],18,y,143,26);move(prompt,18,y+28,r-18,90);y+=126;
        field(9,model,y,full,180);y+=34;
        field(10,effort,y,full,180);y+=34;
        field(11,when,y,full,180);y+=34;
        field(12,delay,y,180);y+=34;
        field(13,datetime,y,std::min(340,full));y+=34;
        move(status,18,y,r-18,44);y+=50;
        move(schedule,r-254,y,122,36);move(submit,r-122,y,122,36);
        layingOut=false;
    }
    Task CurrentTask(){
        Task t;t.name=Trim(Get(taskName));t.prompt=Get(prompt);t.model=Trim(Get(model));t.effort=Trim(Get(effort));return t;
    }
    Project CurrentProject(){
        Project p=*P();p.name=Trim(Get(name));p.chatgptProjectName=Trim(Get(chatgptName));p.projectUrl=Trim(Get(projectUrl));p.chatUrl=Trim(Get(chatUrl));
        p.delay=Get(delay);p.scheduleMode=when.GetCurSel()==1?1:0;p.selectedTask=taskIndex;CTime date;if(datetime.GetTime(date)==GDT_VALID)p.scheduledDate=date.GetTime();
        p.account=Get(accountChoice);if(p.account.empty())p.account=L"Default";p.latest=hasLatest&&target.GetCurSel()==0;p.browser=browser.GetCurSel()==2?Browser::DesktopApp:browser.GetCurSel()==1?Browser::Chrome:Browser::Edge;return p;
    }
    bool ValidTask(const Task&t){return !t.name.empty()&&!Trim(t.prompt).empty()&&!t.model.empty()&&!t.effort.empty();}
    bool CanChangeTask(){return FlushEdits();}
    void MarkDirty(){if(ready&&!refreshing&&P()){dirty=true;SetTimer(kSaveTimer,350,nullptr);}}
    void LoadTask(){
        auto p=P();if(!p||p->tasks.empty())return;
        taskIndex=std::clamp(taskIndex,0,static_cast<int>(p->tasks.size()-1));refreshing=true;
        task.ResetContent();for(auto const&t:p->tasks)task.AddString(Cs(t.name));task.SetCurSel(taskIndex);
        auto& t=p->tasks[taskIndex];Text(taskName,t.name);Text(prompt,t.prompt);Text(model,t.model);Text(effort,t.effort);refreshing=false;
    }
    void SetStatus(const wchar_t* s){status.SetWindowText(s);}
    void FillConversations(bool latest,std::wstring url){
        bool previous=refreshing;refreshing=true;
        target.ResetContent();
        hasLatest=projectChoice.GetCurSel()!=0;
        if(hasLatest)target.AddString(L"Latest conversation (at execution time)");
        const int manual=target.AddString(L"Enter conversation URL manually...");
        int selected=latest&&hasLatest?0:manual;
        const auto root=Get(projectUrl);
        const auto wanted=ParseUrl(url);
        auto addChat=[&](size_t i,bool grouped){
            const auto& c=catalog.chats[i];
            auto u=ParseUrl(c.url);if(!u)return;
            // Include an ID suffix to distinguish duplicate conversation titles.
            auto label=(grouped?L"    ":L"")+c.name+L" ["+u->conversation.substr(0,8)+L"]";
            int row=target.AddString(Cs(label));if(row<0)return;
            target.SetItemData(row,static_cast<DWORD_PTR>(i));
            if(!latest&&wanted&&wanted->conversation==u->conversation&&(wanted->project==u->project||(!hasLatest&&wanted->project.empty())))selected=row;
        };
        if(!hasLatest){
            for(const auto& group:GroupCatalogChats(catalog)){
                int heading=target.AddString(Cs(L"— "+group.label+L" —"));
                if(heading>=0)target.SetItemData(heading,kConversationHeading);
                for(auto i:group.chats)addChat(i,true);
            }
        }else{
            for(size_t i=0;i<catalog.chats.size();++i)
                if(InCatalogProject(catalog.chats[i],root))addChat(i,false);
        }
        lastConversationSelection=selected;
        target.SetCurSel(selected);Text(chatUrl,url);
        refreshing=previous;
    }
    void FillProjects(const Project& p){
        catalog=CatalogueDb(app.CataloguePath()).Read(p.account);
        std::error_code ec;catalogueStamp=std::filesystem::last_write_time(app.CataloguePath(),ec);
        projectChoice.ResetContent();
        projectChoice.AddString(L"None - direct conversation");
        projectChoice.AddString(L"Enter project name / URL manually...");
        int selected=p.projectUrl.empty()&&!p.latest?0:1;
        auto wanted=ProjectPage(p.projectUrl);
        for(size_t i=0;i<catalog.projects.size();++i){
            const auto& item=catalog.projects[i];auto u=ProjectPage(item.url);if(!u)continue;
            auto label=(item.name.empty()?std::wstring(L"Unnamed project"):item.name)+L" ["+u->project.substr(4,8)+L"]";
            int row=projectChoice.AddString(Cs(label));if(row<0)continue;
            projectChoice.SetItemData(row,static_cast<DWORD_PTR>(i));
            // Do not silently replace a manually entered exact project name.
            if(wanted&&SameProject(*wanted,*u)&&p.chatgptProjectName==item.name)selected=row;
        }
        projectChoice.SetCurSel(selected);
        FillConversations(p.latest,p.chatUrl);
    }
    void LoadProject(){
        auto p=P();if(!ready||!p)return;UiTrace("Project view load begin");refreshing=true;
        Text(name,p->name);Text(chatgptName,p->chatgptProjectName);Text(projectUrl,p->projectUrl);Text(chatUrl,p->chatUrl);
        try{CatalogueDb db(app.CataloguePath());accountChoice.ResetContent();for(const auto& a:db.Accounts())accountChoice.AddString(Cs(a));if(accountChoice.FindStringExact(-1,Cs(p->account))==CB_ERR)accountChoice.AddString(Cs(p->account));accountChoice.SetCurSel(accountChoice.FindStringExact(-1,Cs(p->account)));FillProjects(*p);}catch(...){SetStatus(L"Catalogue unavailable.");refreshing=false;return;}browser.SetCurSel(static_cast<int>(p->browser));
        when.SetCurSel(p->scheduleMode);Text(delay,p->delay);
        if(p->scheduledDate>0){CTime date(static_cast<__time64_t>(p->scheduledDate));datetime.SetTime(&date);}
        taskIndex=p->selectedTask;LoadTask();refreshing=false;dirty=false;Layout();
        SetStatus(L"Ready. Select a project or None, then a conversation.");
        UiTrace("Project view load end");
    }
    void ReloadCatalogueIfChanged(){
        if(!ready||!P()||dirty||refreshing||app.Busy()||UiMenuActive()||accountChoice.GetDroppedState()||projectChoice.GetDroppedState()||target.GetDroppedState())return;
        std::error_code ec;auto stamp=std::filesystem::last_write_time(app.CataloguePath(),ec);if(ec||stamp==catalogueStamp)return;
        try{
            auto p=CurrentProject();CatalogueDb db(app.CataloguePath());
            auto u=ParseUrl(p.chatUrl);
            bool change=false;
            if(!p.latest&&u&&ConversationUuid(u->conversation)){
                auto hit=db.Find(p.account,p.chatUrl);
                if(hit&&hit->discovered&&p.projectUrl.empty()){
                    // Preserve direct identity; only upgrade the URL if the scanner
                    // actually supplied a scoped version for this exact UID.
                    if(ProjectPage(hit->url)){p.chatUrl=hit->url;p.projectUrl=hit->projectUrl;change=true;}
                    if(p.chatgptProjectName!=hit->projectName){p.chatgptProjectName=hit->projectName;change=true;}
                }
            }
            refreshing=true;accountChoice.ResetContent();for(const auto& a:db.Accounts())accountChoice.AddString(Cs(a));
            if(accountChoice.FindStringExact(-1,Cs(p.account))==CB_ERR)accountChoice.AddString(Cs(p.account));
            accountChoice.SetCurSel(accountChoice.FindStringExact(-1,Cs(p.account)));
            Text(projectUrl,p.projectUrl);Text(chatgptName,p.chatgptProjectName);Text(chatUrl,p.chatUrl);FillProjects(p);
            refreshing=false;Layout();if(change){MarkDirty();FlushEdits();}
            SetStatus(L"Conversation catalogue refreshed.");
        }catch(...){refreshing=false;catalogueStamp=stamp;SetStatus(L"Catalogue refresh failed; use Refresh list to retry.");}
    }
    void ApplyAccountChoice(){
        if(refreshing||!P())return;refreshing=true;try{auto p=CurrentProject();p.projectUrl.clear();p.chatUrl.clear();p.chatgptProjectName.clear();p.latest=false;Text(projectUrl,L"");Text(chatUrl,L"");Text(chatgptName,L"");FillProjects(p);refreshing=false;Layout();MarkDirty();}catch(...){refreshing=false;LoadProject();Message(L"Could not read this account catalogue.");}
    }
    void ApplyProjectChoice(){
        if(refreshing)return;
        refreshing=true;int selected=projectChoice.GetCurSel();
        if(selected==0){Text(projectUrl,L"");Text(chatgptName,L"");}
        else if(selected>=2){
            auto i=projectChoice.GetItemData(selected);
            if(i<catalog.projects.size()){
                const auto& p=catalog.projects[i];Text(projectUrl,p.url);Text(chatgptName,p.name);
            }
        }
        FillConversations(selected!=0,L"");refreshing=false;Layout();MarkDirty();
        if(selected>=2&&Get(chatgptName).empty())SetStatus(L"Unnamed project: select a specific conversation or enter its exact project name manually.");
    }
    void ApplyConversationChoice(){
        if(refreshing)return;
        int selected=target.GetCurSel(),manual=hasLatest?1:0;
        // Headings have no target identity. Clicking one retains the previous
        // valid choice; arrow navigation skips it to the adjacent chat.
        if(selected>manual&&target.GetItemData(selected)==kConversationHeading){
            int direction=(::GetKeyState(VK_DOWN)&0x8000)?1:(::GetKeyState(VK_UP)&0x8000)?-1:0;
            int next=selected+direction;
            if(!direction||next<0||next>=target.GetCount()||
                (next>manual&&target.GetItemData(next)==kConversationHeading)){
                target.SetCurSel(lastConversationSelection);return;
            }
            selected=next;target.SetCurSel(selected);
        }
        if(selected<0){target.SetCurSel(lastConversationSelection);return;}
        lastConversationSelection=selected;
        if(selected>manual){
            auto i=target.GetItemData(selected);
            if(i<catalog.chats.size()){
                const auto& c=catalog.chats[i];auto u=ParseUrl(c.url);
                // No project was requested, so use the app-style conversation-ID
                // URL. A selected project retains the exported scoped address.
                Text(chatUrl,!hasLatest&&u?L"https://chatgpt.com/c/"+u->conversation:c.url);
                if(hasLatest&&u&&u->project.empty()&&browser.GetCurSel()==2){
                    // The catalogue project is a filter, not a verified scoped URL.
                    // Select the exact direct UID route instead of manufacturing scope.
                    refreshing=true;projectChoice.SetCurSel(0);Text(projectUrl,L"");Text(chatgptName,L"");
                    FillConversations(false,c.url);refreshing=false;
                    SetStatus(L"Unscoped link selected as an exact direct conversation target.");
                }
            }
        }else Text(chatUrl,L"");
        Layout();MarkDirty();
    }
    bool ResolveCatalogueTarget(Project& p){
        if(p.latest)return true;
        auto parsed=ParseUrl(p.chatUrl);
        if(!parsed||!ConversationUuid(parsed->conversation)){Message(L"Enter a full ChatGPT conversation UUID URL.");return false;}
        try{
            CatalogueDb db(app.CataloguePath());auto c=db.Remember(p.account,p.chatUrl);
            // Jobs store an immutable execution snapshot. Resolve the latest
            // known URL by account + UUID at queue/open time without downgrading
            // any explicit scope or treating discovery as live verification.
            if(!parsed->project.empty()){
                auto current=ParseUrl(c.url);if(!current||!SameProject(*parsed,*current))throw std::runtime_error("Conflicting scope");
                p.chatUrl=c.url;
                if(auto root=ProjectPage(p.projectUrl);root&&SameProject(*root,*current)){p.projectUrl=c.projectUrl;if(!c.projectName.empty())p.chatgptProjectName=c.projectName;}
            }else p.chatUrl=parsed->canonical;
            return true;
        }catch(...){Message(L"Catalogue identity could not be resolved. No job created.");return false;}
    }
    bool SaveProjectFields(){return FlushEdits(true);}
    void Queue(bool immediate){
        if(!P())return;
        if(!FlushEdits(true))return;auto p=CurrentProject();auto t=CurrentTask();
        if(p.account!=L"Default"){Message(L"Additional account catalogues are supported, but execution requires account verification in a future revision.");return;}
        if(!ResolveCatalogueTarget(p))return;
        Job j;j.projectId=p.id;j.projectName=p.name;j.chatgptProjectName=p.chatgptProjectName;j.name=p.name+L" / "+t.name;j.projectUrl=p.projectUrl;if(auto u=ProjectPage(p.projectUrl))j.projectUrl=u->canonical;j.chatUrl=p.chatUrl;j.latest=p.latest;j.browser=p.browser;j.task=std::move(t);UseDirectNativeSpecific(j);j.due=Now();
        if(Trim(Get(name)).empty()||!ValidTask(j.task)||!ValidJob(j)){Message(L"Enter a project URL, or select native Specific with a conversation URL, and a valid task.");return;}
        if(!immediate){
            int mode=when.GetCurSel();
            if(mode==0){
                auto seconds=ParseDelay(Trim(Get(delay)));
                if(!seconds){Message(L"Enter a non-zero delay in hh:mm:ss.");return;}
                j.due+=*seconds;
            }else{
                CTime selected;if(datetime.GetTime(selected)!=GDT_VALID){Message(L"Enter a valid local date and time.");return;}
                j.due=selected.GetTime();if(j.due<=Now()){Message(L"Choose a future time.");return;}
            }
        }
        if(app.Queue(std::move(j)))SetStatus(immediate?L"Execution queued. See the job list.":L"One-shot task scheduled. See the job list.");
    }
public:
    void RefreshCatalogueNow(){catalogueStamp={};ReloadCatalogueIfChanged();}
    bool FlushEdits(bool explicitSave=false){
        if(!ready||!P()||refreshing)return true;
        KillTimer(kSaveTimer);
        if(!dirty&&!explicitSave)return true;
        auto p=CurrentProject();auto t=CurrentTask();
        const bool duplicate=std::any_of(p.tasks.begin(),p.tasks.end(),[&](const Task& other){return &other!=&p.tasks[taskIndex]&&other.name==t.name;});
        if(explicitSave&&(p.name.empty()||t.name.empty()||duplicate)){Message(L"Enter a project and a unique task name.");return false;}
        // Persist draft fields as entered, including a partial URL/delay. Queue validates before dispatch.
        // Retain the last valid display name while a name is temporarily empty.
        if(p.name.empty())p.name=P()->name;
        if(t.name.empty()||duplicate)t.name=p.tasks[taskIndex].name;
        if(auto u=ProjectPage(p.projectUrl))p.projectUrl=u->canonical;
        if(auto c=ParseUrl(p.chatUrl);c&&!c->conversation.empty())p.chatUrl=c->canonical;
        p.tasks[taskIndex]=t;
        if(p==*P()){dirty=false;return true;}
        auto old=*P();const bool treeChanged=old.name!=p.name||old.tasks[taskIndex].name!=t.name;
        *P()=p;if(!app.Save(explicitSave)){*P()=old;dirty=true;SetStatus(L"Settings not saved; use Save to retry.");return false;}
        dirty=false;
        if(treeChanged){
            if(old.tasks[taskIndex].name!=t.name){
                refreshing=true;task.DeleteString(taskIndex);task.InsertString(taskIndex,Cs(t.name));task.SetCurSel(taskIndex);refreshing=false;
            }
            static_cast<ProjectDoc*>(m_pDocument)->SetTitle(Cs(p.name));app.Refresh();
        }
        SetStatus(L"Settings saved locally.");return true;
    }
    void SelectTask(int i){
        if(P()&&i>=0&&i<static_cast<int>(P()->tasks.size())&&i!=taskIndex&&CanChangeTask()){
            taskIndex=i;LoadTask();dirty=true;FlushEdits();
        }
    }
protected:
    void OnInitialUpdate()override{
        CScrollView::OnInitialUpdate();if(ready)return;
        UiTrace("MDI view initialization begin");
        LOGFONTW lf{};const UINT dpi=::GetDpiForWindow(m_hWnd);
        lf.lfHeight=-MulDiv(10,static_cast<int>(dpi?dpi:96),72);
        wcscpy_s(lf.lfFaceName,L"Segoe UI");font.CreateFontIndirect(&lf);
        const wchar_t* titles[]={L"Local task group:",L"ChatGPT project name:",L"Project URL:",L"Conversation URL:",L"Conversation:",L"Backend:",L"Saved task:",L"Task name:",L"Task command:",L"Model:",L"Reasoning:",L"Schedule mode:",L"Delay (h:m:s):",L"Local date / time:",L"Project:",L"Account (local alias):"};
        for(int i=0;i<16;++i){labels[i].Create(titles[i],WS_CHILD|WS_VISIBLE,CRect(),this);labels[i].SetFont(&font);}
        AddEdit(name,IDC_PROJECT_NAME);AddEdit(chatgptName,IDC_CHATGPT_PROJECT_NAME);AddEdit(projectUrl,IDC_PROJECT_URL);AddEdit(chatUrl,IDC_CHAT_URL);AddEdit(taskName,IDC_TASK_NAME);AddEdit(prompt,IDC_PROMPT,true);AddEdit(delay,IDC_DELAY);
        AddCombo(accountChoice,IDC_CATALOG_ACCOUNT);AddCombo(projectChoice,IDC_CATALOG_PROJECT);AddCombo(target,IDC_TARGET);AddButton(refreshList,IDC_REFRESH_CATALOGUE,L"Refresh list");AddButton(pasteUrl,IDC_PASTE_URL,L"Paste URL");
        AddCombo(browser,IDC_BROWSER);browser.AddString(L"Microsoft Edge");browser.AddString(L"Google Chrome");browser.AddString(L"ChatGPT Windows app (experimental)");
        AddCombo(task,IDC_TASK);AddCombo(model,IDC_MODEL,true);model.AddString(L"GPT-6.2 Sol");model.AddString(L"GPT-6.3 Astra");
        AddCombo(effort,IDC_EFFORT,true);for(auto t:{L"Instant",L"Low",L"Light",L"Medium",L"High",L"Extra High"})effort.AddString(t);
        AddCombo(when,IDC_SCHEDULE_MODE);when.AddString(L"After delay");when.AddString(L"At local date and time");when.SetCurSel(0);Text(delay,L"00:05:00");
        datetime.Create(WS_CHILD|WS_VISIBLE|WS_TABSTOP|DTS_SHORTDATEFORMAT,CRect(),this,IDC_DATE);
        datetime.SetFont(&font);datetime.SetFormat(L"yyyy-MM-dd  HH:mm:ss");CTime future=CTime::GetCurrentTime()+CTimeSpan(0,0,5,0);datetime.SetTime(&future);
        AddButton(saveProject,IDC_SAVE_PROJECT,L"Save project");AddButton(openBrowser,IDC_OPEN_BROWSER,L"Open target");AddButton(newTask,IDC_NEW_TASK,L"New");AddButton(saveTask,IDC_SAVE_TASK,L"Save");
        AddButton(deleteTask,IDC_DELETE_TASK,L"Delete");AddButton(submit,IDC_SEND,L"Submit now");AddButton(schedule,IDC_SCHEDULE,L"Schedule");
        status.Create(L"Ready",WS_CHILD|WS_VISIBLE,CRect(),this,IDC_STATUS);status.SetFont(&font);
        ready=true;SetTimer(kCatalogueTimer,2000,nullptr);SetScrollSizes(MM_TEXT,CSize(Px(m_hWnd,620),Px(m_hWnd,684)));Layout();LoadProject();
        UiTrace("MDI view initialization end");
    }
    void OnUpdate(CView*,LPARAM,CObject*)override{LoadProject();}
    void OnDraw(CDC*)override{}
    afx_msg BOOL OnEraseBkgnd(CDC* dc){CRect r;GetClientRect(&r);dc->FillSolidRect(r,RGB(249,250,252));return TRUE;}
    afx_msg HBRUSH OnCtlColor(CDC* dc,CWnd* w,UINT type){
        if(type==CTLCOLOR_STATIC){dc->SetBkMode(TRANSPARENT);dc->SetTextColor(RGB(32,47,63));static CBrush bg(RGB(249,250,252));return bg;}
        return CScrollView::OnCtlColor(dc,w,type);
    }
    afx_msg void OnSize(UINT t,int x,int y){CScrollView::OnSize(t,x,y);if(ready)Layout();}
    afx_msg void OnTaskSelect(){if(!refreshing){int i=task.GetCurSel();if(i>=0&&i!=taskIndex){SelectTask(i);task.SetCurSel(taskIndex);}}}
    afx_msg void OnFieldChanged(){MarkDirty();}
    afx_msg void OnDateChanged(NMHDR*,LRESULT* r){*r=0;MarkDirty();}
    afx_msg void OnTimer(UINT_PTR n){if(n==kSaveTimer){KillTimer(n);FlushEdits();}else if(n==kCatalogueTimer)ReloadCatalogueIfChanged();else CScrollView::OnTimer(n);}

    afx_msg void OnSaveProject(){SaveProjectFields();}
    afx_msg void OnImportJson(){app.RefreshCatalog();}
    afx_msg void OnPasteUrl(){
        if(!P()||!FlushEdits()||app.Busy())return;
        std::wstring url;
        if(!::OpenClipboard(m_hWnd)){Message(L"Clipboard unavailable.");return;}
        if(auto h=::GetClipboardData(CF_UNICODETEXT)){
            auto size=GlobalSize(h)/sizeof(wchar_t);if(size&&size<=32768)if(auto ptr=static_cast<const wchar_t*>(GlobalLock(h))){
                auto end=std::find(ptr,ptr+size,L'\0');if(end!=ptr+size)url.assign(ptr,end);GlobalUnlock(h);
            }
        }
        ::CloseClipboard();
        url=Trim(url);auto parsed=ParseUrl(url);
        if(!parsed||!ConversationUuid(parsed->conversation)){Message(L"Copy a ChatGPT conversation URL using Copy link first.");return;}
        try{
            auto p=CurrentProject();CatalogueDb db(app.CataloguePath());auto c=db.Remember(p.account,url);
            // Only apply an explicitly encoded scope. A bare URL remains a direct target.
            p.chatUrl=c.url;p.latest=false;p.projectUrl=ProjectPage(c.url)?c.projectUrl:L"";p.chatgptProjectName=c.projectName;
            refreshing=true;Text(projectUrl,p.projectUrl);Text(chatgptName,p.chatgptProjectName);Text(chatUrl,p.chatUrl);FillProjects(p);browser.SetCurSel(2);refreshing=false;
            Layout();MarkDirty();if(!FlushEdits(true))return;
            SetStatus(c.discovered?L"Catalogue match: target populated. Live navigation still requires verification.":L"URL saved. Awaiting title discovery; use Edge catalogue panel > Find pending.");
        }catch(...){refreshing=false;Message(L"Could not save this URL (invalid or conflicting catalogue identity).");}
    }
    afx_msg void OnOpenBrowser(){
        if(!P()||!FlushEdits(true))return;auto p=CurrentProject();if(p.account!=L"Default"){Message(L"Execution and live target navigation for additional account aliases are deferred until account verification is implemented.");return;}if(!ResolveCatalogueTarget(p))return;if(p.browser==Browser::DesktopApp){
            if(app.Busy()){Message(L"Wait for the running job before testing navigation.");return;}
            Job j;j.projectId=p.id;j.projectName=p.name;j.chatgptProjectName=p.chatgptProjectName;j.browser=p.browser;j.latest=p.latest;j.chatUrl=p.chatUrl;j.task=CurrentTask();
            j.projectUrl=p.projectUrl;if(auto u=ProjectPage(p.projectUrl))j.projectUrl=u->canonical;UseDirectNativeSpecific(j);
            if(!ValidJob(j)){Message(L"Enter a project URL, or select native Specific with a conversation URL, and a valid task.");return;}
            try{auto f=std::async(std::launch::async,[j]{std::wstring m;bool ok=VerifyDesktopTarget(j,m);return std::make_pair(ok,m);});auto [ok,m]=f.get();if(ok&&!j.latest)try{CatalogueDb(app.CataloguePath()).MarkVerified(p.account,j.chatUrl,false);}catch(...){}Message(m);}
            catch(...){Message(L"Could not test target navigation.");}return;
        }auto url=p.latest?p.projectUrl:p.chatUrl;
        if(url.empty()){url=L"https://chatgpt.com/";}
        std::wstring error;if(!OpenBrowser(p.browser,url,error))Message(error,MB_OK|MB_ICONERROR);
    }
    afx_msg void OnSaveTask(){
        if(!P())return;auto t=CurrentTask();
        if(!ValidTask(t)){Message(L"Enter the task name, command, model and reasoning effort.");return;}
        for(size_t i=0;i<P()->tasks.size();++i)if(static_cast<int>(i)!=taskIndex&&P()->tasks[i].name==t.name){Message(L"A task with that name already exists.");return;}
        if(FlushEdits(true)){LoadTask();SetStatus(L"Task saved locally.");}
    }
    afx_msg void OnNewTask(){
        if(!P()||!CanChangeTask())return;Task t;t.name=L"New task";int suffix=2;
        while(std::any_of(P()->tasks.begin(),P()->tasks.end(),[&](auto const& a){return a.name==t.name;}))t.name=L"New task "+std::to_wstring(suffix++);
        auto old=*P();P()->tasks.push_back(t);P()->selectedTask=static_cast<int>(P()->tasks.size()-1);if(!app.Save()){*P()=std::move(old);return;}
        taskIndex=P()->selectedTask;LoadTask();app.Refresh();taskName.SetFocus();taskName.SetSel(0,-1);
    }
    afx_msg void OnDeleteTask(){
        if(!P()||!FlushEdits(true))return;
        if(P()->tasks.size()<=1){Message(L"Keep at least one saved task per project.");return;}
        if(AfxMessageBox(L"Delete the selected saved task? Existing scheduled snapshots will not change.",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
        auto old=*P();P()->tasks.erase(P()->tasks.begin()+taskIndex);P()->selectedTask=std::min(taskIndex,static_cast<int>(P()->tasks.size()-1));if(!app.Save()){*P()=std::move(old);return;}taskIndex=P()->selectedTask;LoadTask();app.Refresh();
    }
    afx_msg void OnSubmit(){Queue(true);}
    afx_msg void OnSchedule(){Queue(false);}
    DECLARE_MESSAGE_MAP()
};
IMPLEMENT_DYNCREATE(ProjectView,CScrollView)
BEGIN_MESSAGE_MAP(ProjectView,CScrollView)
    ON_WM_SIZE()
    ON_WM_ERASEBKGND()
    ON_WM_CTLCOLOR()
    ON_WM_TIMER()
    ON_EN_CHANGE(IDC_PROJECT_NAME,OnFieldChanged)
    ON_EN_CHANGE(IDC_CHATGPT_PROJECT_NAME,OnFieldChanged)
    ON_EN_CHANGE(IDC_PROJECT_URL,OnFieldChanged)
    ON_EN_CHANGE(IDC_CHAT_URL,OnFieldChanged)
    ON_EN_CHANGE(IDC_TASK_NAME,OnFieldChanged)
    ON_EN_CHANGE(IDC_PROMPT,OnFieldChanged)
    ON_EN_CHANGE(IDC_DELAY,OnFieldChanged)
    ON_CBN_SELCHANGE(IDC_TARGET,ApplyConversationChoice)
    ON_CBN_SELCHANGE(IDC_CATALOG_PROJECT,ApplyProjectChoice)
    ON_CBN_SELCHANGE(IDC_CATALOG_ACCOUNT,ApplyAccountChoice)
    ON_BN_CLICKED(IDC_PASTE_URL,OnPasteUrl)
    ON_BN_CLICKED(IDC_REFRESH_CATALOGUE,OnImportJson)
    ON_CBN_SELCHANGE(IDC_BROWSER,OnFieldChanged)
    ON_CBN_SELCHANGE(IDC_MODEL,OnFieldChanged)
    ON_CBN_EDITCHANGE(IDC_MODEL,OnFieldChanged)
    ON_CBN_SELCHANGE(IDC_EFFORT,OnFieldChanged)
    ON_CBN_EDITCHANGE(IDC_EFFORT,OnFieldChanged)
    ON_CBN_SELCHANGE(IDC_SCHEDULE_MODE,OnFieldChanged)
    ON_NOTIFY(DTN_DATETIMECHANGE,IDC_DATE,OnDateChanged)
    ON_CBN_SELCHANGE(IDC_TASK,OnTaskSelect)
    ON_BN_CLICKED(IDC_SAVE_PROJECT,OnSaveProject)
    ON_BN_CLICKED(IDC_OPEN_BROWSER,OnOpenBrowser)
    ON_BN_CLICKED(IDC_SAVE_TASK,OnSaveTask)
    ON_BN_CLICKED(IDC_NEW_TASK,OnNewTask)
    ON_BN_CLICKED(IDC_DELETE_TASK,OnDeleteTask)
    ON_BN_CLICKED(IDC_SEND,OnSubmit)
    ON_BN_CLICKED(IDC_SCHEDULE,OnSchedule)
    ON_COMMAND(ID_PROJECT_SAVE,OnSaveProject)
    ON_COMMAND(ID_PROJECT_OPEN_BROWSER,OnOpenBrowser)
    ON_COMMAND(ID_TASK_SAVE,OnSaveTask)
    ON_COMMAND(ID_TASK_NEW,OnNewTask)
    ON_COMMAND(ID_TASK_DELETE,OnDeleteTask)
    ON_COMMAND(ID_TASK_SUBMIT,OnSubmit)
    ON_COMMAND(ID_TASK_SCHEDULE,OnSchedule)
END_MESSAGE_MAP()

BEGIN_MESSAGE_MAP(SchedulerApp,CWinAppEx)
    ON_COMMAND(ID_PROJECT_NEW,NewProject)
    ON_COMMAND(ID_PROJECT_IMPORT,ImportProjects)
    ON_COMMAND(ID_CATALOG_IMPORT,ImportCatalog)
    ON_COMMAND(ID_CATALOG_EXPORT,ExportCatalog)
    ON_COMMAND(ID_CATALOG_REFRESH,RefreshCatalog)
    ON_COMMAND(ID_CATALOG_CONNECT,ConnectCatalog)
    ON_COMMAND(ID_APP_ABOUT_CUSTOM,About)
    ON_COMMAND(ID_BROWSER_LOGIN_EDGE,LoginEdge)
    ON_COMMAND(ID_BROWSER_LOGIN_CHROME,LoginChrome)
    ON_COMMAND(ID_APP_INSPECT,InspectApp)
    ON_COMMAND(ID_APP_INSPECT_MENUS,InspectAppMenus)
    ON_COMMAND(ID_APP_INSPECT_DELAYED,InspectAppDelayed)
    ON_COMMAND(ID_APP_DISCOVER_MODELS,DiscoverAppModels)
    ON_COMMAND(ID_APP_TEST_SLIDER,TestAppSlider)
    ON_COMMAND(ID_APP_TEST_COMPOSER,TestAppComposer)
END_MESSAGE_MAP()

BOOL SchedulerApp::InitInstance(){
    if(IsCatalogueHostInvocation()){RunCatalogueHost();return FALSE;}
    UiTrace("Scheduler V0.2.2 InitInstance begin");
    // Set system-DPI awareness before creating the main window (fixed-DPI desktop).
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_WIN95_CLASSES|ICC_DATE_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&ic);
    CWinAppEx::InitInstance();if(!AfxOleInit())return FALSE;
    UiTrace("MFC and OLE initialized");
    SetRegistryKey(L"ChatGPTScheduler");SetAppID(L"ChatGPTScheduler.Native");
    mutex=CreateMutexW(nullptr,FALSE,L"Local\\ChatGPTSchedulerApp");
    if(!mutex||GetLastError()==ERROR_ALREADY_EXISTS){UiTrace("Single-instance mutex rejected launch");Message(L"ChatGPT Scheduler is already running.");return FALSE;}
    try{statePath=LocalDirectory()/L"state.dat";}catch(...){Message(L"Could not create the private application data directory.");return FALSE;}
    UiTrace("State/catalogue load begin");
    std::wstring error;if(!store.Load(statePath,error)){UiTrace("State/catalogue load failed");Message(error,MB_OK|MB_ICONERROR);return FALSE;}
    try{
        CatalogueDb db(CataloguePath());
        if(store.legacyVersion==4){db.Merge(L"Default",store.catalog);store.catalog={};if(!Save())return FALSE;}
    }catch(...){Message(L"SQLite catalogue creation or migration failed. Original settings preserved.",MB_OK|MB_ICONERROR);return FALSE;}
    UiTrace("State/catalogue load end");
    bool recovery=false;
    for(auto& j:store.jobs){auto previous=j.state;RecoverJob(j,Now());recovery|=previous!=j.state;}
    if(recovery&&!Save())return FALSE;
    UiTrace("Job recovery complete");
    CMFCVisualManager::SetDefaultManager(RUNTIME_CLASS(CMFCVisualManagerWindows));
    docTemplate=new CMultiDocTemplate(IDR_PROJECTTYPE,RUNTIME_CLASS(ProjectDoc),RUNTIME_CLASS(ChildFrame),RUNTIME_CLASS(ProjectView));
    AddDocTemplate(docTemplate);
    UiTrace("Main frame load begin");
    auto frame=new MainFrame;
    if(!frame->LoadFrame(IDR_MAINFRAME)){delete frame;return FALSE;}
    m_pMainWnd=frame;
    UiTrace("Main frame load end");
    BYTE* bytes=nullptr;UINT n=0;
    if(GetProfileBinary(L"Window",L"Placement",&bytes,&n)){
        if(n==sizeof(WINDOWPLACEMENT)){auto wp=*reinterpret_cast<WINDOWPLACEMENT*>(bytes);wp.length=sizeof(wp);
            if(MonitorFromRect(&wp.rcNormalPosition,MONITOR_DEFAULTTONULL)){if(wp.showCmd==SW_SHOWMINIMIZED)wp.showCmd=SW_SHOWNORMAL;frame->SetWindowPlacement(&wp);}
        }delete[] bytes;
    }
    frame->ShowWindow(m_nCmdShow);frame->UpdateWindow();
    UiTrace("Main frame shown");
    if(!store.projects.empty()){UiTrace("Initial project open begin");OpenProject(store.projects.front().id);UiTrace("Initial project open end");}
    UiTrace("InitInstance complete");return TRUE;
}
int SchedulerApp::ExitInstance(){if(IsCatalogueHostInvocation())return CWinAppEx::ExitInstance();UiTrace("Scheduler ExitInstance");if(mutex)CloseHandle(mutex);return CWinAppEx::ExitInstance();}
bool SchedulerApp::Save(bool notify){
    std::wstring error;if(store.Save(statePath,error))return true;if(notify)Message(error,MB_OK|MB_ICONERROR);return false;
}
void SchedulerApp::Refresh(){if(m_pMainWnd)static_cast<MainFrame*>(m_pMainWnd)->RefreshPane();}
void SchedulerApp::OpenProject(uint64_t id,int index){
    if(!store.Find(id)||!FlushProjects())return;
    auto list=docTemplate->GetFirstDocPosition();
    while(list){
        auto doc=static_cast<ProjectDoc*>(docTemplate->GetNextDoc(list));if(doc->projectId!=id)continue;
        auto vp=doc->GetFirstViewPosition();if(vp){auto v=static_cast<ProjectView*>(doc->GetNextView(vp));v->GetParentFrame()->ActivateFrame();v->SelectTask(index);}return;
    }
    auto doc=static_cast<ProjectDoc*>(docTemplate->OpenDocumentFile(nullptr));if(!doc){Message(L"Couldn't create project window.");return;}
    doc->SetProject(id);auto vp=doc->GetFirstViewPosition();if(vp)static_cast<ProjectView*>(doc->GetNextView(vp))->SelectTask(index);
}
void SchedulerApp::NewProject(){
    Project p;p.id=store.nextId++;p.name=L"New project "+std::to_wstring(p.id);p.latest=false;p.browser=Browser::DesktopApp;store.projects.push_back(p);
    if(!Save()){store.projects.pop_back();return;}Refresh();OpenProject(p.id);
}
void SchedulerApp::ImportProjects(){
    CFileDialog dlg(TRUE,L"txt",nullptr,OFN_FILEMUSTEXIST|OFN_HIDEREADONLY,L"Project names (*.txt)|*.txt||");
    if(dlg.DoModal()!=IDOK)return;
    std::ifstream f(std::filesystem::path(dlg.GetPathName().GetString()),std::ios::binary);
    if(!f){Message(L"Could not read project-name list.");return;}
    std::string content((std::istreambuf_iterator<char>(f)),{});if(content.size()>100000){Message(L"Project list is too large.");return;}
    if(content.starts_with("\xef\xbb\xbf"))content.erase(0,3);
    int len=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,content.data(),static_cast<int>(content.size()),nullptr,0);
    if(len<=0){Message(L"Project list must be non-empty UTF-8 text, one name per line.");return;}
    std::wstring wide(len,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,content.data(),static_cast<int>(content.size()),wide.data(),len);
    std::wistringstream in(wide);std::wstring line;size_t before=store.projects.size();
    while(std::getline(in,line)){
        line=Trim(std::move(line));if(line.empty()||line.size()>200||line.find(L'\0')!=line.npos)continue;
        if(std::any_of(store.projects.begin(),store.projects.end(),[&](const Project&p){return p.name==line;}))continue;
        Project p;p.id=store.nextId++;p.name=line;store.projects.push_back(std::move(p));
    }
    if(store.projects.size()==before){Message(L"No new project names found.");return;}
    if(!Save()){store.projects.resize(before);return;}Refresh();OpenProject(store.projects[before].id);
}
void SchedulerApp::RefreshCatalog(){
    if(!FlushProjects())return;
    if(docTemplate){auto pos=docTemplate->GetFirstDocPosition();while(pos){auto d=docTemplate->GetNextDoc(pos);auto vp=d->GetFirstViewPosition();while(vp)static_cast<ProjectView*>(d->GetNextView(vp))->RefreshCatalogueNow();}}
    Refresh();
}
void SchedulerApp::ImportCatalog(){
    CFileDialog dlg(TRUE,L"sqlite",nullptr,OFN_FILEMUSTEXIST|OFN_HIDEREADONLY,L"SQLite catalogue (*.sqlite)|*.sqlite||");
    if(dlg.DoModal()!=IDOK||!FlushProjects())return;
    try{CatalogueDb db(CataloguePath());db.Import(std::filesystem::path(dlg.GetPathName().GetString()));RefreshCatalog();Message(L"Catalogue merged. Existing scheduled jobs and task drafts unchanged.");}
    catch(...){Message(L"Catalogue import failed; existing records preserved.",MB_OK|MB_ICONERROR);}
}
void SchedulerApp::ExportCatalog(){
    CFileDialog dlg(FALSE,L"sqlite",L"ChatGPTCatalogue.sqlite",OFN_HIDEREADONLY,L"SQLite catalogue (*.sqlite)|*.sqlite||");
    if(dlg.DoModal()!=IDOK)return;
    try{CatalogueDb db(CataloguePath());db.Export(std::filesystem::path(dlg.GetPathName().GetString()));Message(L"Catalogue snapshot exported. Keep it private; it contains conversation names and URLs.");}
    catch(...){Message(L"Export failed. Choose a new destination filename.",MB_OK|MB_ICONERROR);}
}
class CatalogueConnectDialog:public CDialogEx{
public:
    CString extension;
    CatalogueConnectDialog():CDialogEx(IDD_CATALOG_CONNECT){}
    void DoDataExchange(CDataExchange* dx)override{CDialogEx::DoDataExchange(dx);DDX_Text(dx,IDC_EXTENSION_ID,extension);}
};
void SchedulerApp::ConnectCatalog(){
    CatalogueConnectDialog d;if(d.DoModal()!=IDOK)return;
    std::wstring error;
    if(RegisterCatalogueHost(Trim(std::wstring(d.extension.GetString())),error))Message(L"Edge catalogue connected. Open the extension panel, select the matching local account alias and start discovery.");
    else Message(error,MB_OK|MB_ICONERROR);
}
bool SchedulerApp::Queue(Job j){
    if(!ValidJob(j))return false;j.id=store.nextId++;j.message=L"Waiting for one-shot execution.";
    store.jobs.push_back(std::move(j));if(!Save(false)){store.jobs.pop_back();Message(L"Could not persist pending job. No submission scheduled.",MB_OK|MB_ICONERROR);return false;}Refresh();return true;
}
void SchedulerApp::Pump(){
    if(!m_pMainWnd||pumping)return;pumping=true;struct Guard{bool& b;~Guard(){b=false;}} guard{pumping};auto frame=static_cast<MainFrame*>(m_pMainWnd);
    if(running.valid()){
        if(running.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        Result result{JobState::Uncertain,L"Unexpected worker failure; inspect chat before retrying."};
        try{result=running.get();}catch(...){}
        for(auto& j:store.jobs)if(j.id==runningId){j.state=result.state;j.message=result.message;j.finished=Now();if(result.state==JobState::Submitted&&j.browser==Browser::DesktopApp&&!j.latest)try{CatalogueDb(CataloguePath()).MarkVerified(L"Default",j.chatUrl,true);}catch(...){}break;}
        runningId=0;UiTrace("Worker result received");bool saved=Save(false);Refresh();frame->Status(saved?result.message:L"Execution finished, but status could not be persisted; inspect chat.");return;
    }
    auto it=store.jobs.end();for(auto i=store.jobs.begin();i!=store.jobs.end();++i)if(i->state==JobState::Pending&&i->due<=Now()&&(it==store.jobs.end()||i->due<it->due))it=i;
    if(it==store.jobs.end())return;
    UiTrace("Due job dispatch started");
    it->state=JobState::Running;it->started=Now();it->message=L"Verifying project, browser and task before dispatch.";
    if(!Save(false)){it->state=JobState::Failed;it->message=L"Could not persist execution marker; no submission.";it->finished=Now();Refresh();frame->Status(it->message);return;}
    runningId=it->id;auto copy=*it;
    try{running=std::async(std::launch::async,[copy]{return RunJob(copy);});}
    catch(...){it->state=JobState::Failed;it->message=L"Could not start browser worker; no submission.";it->finished=Now();runningId=0;Save(false);}
    Refresh();frame->Status(L"Browser operation in progress.");
}
bool SchedulerApp::Cancel(uint64_t id){
    for(auto& j:store.jobs)if(j.id==id){
        auto old=j;
        if(!CancelPending(j,Now())){Message(L"Only pending jobs can be cancelled.");return false;}
        if(!Save(false)){j=old;Message(L"Could not persist cancellation.",MB_OK|MB_ICONERROR);return false;}
        Refresh();return true;
    }
    return false;
}
BOOL ProjectDoc::SaveModified(){
    auto pos=GetFirstViewPosition();while(pos)if(!static_cast<ProjectView*>(GetNextView(pos))->FlushEdits())return FALSE;
    return CDocument::SaveModified();
}
bool SchedulerApp::FlushProjects(){
    auto pos=docTemplate->GetFirstDocPosition();while(pos)if(!docTemplate->GetNextDoc(pos)->SaveModified())return false;
    return true;
}
void SchedulerApp::DeleteProject(uint64_t id){
    if(!FlushProjects())return;
    auto p=store.Find(id);if(!p)return;
    size_t pending=0;for(const auto& j:store.jobs)if(j.state==JobState::Pending&&ReferencesProject(j,*p))++pending;
    auto question=L"Delete this project from Scheduler only? ChatGPT projects and conversations are not deleted.";
    std::wstring msg=question;
    if(pending)msg+=L"\n\nWarning: "+std::to_wstring(pending)+L" pending task(s) reference this project. They will remain scheduled unless cancelled separately.";
    if(AfxMessageBox(Cs(msg),MB_YESNO|MB_ICONWARNING)!=IDYES)return;
    auto old=store.projects;std::erase_if(store.projects,[id](const Project& item){return item.id==id;});
    if(!Save()){store.projects=std::move(old);return;}
    auto pos=docTemplate->GetFirstDocPosition();while(pos){
        auto doc=static_cast<ProjectDoc*>(docTemplate->GetNextDoc(pos));
        if(doc->projectId==id){doc->OnCloseDocument();break;}
    }
    Refresh();
}
void SchedulerApp::About(){Message(L"ChatGPT Scheduler 0.2.2\nNative C++20 / MFC MDI.\nIsolated Edge/Chrome and experimental ChatGPT Windows app UI Automation.\nNo credentials stored by the scheduler.");}
void SchedulerApp::InspectApp(){AppDiagnostic(false,false);}
void SchedulerApp::InspectAppDelayed(){
    if(AfxMessageBox(L"After clicking OK, switch to ChatGPT and open the conversation options menu, model slider or model list within five seconds. Leave it open while the read-only inspection runs. Do not select a menu command.",MB_OKCANCEL|MB_ICONINFORMATION)==IDOK)AppDiagnostic(false,false,true);
}
void SchedulerApp::DiscoverAppModels(){
    if(AfxMessageBox(L"Model discovery temporarily changes the model and, if accessible, reasoning effort in the current ChatGPT conversation. It attempts to restore the original settings, but manual restoration may be needed. No prompt is submitted. Choose OK, switch to ChatGPT and open its slider popup (without the chevron). The test waits up to 30 seconds for that popup. Leave ChatGPT foreground until the test finishes.",MB_OKCANCEL|MB_ICONWARNING)==IDOK)AppDiagnostic(false,false,false,true);
}
void SchedulerApp::TestAppSlider(){
    if(AfxMessageBox(L"Start with the ChatGPT model picker CLOSED. The scheduler visits all five Default slider positions, closing and verifying after each arrow, then restores the original position. If Windows does not foreground ChatGPT, switch to it within 15 seconds but do not click the picker. Do not touch the mouse or keyboard during the test. Inspect settings if interrupted. No prompt is submitted.",MB_OKCANCEL|MB_ICONWARNING)==IDOK)AppDiagnostic(false,false,false,false,true);
}
void SchedulerApp::InspectAppMenus(){AppDiagnostic(true,false);}
void SchedulerApp::TestAppComposer(){
    if(AfxMessageBox(L"Confirm the currently open ChatGPT composer is empty. Temporarily insert and clear a fixed diagnostic draft? Do not interact with the app during the test. No message will be sent.",MB_YESNO|MB_ICONQUESTION)==IDYES)AppDiagnostic(false,true);
}
void SchedulerApp::AppDiagnostic(bool menus,bool composer,bool delayed,bool models,bool power){
    if(Busy()){Message(L"Wait for the running job before inspecting.");return;}
    try{auto f=std::async(std::launch::async,[menus,composer,delayed,models,power]{std::wstring m;InspectDesktopApp(m,menus,composer,delayed,models,power);return m;});Message(f.get());}
    catch(...){Message(L"Could not run UI Automation inspection.");}
}
void SchedulerApp::LoginEdge(){std::wstring e;if(!OpenBrowser(Browser::Edge,L"https://chatgpt.com/",e))Message(e,MB_OK|MB_ICONERROR);}
void SchedulerApp::LoginChrome(){std::wstring e;if(!OpenBrowser(Browser::Chrome,L"https://chatgpt.com/",e))Message(e,MB_OK|MB_ICONERROR);}
}

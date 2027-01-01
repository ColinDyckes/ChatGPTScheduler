#pragma once
#include <string>
#include <string_view>
#include <optional>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <cmath>
#include <map>

namespace scheduler {
enum class Browser : int { Edge, Chrome, DesktopApp };
enum class JobState : int { Pending, Running, Submitted, Failed, Uncertain, Cancelled, Missed };
struct Task {
    std::wstring name = L"Project status", prompt = L"Please summarise the outstanding developments.";
    std::wstring model = L"GPT-6.2 Sol", effort = L"Medium";
    bool operator==(const Task&) const = default;
};
struct Project {
    uint64_t id{};
    std::wstring name, projectUrl, chatUrl;
    std::wstring chatgptProjectName;
    std::wstring account=L"Default";
    bool latest = true;
    Browser browser = Browser::Edge;
    std::vector<Task> tasks{Task{}};
    std::wstring delay=L"00:05:00";
    int scheduleMode=0, selectedTask=0;
    int64_t scheduledDate=0; // zero: default five minutes from opening
    bool operator==(const Project&) const = default;
};
struct Job {
    uint64_t id{};
    std::wstring name, projectUrl, chatUrl;
    bool latest{};
    Browser browser{};
    Task task;
    int64_t due{}, started{}, finished{}; // seconds since UTC epoch
    JobState state = JobState::Pending;
    std::wstring message;
    uint64_t projectId=0; // zero in legacy job snapshots
    std::wstring projectName, chatgptProjectName;
};
struct Result { JobState state; std::wstring message; };
struct ChatUrl {
    std::wstring project, conversation, canonical;
};

// CSS class names are whitespace-delimited, not substring matches.
// Only enumerate small discrete ranges with a verified current grid point.
inline std::vector<double> DiscreteEffortPositions(double lo,double hi,double step,double current){
    if(!std::isfinite(lo)||!std::isfinite(hi)||!std::isfinite(step)||!std::isfinite(current)||step<=0||hi<lo)return {};
    double count=(hi-lo)/step,position=(current-lo)/step;
    if(!std::isfinite(count)||!std::isfinite(position)||count>12||position<0||position>count||
       std::abs(count-std::round(count))>1e-6||std::abs(position-std::round(position))>1e-6)return {};
    std::vector<double> points;
    for(int i=0;i<=static_cast<int>(std::round(count));++i)points.push_back(i==static_cast<int>(std::round(count))?hi:lo+i*step);
    return points;
}

inline bool HasClassToken(std::wstring_view classes, std::wstring_view token) {
    constexpr std::wstring_view ws=L" \t\r\n\f";
    if (token.empty() || token.find_first_of(ws)!=token.npos) return false;
    for (auto pos=classes.find_first_not_of(ws);pos!=classes.npos;) {
        auto end=classes.find_first_of(ws,pos);
        if (classes.substr(pos,end==classes.npos?classes.npos:end-pos)==token) return true;
        if (end==classes.npos) break;
        pos=classes.find_first_not_of(ws,end);
    }
    return false;
}

// Diagnostic-only evidence. TextPattern is mandatory; Value/Legacy may be blank
// even on a populated editor. A single provider-added line ending is accepted,
// never arbitrary whitespace, and an empty line ending needs corroboration.
inline bool ComposerEvidence(const std::optional<std::wstring>& value,
                             const std::optional<std::wstring>& legacy,
                             const std::optional<std::wstring>& text,
                             std::wstring_view expected, bool proseMirror=false) {
    if (!text) return false;
    // Confirmed in the installed app: all three interfaces expose a single
    // structural LF when the explicitly confirmed ProseMirror editor is empty.
    // Caller must also verify one disabled Send before touching the editor.
    if (proseMirror && expected.empty() && value && legacy &&
        *value == L"\n" && *legacy == L"\n" && *text == L"\n") return true;
    const auto compatible = [&](const auto& reading) {
        return !reading || reading->empty() || *reading == expected ||
            (proseMirror && !expected.empty() && *reading == std::wstring(expected)+L"\n");
    };
    if (!compatible(value) || !compatible(legacy)) return false;
    if (*text == expected) return true;
    if (*text != std::wstring(expected)+L"\n" && *text != std::wstring(expected)+L"\r\n") return false;
    return !expected.empty() || (value && value->empty()) || (legacy && legacy->empty());
}

// UIA transcript labels may add wrapping whitespace, unlike the composer.
// Compare entire texts, case and punctuation preserved; never use this
// normalisation to validate or alter the actual outgoing draft.
inline bool SubmissionWhitespace(wchar_t c){
    return (c>=L'\t'&&c<=L'\r')||c==L' '||c==0x85||c==0xA0||c==0x1680||
        (c>=0x2000&&c<=0x200A)||c==0x2028||c==0x2029||c==0x202F||c==0x205F||c==0x3000;
}
inline std::wstring NormalizeSubmissionText(std::wstring_view text){
    std::wstring result;
    bool space=false;
    for(wchar_t c:text){
        if(SubmissionWhitespace(c)){space=!result.empty();continue;}
        if(space)result+=L' ';
        result+=c;space=false;
    }
    return result;
}
enum class SubmissionTextMatch { None, Exact, Whitespace };
inline SubmissionTextMatch CompareSubmissionText(std::wstring_view expected,std::wstring_view actual){
    auto normalized=NormalizeSubmissionText(expected);
    if(normalized.empty())return SubmissionTextMatch::None;
    if(expected==actual)return SubmissionTextMatch::Exact;
    return normalized==NormalizeSubmissionText(actual)?SubmissionTextMatch::Whitespace:SubmissionTextMatch::None;
}

// Read-only submission evidence. A successful Invoke is not a delivery
// receipt. Require the verified target and an emptied composer plus either
// a newly exposed matching user turn or a newly active generation control.
struct SubmissionEvidence {
    bool targetVerified=false, composerEmpty=false;
    std::optional<size_t> matchingUserTurns, stopControls;
};
inline bool SubmissionConfirmed(const SubmissionEvidence& before,const SubmissionEvidence& after){
    if(!before.targetVerified||!after.targetVerified||!after.composerEmpty)return false;
    const bool newTurn=before.matchingUserTurns&&after.matchingUserTurns&&
        *after.matchingUserTurns>*before.matchingUserTurns;
    const bool newGeneration=before.stopControls&&after.stopControls&&
        *before.stopControls==0&&*after.stopControls==1;
    return newTurn||newGeneration;
}
inline bool Equal(std::wstring_view a, std::wstring_view b) { return a == b; }
inline bool SafeSegment(std::wstring_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](wchar_t c) {
        return (c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') ||
               (c>=L'0' && c<=L'9') || c==L'-' || c==L'_';
    });
}
inline std::optional<ChatUrl> ParseUrl(std::wstring_view full) {
    constexpr std::wstring_view host=L"https://chatgpt.com/";
    if(!full.starts_with(host) || full.size()>2048) return {};
    auto path=full.substr(host.size());
    auto q=path.find_first_of(L"?#"); if(q!=path.npos) path=path.substr(0,q);
    if(path.ends_with(L"/")) path.remove_suffix(1);
    std::vector<std::wstring_view> p;
    while(!path.empty()) {
        auto i=path.find(L'/'); auto s=path.substr(0,i);
        if(!SafeSegment(s)) return {};
        p.push_back(s); if(i==path.npos) break; path.remove_prefix(i+1);
    }
    ChatUrl u;
    if(p.size()==3 && p[0]==L"g" && p[1].starts_with(L"g-p-") && p[2]==L"project") {
        u.project=p[1]; u.canonical=std::wstring(host)+L"g/"+u.project+L"/project";
    } else if(p.size()==4 && p[0]==L"g" && p[1].starts_with(L"g-p-") && p[2]==L"c") {
        u.project=p[1]; u.conversation=p[3]; u.canonical=std::wstring(host)+L"g/"+u.project+L"/c/"+u.conversation;
    } else if(p.size()==2 && p[0]==L"c") {
        u.conversation=p[1]; u.canonical=std::wstring(host)+L"c/"+u.conversation;
    } else return {};
    return u;
}
inline std::wstring_view ProjectIdentity(std::wstring_view s) {
    // The immutable g-p- + 32 hex identifier may be followed by a display slug.
        if(s.size()>=36 && s.starts_with(L"g-p-")) {
            auto id=s.substr(4,32);
            if(std::all_of(id.begin(),id.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F');})
               && (s.size()==36 || s[36]==L'-')) return s.substr(0,36);
        }
        return s;
}
inline bool SameProject(const ChatUrl& a,const ChatUrl& b) {
    return !a.project.empty() && !b.project.empty() && ProjectIdentity(a.project)==ProjectIdentity(b.project);
}
// Case-insensitive ASCII and collapsed whitespace for diagnostic title
// matching only (never an identity assertion or permission to send).
inline std::wstring NormalizeDiagnosticTitle(std::wstring_view title){
    std::wstring out;bool space=false;
    for(wchar_t c:title){
        if(c==L' '||c==L'\t'||c==L'\r'||c==L'\n'||c==0xA0){space=!out.empty();continue;}
        if(space){out+=L' ';space=false;}
        if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';
        out+=c;
    }
    return out;
}
inline bool DiagnosticTitleMatch(std::wstring_view first,std::wstring_view second){
    auto a=NormalizeDiagnosticTitle(first),b=NormalizeDiagnosticTitle(second);
    return !a.empty()&&a==b;
}
// Caller must supply the distinct rows of the verified project scope only.
// Equal titles on distinct controls remain ambiguous, including case/space variants.
inline size_t CountScopedConversationTitleMatches(const std::vector<std::wstring>& titles,std::wstring_view name){
    return static_cast<size_t>(std::count_if(titles.begin(),titles.end(),[&](const auto& title){return DiagnosticTitleMatch(title,name);}));
}
// Diagnostic evidence only: no partial-title match can authorise a task.
// A recognised application suffix is reported separately from equality.
enum class DocumentTitleRelation { Unavailable, Exact, Normalized, AppSuffix, Different };
inline DocumentTitleRelation CompareDocumentTitle(std::wstring_view document,std::wstring_view row){
    const auto a=NormalizeDiagnosticTitle(document),b=NormalizeDiagnosticTitle(row);
    if(a.empty()||b.empty())return DocumentTitleRelation::Unavailable;
    if(document==row)return DocumentTitleRelation::Exact;
    if(a==b)return DocumentTitleRelation::Normalized;
    for(std::wstring_view suffix:{L" - chatgpt",L" | chatgpt",L" — chatgpt"})
        if(a.size()>suffix.size()&&a.ends_with(suffix)&&std::wstring_view(a).substr(0,a.size()-suffix.size())==b)
            return DocumentTitleRelation::AppSuffix;
    return DocumentTitleRelation::Different;
}
// Title evidence is only one part of the native Latest structural contract.
// Require a genuinely different source title or affirmative row selection.
// Destination equality must be exact; never authorize with a suffix or
// normalized match alone.
inline bool StructuralLatestTitleEvidence(std::wstring_view before,std::wstring_view after,
                                         std::wstring_view row,bool positiveSelection){
    const auto source=CompareDocumentTitle(before,row);
    return (source==DocumentTitleRelation::Different||
        (source!=DocumentTitleRelation::Unavailable&&positiveSelection))&&
        CompareDocumentTitle(after,row)==DocumentTitleRelation::Exact;
}
// Registered clipboard names with documented/common HGLOBAL payloads only.
inline bool SupportedClipboardGlobalName(std::wstring_view name){
    for(auto known:{L"HTML Format",L"Rich Text Format",L"Rich Text Format Without Objects",
        L"UniformResourceLocator",L"UniformResourceLocatorW",L"PNG",L"JFIF",
        L"Preferred DropEffect",L"FileName",L"FileNameW",
        L"CanIncludeInClipboardHistory",L"CanUploadToCloudClipboard",
        L"ExcludeClipboardContentFromMonitorProcessing",L"Chromium Web Custom MIME Data Format",
        L"Chromium Web Source URL"})
        if(name==known)return true;
    return false;
}
// Interior candidate offsets, favouring the text side rather than the
// trailing action controls. Each point still requires live UIA hit proof.
inline std::vector<int> SidebarTextOffsets(int width){
    std::vector<int> result;
    if(width<4)return result;
    for(int percent:{25,15,35,45,55,8}){
        int x=static_cast<int>(static_cast<int64_t>(width)*percent/100);
        if(x>0&&x<width-1&&std::find(result.begin(),result.end(),x)==result.end())result.push_back(x);
    }
    return result;
}
inline bool CopyConversationLinkLabel(std::wstring_view name){
    auto n=NormalizeDiagnosticTitle(name);
    return n==L"copy link"||n==L"copy conversation link"||n==L"copy chat link";
}
// Only diagnostic categories are exported, never the actual document address.
inline const wchar_t* UrlKind(const std::optional<std::wstring>& value) {
    if(!value)return L"unavailable";
    if(value->empty())return L"empty";
    if(auto u=ParseUrl(*value))return u->project.empty()?L"unscoped-conversation":u->conversation.empty()?L"project-page":L"scoped-conversation";
    if(value->starts_with(L"https://chatgpt.com/"))return L"chatgpt-other-path";
    if(value->starts_with(L"https://")||value->starts_with(L"http://"))return L"other-http-url";
    if(value->starts_with(L"file:"))return L"file-url";
    if(value->starts_with(L"app:")||value->starts_with(L"chatgpt:"))return L"app-url";
    if(value->starts_with(L"/")||value->starts_with(L"#"))return L"relative-route";
    return L"other-noncanonical-value";
}
// Never include arbitrary titles, transcript list items or user text in logs.
inline bool SafeDiagnosticLabel(std::wstring_view name) {
    constexpr std::wstring_view labels[]={L"Projects",L"Recents",L"Select ChatGPT model",L"Model selector",L"Reasoning effort",
        L"Send",L"Send message",L"Send prompt",L"ChatGPT",L"Codex",L"Show more",L"New project",L"New chat",
        L"Close sidebar",L"Open sidebar",L"Expand sidebar",L"Minimize",L"Maximize",L"Close",L"Auto",L"Instant",
        L"Copy link",L"Copy Link",L"Copy conversation link",L"Copy chat link",L"More options",L"Conversation options",L"Chat options",L"More actions",L"Share",
        L"Thinking",L"Pro",L"Fast",L"Standard",L"Extended",L"Low",L"Medium",L"High",L"Extra High",L"Light",L"Lite",
        L"Sol",L"Luna",L"Astra",L"Terra",L"Max",L"Maximum",L"Select model",L"Default",L"Older models",L"Power",L"Configure",L"More models",L"Reasoning",L"Select reasoning effort",L"Chat",L"Work"};
    for(auto s:labels)if(name==s)return true;
    if(name.empty()||name.size()>64)return false;
    // Model labels may combine a numeric GPT version, named family and effort.
    bool family=false,version=false,gpt=false;
    while(!name.empty()){
        auto at=name.find(L' ');auto token=name.substr(0,at);
        bool numeric=false;auto n=token;if(n.starts_with(L"GPT-")){gpt=true;n.remove_prefix(4);}
        if(!n.empty()&&n.size()<=8&&n.front()>=L'0'&&n.front()<=L'9')numeric=std::all_of(n.begin(),n.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||c==L'.';});
        if(numeric)version=true;
        else if(token==L"Sol"||token==L"Luna"||token==L"Astra"||token==L"Terra")family=true;
        else if(token==L"GPT")gpt=true;
        else if(token!=L"GPT"&&token!=L"Instant"&&token!=L"Thinking"&&token!=L"Pro"&&token!=L"Work"&&token!=L"Light"&&token!=L"Lite"&&token!=L"Low"&&token!=L"Medium"&&token!=L"High"&&token!=L"Extra"&&token!=L"Fast"&&token!=L"Standard"&&token!=L"Extended"&&token!=L"Max"&&token!=L"Maximum")return false;
        if(at==name.npos)break;
        name.remove_prefix(at+1);
    }
    return family||(gpt&&version);
}
// Default Power slider positions, in the reported left-to-right order.
// Only exact visible labels are accepted; each individual step is checked.
inline std::optional<int> DefaultSliderPosition(std::wstring_view labels) {
    constexpr std::wstring_view names[]={L"Instant",L"6.2 Sol / Medium",L"6.2 Sol / High",L"6.3 Astra / Light",L"6.3 Astra / Medium"};
    for(int i=0;i<5;++i) {
        if(labels==names[i])return i;
        if(i && labels.starts_with(L"GPT-") && labels.substr(4)==names[i])return i;
    }
    return {};
}
inline std::optional<int> DefaultSliderTask(std::wstring_view model,std::wstring_view effort) {
    if(model==L"GPT-6.2 Sol"||model==L"6.2 Sol"){
        if(effort==L"Instant")return 0;
        if(effort==L"Medium")return 1;
        if(effort==L"High")return 2;
    }
    if(model==L"GPT-6.3 Astra"||model==L"6.3 Astra"){
        if(effort==L"Light")return 3;
        if(effort==L"Medium")return 4;
    }
    return {};
}
// A scoped conversation URL identifies its project just as a project-page URL does.
inline std::optional<ChatUrl> ProjectPage(std::wstring_view url){
    auto p=ParseUrl(url);
    if(!p||p->project.empty())return {};
    p->conversation.clear();
    p->canonical=L"https://chatgpt.com/g/"+p->project+L"/project";
    return p;
}
// Private catalogue. Project identity comes from observed scoped URLs, not titles.
// Unknown project names stay empty; partial imports never erase a known name.
struct ImportedProject { std::wstring name, url; };
struct ImportedChat { std::wstring name, url, projectUrl; };
struct ImportedCatalog {
    std::vector<ImportedProject> projects;
    std::vector<ImportedChat> chats;
    bool AddProject(std::wstring name, std::wstring url) {
        auto root=ProjectPage(url);
        if(!root||name.size()>4096||name.find(L'\0')!=name.npos)return false;
        for(auto& p:projects)if(auto old=ProjectPage(p.url);old&&SameProject(*old,*root)){
            if(!name.empty()){p.name=std::move(name);p.url=root->canonical;}
            return true;
        }
        if(projects.size()>=5000)return false;
        projects.push_back({std::move(name),root->canonical});return true;
    }
    bool AddChat(std::wstring name,std::wstring url,std::wstring parent={}) {
        auto u0=ParseUrl(url);
        if(!u0||u0->conversation.empty()||name.empty()||name.size()>4096||name.find(L'\0')!=name.npos)return false;
        struct Entry { std::wstring name; ChatUrl url; };
        auto c=Entry{std::move(name),std::move(*u0)};
        auto scoped=ProjectPage(c.url.canonical), claimed=ProjectPage(parent);
        if(!parent.empty()&&(!claimed||(scoped&&!SameProject(*scoped,*claimed))))return false;
        auto root=scoped?scoped:claimed;
        for(auto& old:chats)if(auto u=ParseUrl(old.url);u&&u->conversation==c.url.conversation){
            auto oldRoot=ProjectPage(old.projectUrl);
            if(oldRoot&&root&&!SameProject(*oldRoot,*root))return false;
            if(root&&!AddProject(L"",root->canonical))return false;
            if(root)old.projectUrl=root->canonical;
            if(!u->project.empty()&&c.url.project.empty())old.name=c.name;
            else {old.name=c.name;old.url=c.url.canonical;}
            return true;
        }
        if(chats.size()>=100000)return false;
        if(root&&!AddProject(L"",root->canonical))return false;
        chats.push_back({c.name,c.url.canonical,root?root->canonical:L""});return true;
    }
};
inline bool InCatalogProject(const ImportedChat& chat,std::wstring_view project){
    if(project.empty())return true; // None permits any explicitly selected conversation.
    auto a=ProjectPage(chat.projectUrl),b=ProjectPage(project);
    return a&&b&&SameProject(*a,*b);
}
// Presentation only: group by verified catalogue membership, never by title.
struct CatalogGroup {
    std::wstring projectId, label;
    std::vector<size_t> chats;
};
inline std::vector<CatalogGroup> GroupCatalogChats(const ImportedCatalog& catalog) {
    std::map<std::wstring,CatalogGroup> groups;
    for(const auto& p:catalog.projects)if(auto u=ProjectPage(p.url)){
        std::wstring id(ProjectIdentity(u->project));
        groups.try_emplace(id,CatalogGroup{id,(p.name.empty()?L"Unnamed project":p.name)+L" ["+id.substr(4,8)+L"]",{}});
    }
    for(size_t i=0;i<catalog.chats.size();++i){
        const auto& c=catalog.chats[i];auto u=ParseUrl(c.url);
        if(!u||u->conversation.empty())continue;
        auto root=ProjectPage(c.projectUrl);
        std::wstring id=root?std::wstring(ProjectIdentity(root->project)):L"";
        auto& g=groups.try_emplace(id,CatalogGroup{id,id.empty()?L"Unassigned conversations":L"Unnamed project ["+id.substr(4,8)+L"]",{}}).first->second;
        g.chats.push_back(i);
    }
    std::vector<CatalogGroup> result;
    for(auto& [id,g]:groups)if(!g.chats.empty())result.push_back(std::move(g));
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){
        if(a.projectId.empty()!=b.projectId.empty())return !a.projectId.empty();
        if(a.label!=b.label)return a.label<b.label;
        return a.projectId<b.projectId;
    });
    return result;
}
 // Direct mode has no membership constraint beyond any project encoded in the
 // conversation URL itself. An unscoped URL identifies the conversation, not a project.
inline bool SameDirectConversation(const ChatUrl& wanted,const ChatUrl& actual){
    return !wanted.conversation.empty() && wanted.conversation==actual.conversation &&
        (wanted.project.empty() || SameProject(wanted,actual));
}
// Clipboard evidence is intentionally stricter than the older URL catalogue:
 // a copied link must contain an actual UUID and any requested project scope.
inline bool ConversationUuid(std::wstring_view value){
    if(value.size()!=36)return false;
    for(size_t i=0;i<value.size();++i){
        const auto c=value[i];
        if(i==8||i==13||i==18||i==23){if(c!=L'-')return false;}
        else if(!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F')))return false;
    }
    return true;
}
inline bool CopiedConversationMatches(const ChatUrl& wanted,std::wstring_view copied){
    auto actual=ParseUrl(copied);
    if(!actual||!ConversationUuid(wanted.conversation)||!ConversationUuid(actual->conversation))return false;
    return SameDirectConversation(wanted,*actual);
}
inline bool PositiveConversationSelection(std::optional<bool> selected,std::optional<bool> legacy){
    return (selected==true||legacy==true)&&!(selected.has_value()&&legacy.has_value()&&*selected!=*legacy);
}
inline bool ValidJob(const Job& job) {
    if(job.task.prompt.empty() || job.task.model.empty() || job.task.effort.empty() || job.task.prompt.size()>32000)return false;
    if(job.projectUrl.empty()){
        auto c=ParseUrl(job.chatUrl);
        return job.browser==Browser::DesktopApp && !job.latest && c && !c->conversation.empty();
    }
    auto p=ParseUrl(job.projectUrl);
    if(!p || p->project.empty() || !p->conversation.empty()) return false;
    if(job.latest) return true;
    auto c=ParseUrl(job.chatUrl);
    // Unscoped links are permitted only after a visible project-page membership check.
    return c && !c->conversation.empty() && (c->project.empty()?job.browser!=Browser::DesktopApp:SameProject(*p,*c));
}
// A specific native target is navigated directly only after validating its
// original scope. Keep a scoped conversation URL intact for runtime verification.
inline void UseDirectNativeSpecific(Job& job){
    if(job.browser!=Browser::DesktopApp||job.latest||job.projectUrl.empty())return;
    if(ValidJob(job))job.projectUrl.clear();
}
inline std::optional<int64_t> ParseDelay(std::wstring_view text){
    int n[3]{},part=0,digits=0;for(wchar_t c:text){
        if(c==L':'){if(digits==0||part>=2)return {};part++;digits=0;continue;}
        if(c<L'0'||c>L'9'||++digits>(part==0?3:2))return {};
        n[part]=n[part]*10+static_cast<int>(c-L'0');
    }
    if(part!=2||!digits||n[1]>59||n[2]>59||n[0]+n[1]+n[2]==0)return {};
    return static_cast<int64_t>(n[0])*3600+n[1]*60+n[2];
}
inline bool CancelPending(Job& job,int64_t now){
    if(job.state!=JobState::Pending)return false;
    job.state=JobState::Cancelled;job.finished=now;job.message=L"Cancelled before execution.";return true;
}
inline bool ReferencesProject(const Job& job,const Project& project){
    if(job.projectId)return job.projectId==project.id;
    auto a=ProjectPage(job.projectUrl),b=ProjectPage(project.projectUrl);
    return (a&&b&&SameProject(*a,*b))||job.name.starts_with(project.name+L" / ");
}
inline void RecoverJob(Job& job,int64_t now) {
    if(job.state==JobState::Running) {job.state=JobState::Uncertain;job.message=L"Previous execution interrupted; inspect chat. Never retried.";}
    else if(job.state==JobState::Pending && job.due<now) {job.state=JobState::Missed;job.message=L"Due while application was closed; reschedule explicitly.";}
}
inline const wchar_t* StateName(JobState s) {
    switch(s){case JobState::Pending:return L"Pending";case JobState::Running:return L"Running";case JobState::Submitted:return L"Submitted";case JobState::Failed:return L"Stopped";case JobState::Uncertain:return L"Uncertain";case JobState::Cancelled:return L"Cancelled";case JobState::Missed:return L"Missed";default:return L"Unknown";}
}
}

#pragma once
#include <string>
#include <string_view>
#include <optional>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace scheduler {
enum class Browser : int { Edge, Chrome, DesktopApp };
enum class JobState : int { Pending, Running, Submitted, Failed, Uncertain, Cancelled, Missed };
struct Task {
    std::wstring name = L"Project status", prompt = L"Please summarise the outstanding developments.";
    std::wstring model = L"GPT-6.2 Sol", effort = L"Medium";
};
struct Project {
    uint64_t id{};
    std::wstring name, projectUrl, chatUrl;
    bool latest = true;
    Browser browser = Browser::Edge;
    std::vector<Task> tasks{Task{}};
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
};
struct Result { JobState state; std::wstring message; };
struct ChatUrl {
    std::wstring project, conversation, canonical;
};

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
inline bool SameProject(const ChatUrl& a,const ChatUrl& b) {
    // The immutable g-p- + 32 hex identifier may be followed by a display slug.
    auto key=[](std::wstring_view s) {
        if(s.size()>=36 && s.starts_with(L"g-p-")) {
            auto id=s.substr(4,32);
            if(std::all_of(id.begin(),id.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F');})
               && (s.size()==36 || s[36]==L'-')) return s.substr(0,36);
        }
        return s;
    };
    return !a.project.empty() && !b.project.empty() && key(a.project)==key(b.project);
}
inline bool ValidJob(const Job& job) {
    auto p=ParseUrl(job.projectUrl);
    if(!p || p->project.empty() || !p->conversation.empty() || job.task.prompt.empty() ||
       job.task.model.empty() || job.task.effort.empty() || job.task.prompt.size()>32000) return false;
    if(job.latest) return true;
    auto c=ParseUrl(job.chatUrl);
    // Unscoped links are permitted only after a visible project-page membership check.
    return c && !c->conversation.empty() && (c->project.empty()?job.browser!=Browser::DesktopApp:SameProject(*p,*c));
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
inline void RecoverJob(Job& job,int64_t now) {
    if(job.state==JobState::Running) {job.state=JobState::Uncertain;job.message=L"Previous execution interrupted; inspect chat. Never retried.";}
    else if(job.state==JobState::Pending && job.due<now) {job.state=JobState::Missed;job.message=L"Due while application was closed; reschedule explicitly.";}
}
inline const wchar_t* StateName(JobState s) {
    switch(s){case JobState::Pending:return L"Pending";case JobState::Running:return L"Running";case JobState::Submitted:return L"Submitted";case JobState::Failed:return L"Stopped";case JobState::Uncertain:return L"Uncertain";case JobState::Cancelled:return L"Cancelled";case JobState::Missed:return L"Missed";default:return L"Unknown";}
}
}

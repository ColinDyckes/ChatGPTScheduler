#include "../src/Core.h"
#include <cassert>
#include <iostream>
using namespace scheduler;
int main(){
    const auto p=ParseUrl(L"https://chatgpt.com/g/g-p-0123456789abcdef0123456789abcdef-example/project");
    const auto c=ParseUrl(L"https://chatgpt.com/g/g-p-0123456789abcdef0123456789abcdef-new/c/abc");
    assert(p&&c&&SameProject(*p,*c));
    assert(!ParseUrl(L"https://chatgpt.com.evil/g/g-p-abc/project"));
    assert(!ParseUrl(L"https://chatgpt.com/g/g-p-abc/../c/abc"));
    assert(!ParseUrl(L"http://chatgpt.com/g/g-p-abc/project"));
    assert(!ParseUrl(L"https://chatgpt.com/g/g-p-abc/c/abc%2Fdef"));
    Job j{};j.projectUrl=p->canonical;j.chatUrl=c->canonical;j.latest=false;
    assert(ValidJob(j));j.chatUrl=L"https://chatgpt.com/g/g-p-other/c/abc"; assert(!ValidJob(j));
    j.chatUrl=L"https://chatgpt.com/c/abc";assert(ValidJob(j));
    static_assert(static_cast<int>(Browser::Edge)==0 && static_cast<int>(Browser::Chrome)==1 && static_cast<int>(Browser::DesktopApp)==2);
    j.browser=Browser::DesktopApp;assert(!ValidJob(j));j.chatUrl=c->canonical;assert(ValidJob(j));
    j.latest=true;assert(ValidJob(j));j.latest=false;
    j.task.prompt.clear();assert(!ValidJob(j));
    j.state=JobState::Running;RecoverJob(j,100);assert(j.state==JobState::Uncertain);
    j.state=JobState::Pending;j.due=99;RecoverJob(j,100);assert(j.state==JobState::Missed);
    j.state=JobState::Pending;j.due=101;RecoverJob(j,100);assert(j.state==JobState::Pending);
    assert(ParseDelay(L"00:05:00")==300);assert(ParseDelay(L"1:02:03")==3723);assert(!ParseDelay(L"00:60:00"));assert(!ParseDelay(L"-1:00:00"));assert(!ParseDelay(L"00:00:00"));assert(!ParseDelay(L"1:2:3junk"));
    assert(std::wstring_view(UrlKind(c->canonical))==L"scoped-conversation");
    assert(std::wstring_view(UrlKind(L"app://private/path"))==L"app-url");
    assert(SafeDiagnosticLabel(L"Select ChatGPT model"));assert(SafeDiagnosticLabel(L"GPT-6.2 Sol Medium"));
    assert(SafeDiagnosticLabel(L"Power"));
    assert(!SafeDiagnosticLabel(L"Private Power project"));
    assert(SafeDiagnosticLabel(L"Select model"));assert(SafeDiagnosticLabel(L"Default"));
    assert(SafeDiagnosticLabel(L"Older models"));assert(SafeDiagnosticLabel(L"GPT-6.1 Terra"));
    assert(SafeDiagnosticLabel(L"6.2 Sol Medium"));assert(SafeDiagnosticLabel(L"6.3 Astra Light"));
    assert(!SafeDiagnosticLabel(L"Private Terra project"));
    assert(!SafeDiagnosticLabel(L"Private chat title or transcript"));assert(!SafeDiagnosticLabel(L"123456789"));assert(!SafeDiagnosticLabel(L"https://chatgpt.com/c/secret"));
    // Diagnostic-only composer evidence: never ignore genuine whitespace drafts.
    const std::wstring sample=L"Scheduler diagnostic draft (not submitted)";
    assert(ComposerEvidence(L"", L"", L"", L""));
    // V0.1.4 device: all three providers return exactly one LF on an empty editor.
    assert(ComposerEvidence(L"\n", L"\n", L"\n", L"", true));
    assert(!ComposerEvidence(L"\n", L"\n", L"\n", L"", false));
    assert(!ComposerEvidence(L"\n", {}, L"\n", L"", true));
    assert(!ComposerEvidence(L"\n", L"\n", L"\n\n", L"", true));
    assert(!ComposerEvidence(L"\n", L"x", L"\n", L"", true));
    assert(ComposerEvidence(sample+L"\n", sample+L"\n", sample+L"\n", sample, true));
    assert(!ComposerEvidence(sample+L"\n\n",sample+L"\n",sample+L"\n",sample, true));
    assert(ComposerEvidence(L"", {}, L"\r\n", L""));
    assert(!ComposerEvidence({}, {}, L"\n", L""));
    assert(!ComposerEvidence(L"", L"", {}, L""));
    assert(!ComposerEvidence(L" ", L"", L"\n", L""));
    assert(!ComposerEvidence(L"", L"", L"\n\n", L""));
    assert(!ComposerEvidence(L"", L"", L"\u200B", L""));
    assert(ComposerEvidence(sample, {}, sample+L"\n", sample));
    assert(ComposerEvidence(L"", {}, sample, sample));
    assert(!ComposerEvidence(sample, L"different", sample, sample));
    assert(!ComposerEvidence(sample, sample, sample+L" ", sample));
    // The populated editor may acquire extra CSS classes.
    assert(HasClassToken(L"ProseMirror", L"ProseMirror"));
    assert(HasClassToken(L"editor ProseMirror focused", L"ProseMirror"));
    assert(HasClassToken(L"\tProseMirror\nfocused", L"ProseMirror"));
    assert(!HasClassToken(L"notProseMirror ProseMirrorExtra", L"ProseMirror"));
    assert(!HasClassToken(L"", L"ProseMirror"));
    assert(!HasClassToken(L"ProseMirror", L""));
    assert(DiscreteEffortPositions(0,4,1,1).size()==5);
    assert(DiscreteEffortPositions(1,3,1,2).size()==3);
    assert(DiscreteEffortPositions(0,1,0.25,0.5).size()==5);
    assert(DiscreteEffortPositions(0,100,1,1).empty());
    assert(DiscreteEffortPositions(0,4,0,1).empty());
    assert(DiscreteEffortPositions(0,4,1,1.5).empty());
    assert(DiscreteEffortPositions(0,4,3,0).empty());
    assert(DefaultSliderPosition(L"Instant")==0);
    assert(DefaultSliderPosition(L"6.2 Sol / Medium")==1);
    assert(DefaultSliderPosition(L"GPT-6.2 Sol / High")==2);
    assert(DefaultSliderPosition(L"6.3 Astra / Light")==3);
    assert(DefaultSliderPosition(L"6.3 Astra / Medium")==4);
    assert(!DefaultSliderPosition(L"Instant / Medium"));
    assert(!DefaultSliderPosition(L"6.2 Sol / Low"));
    assert(!DefaultSliderPosition(L"6.2 Sol / Medium / High"));
    assert(!DefaultSliderPosition(L"GPT-6.2 Sol / Instant"));
    assert(DefaultSliderTask(L"GPT-6.2 Sol",L"Instant")==0);
    assert(DefaultSliderTask(L"GPT-6.2 Sol",L"Medium")==1);
    assert(DefaultSliderTask(L"GPT-6.2 Sol",L"High")==2);
    assert(DefaultSliderTask(L"GPT-6.3 Astra",L"Light")==3);
    assert(DefaultSliderTask(L"GPT-6.3 Astra",L"Medium")==4);
    assert(!DefaultSliderTask(L"GPT-6.3 Astra",L"Instant"));
    assert(!DefaultSliderTask(L"GPT-6.2 Sol",L"Low"));
    assert(ProjectPage(c->canonical)->conversation.empty());
    assert(SameProject(*ProjectPage(c->canonical),*p));
    assert(!ProjectPage(L"https://chatgpt.com/c/abc"));
    std::cout<<"core URL and recovery tests passed\n";
}

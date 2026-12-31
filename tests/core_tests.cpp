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
    // Direct targets without a project page are supported by the native app only.
    Job direct=j;direct.projectUrl.clear();direct.latest=false;
    direct.chatUrl=L"https://chatgpt.com/c/abc";
    for(auto backend:{Browser::Edge,Browser::Chrome,Browser::DesktopApp}){
        direct.browser=backend;assert(ValidJob(direct)==(backend==Browser::DesktopApp));
        direct.latest=true;assert(!ValidJob(direct));direct.latest=false;
    }
    auto unscoped=ParseUrl(direct.chatUrl);
    assert(unscoped&&SameDirectConversation(*unscoped,*c));
    assert(!SameDirectConversation(*c,*unscoped)); // scoped direct must prove membership
    auto wrong=ParseUrl(L"https://chatgpt.com/c/other");
    assert(wrong&&!SameDirectConversation(*unscoped,*wrong));
    assert(!SameDirectConversation(*unscoped,*p));
    auto uuid=ParseUrl(L"https://chatgpt.com/c/01234567-89ab-cdef-0123-456789abcdef");
    assert(uuid&&ConversationUuid(uuid->conversation));
    assert(CopiedConversationMatches(*uuid,L"https://chatgpt.com/c/01234567-89ab-cdef-0123-456789abcdef?source=copy"));
    assert(CopiedConversationMatches(*uuid,L"https://chatgpt.com/g/g-p-example/c/01234567-89ab-cdef-0123-456789abcdef"));
    assert(!CopiedConversationMatches(*uuid,L"https://chatgpt.com/c/01234567-89ab-cdef-0123-456789abcdee"));
    assert(!CopiedConversationMatches(*uuid,L"https://chatgpt.com.evil/c/01234567-89ab-cdef-0123-456789abcdef"));
    assert(!CopiedConversationMatches(*uuid,L"https://chatgpt.com/share/01234567-89ab-cdef-0123-456789abcdef"));
    assert(!CopiedConversationMatches(*unscoped,L"https://chatgpt.com/c/abc"));
    auto scopedUuid=ParseUrl(L"https://chatgpt.com/g/g-p-example/c/01234567-89ab-cdef-0123-456789abcdef");
    assert(scopedUuid&&CopiedConversationMatches(*scopedUuid,scopedUuid->canonical));
    assert(!CopiedConversationMatches(*scopedUuid,uuid->canonical));
    assert(!CopiedConversationMatches(*scopedUuid,L"https://chatgpt.com/g/g-p-other/c/01234567-89ab-cdef-0123-456789abcdef"));
    assert(!ConversationUuid(L"01234567-89ab-cdef-0123-456789abcdeg"));
    assert(PositiveConversationSelection(true,{}));
    assert(PositiveConversationSelection({},true));
    assert(PositiveConversationSelection(true,true));
    assert(!PositiveConversationSelection(false,true));
    assert(!PositiveConversationSelection(true,false));
    assert(!PositiveConversationSelection({},{}));
    assert(!PositiveConversationSelection(false,false));
    direct.chatUrl=c->canonical;assert(ValidJob(direct));
    direct.projectUrl=L"invalid";assert(!ValidJob(direct));
    direct.projectUrl.clear();direct.chatUrl=p->canonical;assert(!ValidJob(direct));
    direct.chatUrl=L"https://chatgpt.com.evil/c/abc";assert(!ValidJob(direct));
    direct.chatUrl=unscoped->canonical;direct.task.prompt.clear();assert(!ValidJob(direct));
    // Project selection + specific conversation uses the same strict direct
    // resolver, preserving the scoped conversation and never dropping a mismatch.
    Job selected=j;selected.latest=false;selected.chatUrl=c->canonical;
    UseDirectNativeSpecific(selected);assert(selected.projectUrl.empty()&&ValidJob(selected));
    selected=j;selected.latest=false;selected.chatUrl=L"https://chatgpt.com/g/g-p-other/c/abc";
    UseDirectNativeSpecific(selected);assert(!selected.projectUrl.empty()&&!ValidJob(selected));
    selected=j;selected.latest=true;UseDirectNativeSpecific(selected);assert(!selected.projectUrl.empty());
    ImportedCatalog cat;
    assert(cat.AddChat(L"Example chat",c->canonical));
    assert(cat.projects.size()==1&&cat.projects.front().name.empty());
    assert(cat.AddProject(L"Example project",p->canonical));
    assert(cat.AddProject(L"",c->canonical)); // partial import cannot remove name
    assert(cat.projects.size()==1&&cat.projects.front().name==L"Example project");
    assert(cat.AddChat(L"Renamed chat",L"https://chatgpt.com/c/abc"));
    assert(cat.chats.size()==1&&cat.chats.front().url==c->canonical);
    assert(cat.chats.front().name==L"Renamed chat");
    assert(InCatalogProject(cat.chats.front(),p->canonical));
    assert(!InCatalogProject(cat.chats.front(),L"https://chatgpt.com/g/g-p-other/project"));
    assert(!cat.AddChat(L"Conflicting",L"https://chatgpt.com/g/g-p-other/c/abc"));
    assert(!cat.AddChat(L"Conflicting",c->canonical,L"https://chatgpt.com/g/g-p-other/project"));
    assert(cat.AddChat(L"No project",L"https://chatgpt.com/c/other"));
    assert(InCatalogProject(cat.chats.back(),L"")&&!InCatalogProject(cat.chats.back(),p->canonical));
    assert(!cat.AddChat(L"Invalid",L"https://chatgpt.com.evil/c/other"));
    assert(cat.chats.size()==2);
    assert(cat.AddChat(L"Second example",L"https://chatgpt.com/g/g-p-0123456789abcdef0123456789abcdef-renamed/c/second"));
    assert(cat.AddChat(L"Unnamed chat",L"https://chatgpt.com/g/g-p-other/c/third"));
    assert(cat.AddChat(L"Same title",L"https://chatgpt.com/g/g-p-another/c/fourth"));
    assert(cat.AddProject(L"Example project",L"https://chatgpt.com/g/g-p-another/project"));
    auto groups=GroupCatalogChats(cat);
    assert(groups.size()==4);
    assert(groups[0].projectId==L"g-p-0123456789abcdef0123456789abcdef");
    assert(groups[0].chats.size()==2&&groups[0].chats[0]==0&&groups[0].chats[1]==2);
    assert(groups[1].projectId==L"g-p-another"&&groups[1].chats[0]==4);
    assert(groups[2].projectId==L"g-p-other"&&groups[2].label.starts_with(L"Unnamed project"));
    assert(groups[3].projectId.empty()&&groups[3].chats[0]==1);
    assert(cat.AddProject(L"Known now",L"https://chatgpt.com/g/g-p-other/project"));
    groups=GroupCatalogChats(cat);
    assert(groups[2].label.starts_with(L"Known now")&&groups[2].chats[0]==3);

    j.task.prompt.clear();assert(!ValidJob(j));
    j.state=JobState::Running;RecoverJob(j,100);assert(j.state==JobState::Uncertain);
    j.state=JobState::Pending;j.due=99;RecoverJob(j,100);assert(j.state==JobState::Missed);
    j.state=JobState::Pending;j.due=101;RecoverJob(j,100);assert(j.state==JobState::Pending);
    Project config;config.id=42;config.name=L"Example";config.projectUrl=p->canonical;
    assert(config.delay==L"00:05:00"&&config.scheduleMode==0&&config.selectedTask==0&&config.scheduledDate==0);
    Job pending;pending.projectId=42;pending.name=L"Example / Task";pending.projectUrl=p->canonical;pending.task=config.tasks[0];pending.due=200;
    assert(ReferencesProject(pending,config));config.name=L"Renamed";assert(ReferencesProject(pending,config));
    config.delay=L"00:12:00";config.tasks[0].prompt=L"Changed";assert(pending.task.prompt!=config.tasks[0].prompt&&pending.due==200);
    assert(CancelPending(pending,100));assert(pending.state==JobState::Cancelled&&pending.finished==100);
    assert(!CancelPending(pending,101)&&pending.finished==100);RecoverJob(pending,300);assert(pending.state==JobState::Cancelled);
    pending.projectId=0;assert(ReferencesProject(pending,config));pending.state=JobState::Running;assert(!CancelPending(pending,100));
    assert(ParseDelay(L"00:05:00")==300);assert(ParseDelay(L"1:02:03")==3723);assert(!ParseDelay(L"00:60:00"));assert(!ParseDelay(L"-1:00:00"));assert(!ParseDelay(L"00:00:00"));assert(!ParseDelay(L"1:2:3junk"));
    assert(DiagnosticTitleMatch(L"  Example  Project\n",L"example project"));
    assert(!DiagnosticTitleMatch(L"Example Project other",L"Example Project"));
    assert(!DiagnosticTitleMatch(L"",L" "));
    assert(CountScopedConversationTitleMatches({L"Latest chat",L"Earlier chat"},L"Latest chat")==1);
    assert(CountScopedConversationTitleMatches({L"Latest chat",L" latest  CHAT "},L"Latest chat")==2);
    assert(CountScopedConversationTitleMatches({L"Latest chat",L"Latest chat"},L"Latest chat")==2);
    assert(CountScopedConversationTitleMatches({L"Earlier chat"},L"Latest chat")==0);
    assert(CompareDocumentTitle(L"Example chat",L"Example chat")==DocumentTitleRelation::Exact);
    assert(CompareDocumentTitle(L" Example  Chat ",L"example chat")==DocumentTitleRelation::Normalized);
    assert(CompareDocumentTitle(L"Example chat - ChatGPT",L"Example chat")==DocumentTitleRelation::AppSuffix);
    assert(CompareDocumentTitle(L"Another Example chat",L"Example chat")==DocumentTitleRelation::Different);
    assert(CompareDocumentTitle(L"Example chat older",L"Example chat")==DocumentTitleRelation::Different);
    assert(CompareDocumentTitle(L"ChatGPT",L"")==DocumentTitleRelation::Unavailable);
    assert(StructuralLatestTitleEvidence(L"Other chat",L"Latest chat",L"Latest chat",false));
    assert(!StructuralLatestTitleEvidence(L"Latest chat",L"Latest chat",L"Latest chat",false));
    assert(StructuralLatestTitleEvidence(L"Latest chat",L"Latest chat",L"Latest chat",true));
    assert(!StructuralLatestTitleEvidence(L"Latest chat - ChatGPT",L"Latest chat",L"Latest chat",false));
    assert(!StructuralLatestTitleEvidence(L"Other chat",L"Latest chat - ChatGPT",L"Latest chat",true));
    assert(!StructuralLatestTitleEvidence(L"Other chat",L"latest chat",L"Latest chat",true));
    assert(!StructuralLatestTitleEvidence(L"",L"Latest chat",L"Latest chat",true));
    assert(SupportedClipboardGlobalName(L"HTML Format"));
    assert(SupportedClipboardGlobalName(L"UniformResourceLocatorW"));
    assert(SupportedClipboardGlobalName(L"Chromium Web Custom MIME Data Format"));
    assert(!SupportedClipboardGlobalName(L"Owner Display"));
    assert(!SupportedClipboardGlobalName(L"arbitrary custom format"));
    assert(SidebarTextOffsets(200)==std::vector<int>({50,30,70,90,110,16}));
    assert(SidebarTextOffsets(3).empty());
    for(int x:SidebarTextOffsets(20))assert(x>0&&x<19);
    assert(CopyConversationLinkLabel(L"Copy Link"));
    assert(CopyConversationLinkLabel(L"Copy conversation link"));
    assert(!CopyConversationLinkLabel(L"Share"));
    assert(!CopyConversationLinkLabel(L"Copy link to shared conversation"));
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
    // Transcript comparison only: exact full strings, including case and punctuation.
    assert(CompareSubmissionText(L"Test command.",L"Test command.")==SubmissionTextMatch::Exact);
    assert(CompareSubmissionText(L"Test command.",L" \r\nTest\u00a0\tcommand.\n")==SubmissionTextMatch::Whitespace);
    assert(CompareSubmissionText(L"Test command.",L"Test\u202fcommand.")==SubmissionTextMatch::Whitespace);
    assert(CompareSubmissionText(L"Test command.",L"test command.")==SubmissionTextMatch::None);
    assert(CompareSubmissionText(L"Test command.",L"Test command")==SubmissionTextMatch::None);
    assert(CompareSubmissionText(L"Test command.",L"Previous Test command.")==SubmissionTextMatch::None);
    assert(CompareSubmissionText(L"Test command.",L"Testcommand.")==SubmissionTextMatch::None);
    assert(CompareSubmissionText(L" ",L"\n")==SubmissionTextMatch::None);
    assert(NormalizeSubmissionText(L"  Test   command.  ")==L"Test command.");
    // Submission is acceptance evidence, not response completion.
    SubmissionEvidence before{true,false,2,0},after{true,true,3,0};
    assert(SubmissionConfirmed(before,after)); // Instant response already finished
    after={true,true,2,1};assert(SubmissionConfirmed(before,after)); // still generating
    after={true,true,2,0};assert(!SubmissionConfirmed(before,after)); // empty alone
    after={true,false,3,1};assert(!SubmissionConfirmed(before,after)); // draft remains
    after={false,true,3,1};assert(!SubmissionConfirmed(before,after)); // wrong target
    after={true,true,2,1};before.stopControls=1;assert(!SubmissionConfirmed(before,after)); // prior generation
    before={true,false,{},{} };assert(!SubmissionConfirmed(before,after)); // unknown baseline
    before={false,false,2,0};assert(!SubmissionConfirmed(before,after));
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
    // Independent local and remote labels participate in project edit detection.
    Project labelled;labelled.name=L"Local alias";labelled.chatgptProjectName=L"Remote title";
    auto edited=labelled;edited.name=L"New local alias";
    assert(edited.chatgptProjectName==labelled.chatgptProjectName&&edited!=labelled);
    edited=labelled;edited.chatgptProjectName=L"Renamed remote title";
    assert(edited.name==labelled.name&&edited!=labelled);
    std::cout<<"core URL and recovery tests passed\n";
}

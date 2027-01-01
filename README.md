# ChatGPT Scheduler for Windows

**0.2.2 — native strict Unicode conversion, build correction only; Windows build/runtime verification pending.**

Native C++20 / MFC document-view application with true overlapping MDI child windows and a dockable project tree. It is an independent utility, not an official ChatGPT or OpenAI product.

## V0.2.2 — Unicode build correction

Windows uses WideCharToMultiByte and MultiByteToWideChar with strict invalid-character checking, explicit lengths, and checked buffer sizes. The portable catalogue tests use an equivalent strict scalar converter without deprecated codecvt. No warning suppression, database schema change, or scheduling change.

## V0.2.1 — build correction

SQLite 3.55.0 is compiled as C directly into Scheduler from the unchanged official amalgamation archive in `third_party/sqlite`. MSBuild verifies the archive SHA-256 and extracts it into the configuration-specific intermediate directory before compilation. No Windows SQLite SDK header, import library, DLL, additional package or network download is needed. No schema or application behaviour changes. The two shadowing warnings in Store.cpp and DesktopApp.cpp have been corrected.

## V0.2.0 — SQLite catalogue and direct discovery

- Existing V0.1.28 execution verification is unchanged; no title-only send, automatic retry or browser fallback. V0.1.28 direct navigation remains unvalidated.
- Local `%LOCALAPPDATA%\ChatGPTScheduler\catalogue.sqlite` stores account aliases, project and conversation UIDs, names, observed canonical URLs, nullable project membership, discovery and execution verification timestamps. Unknown pasted URLs remain pending. Catalogue discovery is not evidence that the Windows App opened the correct chat.
- V0.2.1 bundles and statically compiles SQLite instead of using the Windows SQLite SDK. Local settings format 5 retains existing task groups, task drafts and immutable queued jobs; format 4 catalogue is transactionally migrated before the original state file is backed up and upgraded. The tasks SQL table is reserved for the subsequent task-definition migration. Do not delete the format-4 backup.
- Account aliases are local, manually selected namespaces, not verified ChatGPT account identities. Use Default for your existing account. Additional accounts can be catalogued but execution is blocked until actual account verification is implemented.
- Full discovery is explicit; the extension can optionally watch for pasted pending links while open on a chosen idle signed-in tab. It only reads public displayed UI; no private API, credentials or cookies. Unknown project names, archived or unloaded chats may remain unresolved. Conflicting known project membership is rejected rather than silently moved.
- Import/export use consistent SQLite database snapshots, not conversation JSON files. Import merges catalogue records without altering scheduled jobs. Keep exports private.

### Setup and test
1. Close Scheduler and pull/build x64 in Visual Studio 2026. Check About 0.2.2.
2. Edge: open `edge://extensions`, enable Developer mode, Load unpacked, select the repository's **extension** folder (replace the earlier exporter). Copy the extension ID from Details.
3. Scheduler: File > Connect Edge catalogue, paste the ID. This creates a per-user native messaging manifest and registry registration pointing at the current Scheduler executable; re-register if moved or switching Debug/Release. The manifest is a required browser configuration JSON file; no conversation JSON file is produced.
4. In Edge open your signed-in ChatGPT tab with an empty composer. Open the extension panel, keep account alias Default, and click Full discovery. The extension commits directly to SQLite after the sidebar and each verified project scan. The previous page is restored only when safe. An optional checkbox watches for new pending pasted URLs on that same idle tab; turn it off or close the panel before ordinary browser use. Stop disables watching.
5. Scheduler: create/open a local task group. In the ChatGPT Windows App copy a conversation link. Click Paste URL in Scheduler. A known UID fills the task-group target; an unknown UID is recorded immediately as pending. Click Find pending in Edge (or enable the opt-in watcher). Scheduler refreshes its catalogue approximately every two seconds when safe, and upgrades pending fields when discovery produces the exact matching scoped URL. Manual Refresh list is also available.
6. Verify navigation with Open target before any harmless scheduled message. Review logs upon failure. No automatic retries following attempted submission.
7. File > Export SQLite catalogue and Import SQLite catalogue transfer conversation catalogue data between machines. NAS sync remains future work.

Portable tests: `g++ -std=c++20 tests/core_tests.cpp -o core_tests && ./core_tests`, extract the archive and compile `sqlite3.c` with `cc -O2 -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -c sqlite3.c -o sqlite3.o`, then link the catalogue tests with that object and the extracted header directory using `g++ -std=c++20 -I<extracted-directory> tests/catalogue_tests.cpp src/Catalogue.cpp sqlite3.o -pthread -lm -o catalogue_tests` and run them, and `cd extension && npm test`. Windows MFC, native messaging, bundled SQLite MSBuild extraction/linkage and live ChatGPT discovery require device testing.

## Build

Open `ChatGPTScheduler.sln` in Visual Studio 2026 with **Desktop development with C++**, MSVC **v145**, C++ MFC (x64), and the Windows SDK including C++/WinRT headers installed. Select **x64 Debug** or **x64 Release** and Build Solution.

If using VS 2022, retarget the solution/toolset to v143 after installing its MFC component. C++/WinRT is used only for native Windows JSON parsing; no CLR, C#, .NET, Node, Python or external scripting engine is needed. No JavaScript is injected into the browser. The app uses native WinHTTP and Chromium DevTools Protocol (CDP).

## Experimental desktop app backend (0.1.10)

Open the installed ChatGPT Windows app normally, signed in, with its main window restored and companion window closed. Choose **Browser > Inspect ChatGPT app** to capture accessible controls, roles, names and supported patterns without sending anything. The local UTF-8 report is `%LOCALAPPDATA%\ChatGPTScheduler\DesktopAppDiagnostic.txt`; it is replaced per inspection/app job. Review it before sharing because interactive labels may contain private project/chat names. It does not record composer values or transcript text.

V0.1.3 added the actual desktop Projects and model picker selectors, ProseMirror identification, and verified MSAA default actions for navigation/menu controls only. Unknown names, project/chat titles and raw URL values are redacted; only URL categories are logged. Browser > Inspect app menus (no send) optionally toggles Projects and opens the model picker without selecting a model, producing DesktopAppMenuDiagnostic.txt. Dismiss any menu manually. Browser > Test app composer (no send) is a separately confirmed temporary draft test, producing DesktopAppComposerDiagnostic.txt; it attempts to restore the exact original empty editor, never presses Send, and stops if the editor/draft changes. If cleanup fails, inspect the draft manually. V0.1.4 reads editor Value, Legacy Value and TextPattern, logging HRESULTs, lengths and only short whitespace/format code sequences; actual content is never logged. TextPattern and a unique disabled Send must corroborate emptiness before insertion. V0.1.5 recognises the observed single-LF empty ProseMirror signature only when all three interfaces agree and the unique Send button is disabled. It additionally recognises a single trailing LF on the exact sample in the ProseMirror providers; other whitespace and conflicting reads remain rejected. V0.1.6 reads the original editor reference after insertion and cleanup, recognises the exact ProseMirror class token within a class list, and tries up to six read-only control-view scans followed by a raw-view scan if missing. It still requires one visible enabled editor with the original UIA identity before any cleanup; failure generates a fresh privacy-filtered tree. The probe logs SetValue outcomes, checks exact readback and restores only the verified test draft. If SetValue is unsupported, no keyboard fallback is attempted. Scheduled submission logic is unchanged. Both logs are in the same local directory as the main diagnostic. Scheduled actions still require exact scoped project and conversation URL identity and exact model/effort verification; no title-only navigation.

V0.1.2 enumerates child HWNDs, requests MSAA client accessibility using the standard API (which sends WM_GETOBJECT), probes IAccessible2 availability, reports raw/control UIA trees and may select a unique visible renderer UIA document when the top-level frame has none. IA2 is diagnostic only; MSAA default actions may be used for validated navigation/menu controls, never Send. The project form uses system-DPI-scaled dimensions and scroll extents for 100–200% desktop scaling.

Select **ChatGPT Windows app (experimental)** in the per-project backend dropdown. The existing Edge/Chrome settings remain compatible. Start with a specific project-scoped conversation URL. Scheduling uses native Windows UI Automation and verifies the exposed document URL, supported Default Power slider selection, empty composer, exact draft, and unique Send Invoke pattern. Latest requires a project-scoped link in the main landmark. If UIA cannot expose these signals, the run stops safely. No automatic sign-in, password handling, security challenge bypass or coordinate clicks. Only the verified model-picker shortcut, individual arrows and Escape use guarded native keyboard input. The first version uses an already-running restored app and requires an unlocked desktop. If Send is invoked, delivery is marked Uncertain until inspected manually; never automatically retried. This backend is deliberately experimental and not validated on Windows yet.

## First test

1. Create projects with **File > New project**, or **File > Import project names...** from a private UTF-8 text file containing one project name per line.
2. Copy the intended project's URL from ChatGPT in your browser into **Project URL**, and optionally a specific chat URL into **Conversation URL**. Save the project. Avoid copying shared/public chat links.
3. Choose Edge or Chrome. Use the Browser menu to open the application's dedicated browser instance. Sign in normally in that window. The browser retains its own session; the scheduler does not ask for or extract credentials.
4. Verify the browser uses the dedicated user data directory in `edge://version` or `chrome://version`. Normal personal browser profiles are never accessed or terminated by this utility.
5. Select a specific existing project conversation for the initial test. Use the default read-only project-status command. Select the exact model and reasoning label available on your account. Save the task if desired.
6. Submit now or set a short delay. The job list reports Pending, Running, Submitted, Stopped, Uncertain, Cancelled or Missed. Double-click a job to see its status and due time. Verify the result in the actual ChatGPT conversation on another device.
7. Test the experimental latest mode only after checking that the project page lists conversations newest-first. This version defines latest as the **top displayed project conversation**; it does not infer chronological order from hidden or private data. It searches only the project's main content, not the global sidebar. Specific chats must also appear as a link on that project page; otherwise execution stops. If these checks do not match your UI, the app fails closed.

## Explicit fail-closed limitations

The ChatGPT web interface can change independently of this application. The first live test may stop because model/effort picker accessibility labels, composer, send control, or project links differ from the known candidate selectors. A stopped job is not automatically retried. The first test should have a harmless prompt. If a draft was inserted before later verification fails, it is left unsent in the dedicated browser. If submission was attempted but confirmation is unavailable, the job is Uncertain; inspect the actual conversation and never assume it is safe to retry.

The browser automation verifies the selected project, visible conversation membership, model and reasoning, empty composer, exact inserted prompt, send button identity and hit-tested click before submission. After-click confirmation checks for a new user message, not assistant response completion. No account/usage/approval limitations are bypassed.

One-shot pending jobs are persisted. Runs are serialized. An interrupted Running marker becomes Uncertain on restart. A pending job whose due time passed while the application was closed becomes Missed rather than running unexpectedly. Cancellation applies only to Pending tasks. The MiniPC must be awake and the scheduler running; locked desktop operation and sleep/wake behaviour need testing.

## Privacy

All settings, task prompts, job snapshots and execution state are local:
- `%LOCALAPPDATA%\ChatGPTScheduler\state.dat`
- `%LOCALAPPDATA%\ChatGPTScheduler\EdgeProfile`
- `%LOCALAPPDATA%\ChatGPTScheduler\ChromeProfile`

There are no real project names, account identifiers, URLs, tokens, credentials, browser data or user logs checked into this repository. Do not commit those items. The isolated browser directories contain the browser's own sensitive session data and must remain private. CDP is loopback-only; it grants powerful access to the dedicated browser for local processes. Use it only on a trusted PC and close that dedicated browser manually when not needed. The app never enumerates, closes, kills, or copies your normal browser sessions.

## Validation

The portable URL validation, delay parsing and recovery tests are in `tests/core_tests.cpp`. Run with any C++20 compiler (e.g. `g++ -std=c++20 tests/core_tests.cpp -o core_tests && ./core_tests`, or `cl /std:c++20 /EHsc tests\core_tests.cpp` from a Visual Studio developer command prompt). Windows build, MFC layout, persistence and live browser operation are not yet verified.

## Licence

Copyright (c) 2026 WastedRhythm.

The project source at this revision and subsequent GPL-licensed revisions is released under the **GNU General Public License, version 3 only (GPL-3.0-only)**. See [LICENSE](LICENSE). Distributed modified versions must comply with the GPL, including its corresponding-source and same-licence requirements. See [NOTICE](NOTICE) for the licensing history.

The Windows SDK, Microsoft MFC runtime, and installed browsers are separate third-party components under their respective licences; they are not relicensed by this project. Before distributing compiled executables or bundling Microsoft libraries, confirm applicable GPLv3 System Library treatment or any needed linking permission and Microsoft redistribution terms. No compiled executable is distributed in this source candidate.

V0.1.7: Browser > Inspect app after 5 seconds (read-only). Confirm, switch to ChatGPT and open the model slider or chevron list. Leave open until inspection finishes. DesktopAppForegroundDiagnostic.txt logs foreground status, control/raw views, slider RangeValue bounds/current/increments/read-only state, safe model labels and selection/toggle states. No control invocation or model selection. Run separately for each menu.

V0.1.8: Browser > Discover models and efforts (no send). Confirm, foreground ChatGPT and open its model picker within five seconds; do not interact until completion. The explicitly requested diagnostic enumerates the named model menu and Older models, invokes only verified radio choices, checks selection, and tries discrete writable ranges only when uniquely exposed within the model popup. It logs model/effort discovery and attempts to restore the original model and effort; inspect manually if restoration is incomplete. No prompt mutation or Send. Output DesktopAppModelDiscovery.txt. No changes to scheduled execution.

V0.1.9 prefers the exact picker button’s directional/default UIA action, waits for the requested state, and never repeats an uncertain toggle. Model discovery logs the exact Power item’s UIA patterns, bounded value/legacy metadata and raw child controls. Power Invoke is not attempted until its semantics are known. No changes to the scheduled route.

V0.1.10: Browser > Test automatic slider (no send). Start with the ChatGPT picker closed. The scheduler attempts normal Windows foreground activation, waits up to 15 seconds for foreground if necessary, focuses the exact model picker, requests opening once and checks the state and the slider popup. It logs slider properties, tests and restores one alternative position only if a unique writable discrete range and original labels are verified, and attempts to close a popup it opened. If the range is unavailable, no setting is changed. The unknown Power action is not invoked. Output DesktopAppSliderDiagnostic.txt. If foreground activation is denied, switch to ChatGPT but do not open the selector manually. No prompt mutation or Send. The separate model discovery retains a manual 30-second popup readiness wait and tests top model choices before Older models when the original is a main model.

V0.1.11: the same automatic slider diagnostic uses the visible ChatGPT shortcut Ctrl+Shift+M, then a single directional arrow, the opposite arrow to restore the original verified model/effort labels, and Escape. Every keyboard action is restricted to verified foreground and UIA focus in the original composer or exact slider popup. No prompt or Send, no repeat on uncertainty; keep hands off keyboard and mouse. Output DesktopAppSliderDiagnostic.txt. The Scheduler uses a dedicated timer identifier, does not forward its timer to MFC, defers pane rebuilds during active menus, preserves selection, and uses the actual double-clicked job row. Windows runtime validation pending.

V0.1.12: the slider diagnostic allows the open picker labels to be unavailable, as observed in V0.1.11. It moves once, closes with Escape if still open, verifies stable closed labels, reopens and reverses only after a verified change, then closes and checks original labels. Uncertain state stops without repeating; no Send. Scheduler timer defers job dispatch while menu tracking is active (jobs run when the menu closes); job details require a double-click notification and matching row hit/message position. SchedulerUiDiagnostic.txt records menu tracking, job dispatch and job details events without private titles or prompt contents.

V0.1.13: Default slider support in scheduled Windows app jobs. The five supported task pairs are GPT-6.2 Sol with Instant, Medium or High, and GPT-6.3 Astra with Light or Medium. Standalone Instant is recognized. Each single arrow is guarded by exact Power focus and verified closed picker labels; the assumed order must match each observed adjacent position, or the operation stops without repeating. The no-send slider diagnostic visits all five positions and restores the original selection. The scheduled path selects the requested mode only after scoped target identity and empty composer verification, then uses the tested UIA composer evidence including the single-LF signature and rediscovery. Long prompts exceeding the bounded UIA text read stop safely. Final target, picker, editor, prompt and Send checks remain mandatory; one Send attempt is marked Uncertain until inspected. No automatic retry. Use **Open target** in the project form to run a navigation/composer-only test before scheduling: it opens the exact scoped project and latest displayed conversation (or the explicit chat), if the accessible URLs can be verified, and does not change model or prompt or send. Target log: DesktopAppTargetDiagnostic.txt; scheduled log: DesktopAppJobDiagnostic.txt. A scoped chat URL can also be pasted in the project URL field and is normalized to the project page. Existing settings format unchanged. Native app URL exposure has not been established: if the provider exposes only app-url or no unique accessible scoped link, target verification will stop. Windows runtime tests required.


V0.1.14: native job status dialog with live state and explicit Cancel task / Close buttons. Cancellation is only possible before dispatch and does not change the saved task. Right-click a project root to delete it from Scheduler only; pending snapshots are retained with a warning. Project forms autosave after a short edit debounce, and flush when switching/closing/queuing. State format 2 reads format 1 with defaults; it stores project delay (hh:mm:ss), schedule mode, selected date/time, selected task and new job project IDs/names in addition to existing settings. Older executables cannot read format 2; before the first upgrade the original state.dat is backed up as state.dat.v1.N.bak (restore only with the app closed; jobs in an older backup are stale). Invalid or unfinished delay/URLs may remain as drafts but cannot be used for dispatch. Larger initial MDI child and compact scrollable form expose bottom buttons on more displays. Desktop navigation remains fail-closed: Open target, when latest scoped navigation fails, can probe one unique visible sidebar title candidate without sending, then log whether scoped identity is exposed. Scheduled execution logs candidate counts only and still requires verified URLs; no model/draft/Send if identity is absent. Windows runtime and state migration tests remain required.

V0.1.15: Open target diagnostic for native app project navigation inspects the raw accessibility tree, visible sidebar rows and bounded descendants, UIA and Legacy names, MSAA names/values, and standard read-only IAccessible2 attributes. Logs only match flags, approved control classes, property presence and route categories; actual private names, URLs, IDs and attributes remain omitted. A unique collapsed Projects-labelled button may be expanded; a unique title-bearing row can be invoked during the explicit no-send Open target test only. Title equivalence (including ASCII case/whitespace normalization) is diagnostic, not identity proof. If UIA Value and Legacy Value do not expose a canonical route, direct MSAA value on the same element is also checked; all original scoped URL verification requirements remain. A bounded independent MSAA tree walk supplies redacted title equality counts if UIA row discovery is ambiguous or absent. Scheduled timing, slider, composer and final scoped URL checks remain unchanged. Windows runtime evidence required.

V0.1.16: native MFC tabbed MDI groups occupy the document area, with top project-name tabs and an active-tab Close button. Existing documents activate rather than duplicate; closing a tab preserves the project and its saved tasks. The left docked pane is unchanged. Corrected local variable shadowing (C4458). Strict native target discovery now includes raw UIA navigation controls and nested Projects labels with a verified expandable ancestor; a uniquely labelled Open/Expand sidebar control may be invoked, and only known collapsed Projects expansion is automatic. Scoped URL evidence on the action element and active document remains mandatory. A failed scheduled target check now emits the bounded read-only title/descendant/IA2/MSAA diagnostic without title-based actions or any retry; the slider and prompt/Send checks are unchanged. Windows testing required.

V0.1.17: Local project name and ChatGPT project name are separate editable, autosaved fields. The latter is used only for native app diagnostics; persistent scoped URLs remain the identity. State format 3 reads formats 1 and 2, initializing the new field from the prior local name (for existing v2 jobs, the saved project name); new projects require the actual ChatGPT title for the title probe. The original state.dat is copied to state.dat.v1.N.bak or state.dat.v2.N.bak before conversion. Older builds cannot read format 3. With Latest selected, Open target now attempts a guarded direct conversation click only after a unique exact expandable project row is found, expanding it only when confirmed collapsed. It searches a bounded raw-tree container containing only that project, verifies the first visible conversation row and vertical order, then checks foreground, hit-test, pointer and input state before one physical click. Unknown scope, conflicting URL, hidden rows or ambiguous click targets stop the diagnostic. The diagnostic never changes model, draft or sends. Scheduled execution still requires exact scoped URLs and final document verification and does not use this title-based click. The actual Windows provider hierarchy and URL exposure remain unverified.

V0.1.18: Open target only: wait for hover animation, re-enumerate the exact project and first structurally scoped conversation, and require matching identity, refreshed bounds and a fresh exact accessibility hit before a single manual diagnostic click. Separate guard failure messages identify pointer, input, foreground, bounds and hit ancestry. Before/after read-only document and target selection/focus evidence is compared without logging titles, URLs or transcript text; these comparisons do not authorise scheduled submission. Existing exact scoped URL checks and no-send diagnostic safeguards are unchanged. Windows build/runtime testing required.

V0.1.19: Manual Open target compares the selected first conversation title with the accessible document title, reports exact, normalized, recognized app suffix or differing evidence, and counts visible matching sidebar rows without exposing private labels. A completed guarded navigation click is reported separately from URL verification; without a scoped canonical URL the diagnostic still fails closed and changes no model, prompt, clipboard or Send. Read-only menu evidence detects exact Copy link / Copy conversation link / Copy chat link commands and separate Share labels. Use Inspect app after 5 seconds (read-only), manually open the first conversation's menu and leave it open; no menu command is executed. Scheduled path and model slider unchanged. Windows build/runtime testing required.

V0.1.20: Native Latest only now supports structural verification when no scoped project route is exposed. It requires exact unique configured project, verified expanded isolated scope, unique first conversation among all exposed sidebar rows, guarded click, exact destination document title, and stable project/row/document UIA identities. An already-matching source title requires positive selection evidence; otherwise start from a different chat. Canonical route availability has priority and conflicts or changed evidence abort (no downgrade after URL failure). Revalidate before/after reasoning slider steps, before draft and immediately before Send. Specific native conversations and browser routes remain URL-verified. Open target uses same resolution without model/prompt/Send. Structural evidence cannot exclude unloaded hidden duplicates; no canonical identity is claimed. Existing no-retry/uncertain Send safeguards and settings format unchanged. Windows build/runtime testing required.

V0.1.21: Native Latest title ambiguity is evaluated only in the already verified isolated project container, rather than the whole sidebar. UIA CompareElements must positively identify duplicate representations of one row before merging; distinct same-titled rows within the project (including exposed offscreen rows) still abort. Project name uniqueness remains global. Revalidate the first row, scope, exact document title and UIA identity before and during job execution exactly as before. New diagnostics log scoped row counts, duplicate UIA identities and matching row count. No change to click, slider, draft, Send or canonical resolver. Windows compilation/runtime pending.

V0.1.22: Select **Specific conversation URL**, paste a normal ChatGPT conversation link (including the unscoped /c/ form copied from the Windows app), and leave **Project URL** blank for direct targeting. The private saved local name is still required. This new option is for the native Windows app only. A project-scoped direct link also requires matching project identity. Existing browser and project-based behavior is unchanged. In the Windows app, direct mode can navigate only if the normal accessibility interface exposes a unique matching actionable URL and subsequently a matching current document URL (or it can verify the already-open document URL). No URL handler, hidden app data, title-only inference or browser fallback is assumed. If the app does not expose these identifiers, Open target and scheduled execution stop before modifying model or prompt. Use Open target first; no Send occurs. Latest still requires the project URL and retains the existing structural check.


## V0.1.23 — imported targets

Use **File > Import project / conversation JSON** (or **Import JSON** in a task-group tab).
The Edge exporter schema versions 1 and 2 are accepted. Import is local only:
duplicate project/conversation IDs merge, known names survive partial exports,
and existing saved tasks and queued job snapshots are not changed. Unknown
project names display as Unnamed project with an ID prefix; a later import can
fill them in. The catalogue is included in state.dat format 4; formats 1–3
are read and backed up automatically before conversion.

- **Project: None** — select any imported conversation or enter a conversation URL.
  Latest is not offered. Imported conversation selections use the app-style /c/ID URL when no project is requested. Direct targets without a project require the native Windows app.
- **Project: imported project** — select Latest (resolved at execution) or a
  conversation belonging to that project. Selecting a specific scoped conversation
  in the native app uses direct navigation with its scope intact. An unscoped
  link cannot prove project membership; select None for a direct unscoped URL.
- **Enter project name / URL manually** — keeps the original editable project
  fields, including the exact project title needed by native structural Latest.
  Enter a conversation URL manually for chats not yet in the imported catalogue.
- **Open target** verifies navigation without submitting. Target, reasoning,
  composer and Send checks remain unchanged; an inaccessible exact URL still
  stops safely. The native app is the default for newly created task groups.


## V0.1.24 — grouped conversations and native Latest settling

With Project set to None, imported conversations are grouped by catalogue project identity.
Known project names and unknown-project ID prefixes label the groups; unassigned
conversations appear last. Headings do not become targets. Direct URL selection
and project-specific filtering retain their previous semantics.

Native Latest now polls read-only destination evidence for up to eight seconds
after its single guarded click (UI Automation calls may themselves take time).
It retains exact title equality and existing structural identity verification.
Diagnostics distinguish missing/ambiguous document, title relation, foreground
loss and canonical URL appearance. No second click or fuzzy title fallback.


## V0.1.25 — submission verification and startup diagnostics

A successful native Send Invoke remains a one-shot operation. Read-only checks
compare a pre-send baseline with the verified target after Send. An empty
composer plus a newly exposed matching explicitly labelled user turn, or a
newly exposed unique active generation-stop button, can establish Submitted.
If evidence is incomplete, retain Uncertain; no retry. An approximately ten-second
observation is not a response-completion timeout: long-running and fast
responses are both supported in principle. Native UI evidence availability must
be tested on Windows. Existing navigation, model selection and final guards
remain in place; the baseline is followed by a fresh guarded pre-Invoke check.

SchedulerUiDiagnostic.txt now records process ID, elapsed milliseconds and
startup, MDI view, project refresh, timer, worker result and exit phases.
No startup behavior changes; use the log to distinguish separate launches from
one process refreshing its lists.


## V0.1.26 — tolerant submitted-message comparison

Read-only user-turn comparison now accepts full case-preserving text after
normalising whitespace (including non-breaking spaces and line endings).
Inspect up to three enclosing raw accessibility scopes, each containing exactly
one explicit user role heading and no editor/document or other role heading.
An exact full concatenation of static-text fragments with word boundaries is
also accepted within such a scope. No substring or heading-count-only match.
Diagnostics report scope depth, candidate counts, closest lengths and exact,
whitespace or fragment matches without recording the transcript. Composer
verification, target/model guards, Send invocation and no-retry rules are unchanged.


## V0.1.27 — native direct conversation Copy link fallback

When a specific Windows-app conversation URL has no accessible link match,
the scheduler can inspect up to 24 visible conversation rows in the currently
open sidebar. It right-clicks each verified row, invokes only a newly exposed
unique Copy link menu item, reads a fresh app-owned clipboard update, and
restores the previous supported clipboard formats. It never chooses by title
alone, scrolls blindly, creates a share link, or submits on a missing or
ambiguous identity. A matching UUID and any explicit project scope are
required. After navigation the row must be positively selected, the unique
document and exact title must remain stable, and the UUID is copied again
before submission. Canonical URL navigation retains priority; no fallback on
ambiguity or a failed canonical navigation.

Clipboard safety: empty and standard text/locale formats only; unsupported
or unreadable formats stop the fallback before Copy link. A newer external
clipboard update is not overwritten. Windows timing, supported context menu
accessibility, and selection evidence require live app validation. If the
target is not visible, open its project first. Test Open target before
scheduling a harmless command. Logs report counts and evidence categories,
not titles, copied links or clipboard contents. No changes to the scheduler,
project catalogue, model selection or one-shot Send policy.


## V0.1.28 — hover-safe sidebar hit-testing and clipboard formats

The sidebar click helper now rechecks the original UIA row and bounded
text-side alternatives after hover. Actual button/link/menu hits remain
rejected. An exact-title text descendant with inherited Invoke/class
evidence is eligible only when its raw ancestor chain reaches the same
verified row and no independent selection, toggle or expansion action
is exposed. No click is sent unless the final hit, pointer, row,
foreground and input guards all pass. The Copy link UUID and active
conversation verification, project scope and one-shot Send guards remain.

Clipboard backup now preserves supported HTML, RTF, URL, common browser
metadata, DIB/DIBV5, PNG/JFIF, file-drop and bitmap data along with text
formats. Unknown/unreadable/oversized or unsafe handles still fail before
Copy link; external clipboard changes are never overwritten. Native
clipboard and hover handling require a Windows live test.

# ChatGPT Scheduler for Windows

**0.1.10 — popup readiness, top-model discovery and separate Power Invoke probe; Windows build/runtime verification pending.**

Native C++20 / MFC document-view application with true overlapping MDI child windows and a dockable project tree. It is an independent utility, not an official ChatGPT or OpenAI product.

## Build

Open `ChatGPTScheduler.sln` in Visual Studio 2026 with **Desktop development with C++**, MSVC **v145**, C++ MFC (x64), and the Windows SDK including C++/WinRT headers installed. Select **x64 Debug** or **x64 Release** and Build Solution.

If using VS 2022, retarget the solution/toolset to v143 after installing its MFC component. C++/WinRT is used only for native Windows JSON parsing; no CLR, C#, .NET, Node, Python or external scripting engine is needed. No JavaScript is injected into the browser. The app uses native WinHTTP and Chromium DevTools Protocol (CDP).

## Experimental desktop app backend (0.1.10)

Open the installed ChatGPT Windows app normally, signed in, with its main window restored and companion window closed. Choose **Browser > Inspect ChatGPT app** to capture accessible controls, roles, names and supported patterns without sending anything. The local UTF-8 report is `%LOCALAPPDATA%\ChatGPTScheduler\DesktopAppDiagnostic.txt`; it is replaced per inspection/app job. Review it before sharing because interactive labels may contain private project/chat names. It does not record composer values or transcript text.

V0.1.3 added the actual desktop Projects and model picker selectors, ProseMirror identification, and verified MSAA default actions for navigation/menu controls only. Unknown names, project/chat titles and raw URL values are redacted; only URL categories are logged. Browser > Inspect app menus (no send) optionally toggles Projects and opens the model picker without selecting a model, producing DesktopAppMenuDiagnostic.txt. Dismiss any menu manually. Browser > Test app composer (no send) is a separately confirmed temporary draft test, producing DesktopAppComposerDiagnostic.txt; it attempts to restore the exact original empty editor, never presses Send, and stops if the editor/draft changes. If cleanup fails, inspect the draft manually. V0.1.4 reads editor Value, Legacy Value and TextPattern, logging HRESULTs, lengths and only short whitespace/format code sequences; actual content is never logged. TextPattern and a unique disabled Send must corroborate emptiness before insertion. V0.1.5 recognises the observed single-LF empty ProseMirror signature only when all three interfaces agree and the unique Send button is disabled. It additionally recognises a single trailing LF on the exact sample in the ProseMirror providers; other whitespace and conflicting reads remain rejected. V0.1.6 reads the original editor reference after insertion and cleanup, recognises the exact ProseMirror class token within a class list, and tries up to six read-only control-view scans followed by a raw-view scan if missing. It still requires one visible enabled editor with the original UIA identity before any cleanup; failure generates a fresh privacy-filtered tree. The probe logs SetValue outcomes, checks exact readback and restores only the verified test draft. If SetValue is unsupported, no keyboard fallback is attempted. Scheduled submission logic is unchanged. Both logs are in the same local directory as the main diagnostic. Scheduled actions still require exact scoped project and conversation URL identity and exact model/effort verification; no title-only navigation.

V0.1.2 enumerates child HWNDs, requests MSAA client accessibility using the standard API (which sends WM_GETOBJECT), probes IAccessible2 availability, reports raw/control UIA trees and may select a unique visible renderer UIA document when the top-level frame has none. IA2 is diagnostic only; MSAA default actions may be used for validated navigation/menu controls, never Send. The project form uses system-DPI-scaled dimensions and scroll extents for 100–200% desktop scaling.

Select **ChatGPT Windows app (experimental)** in the per-project backend dropdown. The existing Edge/Chrome settings remain compatible. Start with a specific project-scoped conversation URL. Scheduling uses native Windows UI Automation and verifies the exposed document URL and exact labelled model/effort, empty composer, exact draft, and unique Send Invoke pattern. Latest requires a project-scoped link in the main landmark. If UIA cannot expose these signals, the run stops safely. No automatic sign-in, password handling, security challenge bypass, coordinate clicks or input injection. The first version uses an already-running restored app and requires an unlocked desktop. If Send is invoked, delivery is marked Uncertain until inspected manually; never automatically retried. This backend is deliberately experimental and not validated on Windows yet.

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

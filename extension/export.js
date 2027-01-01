import {HOME, parseLink, Catalog} from "./catalog.js";
import {scanPage,navigationSafety} from "./page-scan.js";
const el = id=>document.getElementById(id);
const sleep = ms=>new Promise(r=>setTimeout(r,ms));
let catalog, running=false, stopped=false, scanTab=null, result=null, currentProject=null;
let accountAlias="Default", pendingMode=false;
let originalUrl=null, expectedUrl=null, lastDiagnostics=null, visited=false, pageVerified=false;
const status = s=>{el("status").textContent=s;};
function counts(){
  const data=catalog.result();
  el("projects").textContent=data.projects.length;
  const ids=new Set([...data.projects.flatMap(p=>p.conversations),...data.unassignedConversations].map(c=>c.id));
  el("conversations").textContent=ids.size;
  const d=lastDiagnostics;
  el("details").textContent=(d?"Displayed list: "+d.roots+" containers, "+d.renderedAnchors+" visible links, "+d.projectRoutes+" project routes, "+d.chatRoutes+" chat routes, "+d.namedLinks+" named links.\n\n":"")+data.projects.map((p,i)=>(p.name||"Unresolved project "+(i+1))+" — "+p.conversations.length+" ("+p.rootStatus+", "+p.coverage+")").join("\n");
}
class StopExport extends Error {}
function checkStop(){if(stopped)throw new StopExport("Stopped by user.");}
const path = url=>new URL(url).pathname;
function supported(url){
  try{return new URL(url).origin===new URL(HOME).origin&&(path(url)==="/"||!!parseLink(url));}catch{return false;}
}
function samePage(url, expected){
  if(!supported(url)||!supported(expected))return false;
  const a=parseLink(url),b=parseLink(expected);
  if(!a||!b)return path(url)===path(expected);
  return a.kind===b.kind&&(a.projectId===b.projectId||(b.kind==="conversation"&&!b.projectId))&&(a.kind==="project"||a.id===b.id);
}
async function activeTab(){
  const tab=await chrome.tabs.get(scanTab);
  if(!tab.active)throw new StopExport("The original ChatGPT tab is no longer active. Export stopped.");
  if(!tab.url?.startsWith(HOME))throw new StopExport("ChatGPT left the expected site. Sign in normally; no further navigation attempted.");
  return tab;
}
async function inspect(func,args){
  try {
    const [r]=await chrome.scripting.executeScript({target:{tabId:scanTab},func,args});
    if(r?.result)return r.result;
  } catch {}
  throw new StopExport("The active ChatGPT page could not be inspected. Check the tab and sign-in state.");
}
async function guard(expected,requireComposer=false){
  const tab=await activeTab();
  if(tab.status!=="complete"||!samePage(tab.url,expected))throw new StopExport("The active page changed or is loading. No navigation attempted.");
  const r=await inspect(navigationSafety,[path(tab.url),requireComposer]);
  if(!r.safe)throw new StopExport(r.reason);
  const now=await activeTab();
  if(now.url!==tab.url||now.status!=="complete")throw new StopExport("The active page changed. No navigation attempted.");
}
async function scan(mode,advance=false,project=null){
  checkStop();
  const tab=await activeTab();
  if(!samePage(tab.url,expectedUrl))throw new StopExport("The active page changed. No list interaction performed.");
  const r=await inspect(scanPage,[mode,advance,project?.id??null,path(tab.url)]);
  if(r.blocked){pageVerified=false;throw new StopExport(r.blocked);}
  if(!samePage(r.url,expectedUrl))throw new StopExport("The active page changed. Collection stopped.");
  pageVerified=true;
  if(r.diagnostics)lastDiagnostics=r.diagnostics;
  if(project&&r.projectEvidence)catalog.verifyProject(project.id,r);
  return r;
}
async function waitReady(project){
  let last=null;
  for(let i=0;i<(project?12:30);i++){
    checkStop();
    const tab=await activeTab();
    if(tab.status==="complete"&&samePage(tab.url,expectedUrl)){
      const p=await scan(project?"project":"sidebar",false,project);
      // A collapsed sidebar may not have a list container yet; collect opens it.
      last=p;
      if(!project||p.projectEvidence)return p;
    }
    await sleep(1000);
  }
  if(project&&last&&samePage(last.url,expectedUrl))return last;
  throw new StopExport("The expected ChatGPT page did not become readable.");
}
async function collect(project=null){
  const mode=project?"project":"sidebar";
  let stalled=0,ended=0;
  for(let i=0;i<250;i++){
    const page=await scan(mode,false,project);
    if(project&&!page.projectEvidence)return "partial_unverified_root";
    const before=catalog.count();
    catalog.ingest(page.links,project?.id??null);counts();
    const next=await scan(mode,true,project);
    if(project&&!next.projectEvidence)return "partial_unverified_root";
    catalog.ingest(next.links,project?.id??null);counts();
    if(catalog.count()>before||next.action==="scroll")stalled=0;else stalled++;
    if(next.action==="end"){
      if(++ended>=3)return page.roots?"visible_list_exhausted":"partial_no_list";
    }else ended=0;
    if(stalled>=6)return "partial_no_progress";
    await sleep(next.action==="expand"?1300:800);
  }
  return "partial_scan_limit";
}
async function bridge(op, catalogue=null){
  const r=await chrome.runtime.sendNativeMessage("org.wx.scheduler.catalogue",{op,account:accountAlias,...(catalogue?{catalogue}:{})});
  if(!r?.ok)throw new StopExport(r?.message||"Connect the Edge extension in Scheduler first.");
  return r;
}
async function publish(){return bridge("merge",catalog.result());}
async function start(findPending=false, requestedUrls=null){
  if(running)return;
  accountAlias=String(el("account").value||"Default").trim();if(!accountAlias){status("Enter an account alias.");return;}
  pendingMode=findPending;
  catalog=new Catalog();currentProject=null;result=null;stopped=false;running=true;
  scanTab=null;originalUrl=null;expectedUrl=null;lastDiagnostics=null;visited=false;pageVerified=false;
  el("start").disabled=true;el("pending").disabled=true;el("account").disabled=true;el("stop").disabled=false;counts();
  let completed=false,message="";
  try{
    // Capture the current browser tab once. No tab is ever created, switched or closed.
    const [tab]=await chrome.tabs.query({active:true,currentWindow:true});
    if(!tab?.id||!supported(tab.url))throw new StopExport("Select your signed-in ChatGPT conversation or project tab, then press Start export.");
    scanTab=tab.id;originalUrl=tab.url;expectedUrl=tab.url;
    await guard(expectedUrl,parseLink(expectedUrl)?.kind==="conversation");
    const pending=await bridge("pending");
    if(pendingMode){
      const urls=requestedUrls??pending.urls??[];
      if(!urls.length){completed=true;message="No pending conversation URLs for this alias.";return;}
      for(const url of urls){
        checkStop();
        if(parseLink(url)?.kind!=="conversation")continue;
        status("Looking up a pending conversation…");
        if(!samePage(expectedUrl,url)){
          await guard(expectedUrl,parseLink(expectedUrl)?.kind==="conversation");
          checkStop();pageVerified=false;visited=true;expectedUrl=url;
          await chrome.tabs.update(scanTab,{url});await sleep(1300);
        }
        await waitReady(null);
        // Only adopt a title from an exact displayed conversation link.
        const page=await scan("sidebar");
        catalog.ingest(page.links);counts();
        const id=parseLink(url).id;
        const has=()=>catalog.result().projects.some(p=>p.conversations.some(c=>c.id===id))||catalog.result().unassignedConversations.some(c=>c.id===id);
        if(!has())await collect();
        // Resolve an observed project name for the matching pending UID only.
        const matched=catalog.result().projects.find(p=>p.conversations.some(c=>c.id===id));
        if(matched&&matched.rootStatus!=="verified_page"){
          await guard(expectedUrl,true);checkStop();
          expectedUrl=matched.url;pageVerified=false;visited=true;
          await chrome.tabs.update(scanTab,{url:expectedUrl});await sleep(1300);
          await waitReady(catalog.projects.get(matched.id));
        }
        await publish();
      }
      completed=true;message="Pending lookup finished. Unresolved URLs remain pending.";return;
    }
    status("Reading projects and conversations from this tab's ChatGPT sidebar…");
    await waitReady(null);
    catalog.sidebarCoverage=await collect();
    await publish();
    const projects=[...catalog.projects.values()];
    result=catalog.result();
    for(let i=0;i<projects.length;i++){
      checkStop();currentProject=projects[i];
      status("Verifying project "+(i+1)+" of "+projects.length+(currentProject.name?": "+currentProject.name:"…"));
      if(!samePage(expectedUrl,currentProject.url)){
        await guard(expectedUrl,parseLink(expectedUrl)?.kind==="conversation");
        checkStop();
        pageVerified=false;visited=true;expectedUrl=currentProject.url;
        await chrome.tabs.update(scanTab,{url:expectedUrl});
        await sleep(1300);
      }
      const ready=await waitReady(currentProject);
      currentProject.coverage=ready?.projectEvidence?await collect(currentProject):"partial_unverified_root";
      counts();
      await publish();
      currentProject=null;
      await sleep(1000);
    }
    completed=true;
    const verified=[...catalog.projects.values()].filter(p=>p.rootStatus==="verified_page").length;
    const named=[...catalog.projects.values()].filter(p=>p.name).length;
    message="Finished. "+verified+" of "+catalog.projects.size+" project roots verified; "+named+" named. Full account-wide coverage cannot be guaranteed.";
  }catch(e){
    message=e instanceof StopExport?e.message:"Unexpected browser or page error; no further pages visited.";
    catalog.issues.push(message);
    if(currentProject)currentProject.coverage="partial_interrupted";
    if(catalog.sidebarCoverage==="not_started")catalog.sidebarCoverage="partial_interrupted";
  }finally{
    // Restore only after a verified read, never after a challenge, unexpected
    // navigation, tab switch, draft, or closure. A manual Stop is restorable.
    if(visited&&pageVerified&&originalUrl&&!samePage(expectedUrl,originalUrl)){
      try {
        await guard(expectedUrl);
        await chrome.tabs.update(scanTab,{url:originalUrl});
        let restored=false;
        for(let i=0;i<30;i++){
          const t=await activeTab();
          if(t.status==="complete"&&samePage(t.url,originalUrl)){restored=true;break;}
          await sleep(500);
        }
        if(!restored)throw new Error("Restore not verified");
        message+=" Original page restored.";
      }catch{
        message+=" Original page could not be safely restored; return manually.";
        catalog.issues.push("Original page could not be safely restored.");
      }
    }else if(visited&&!pageVerified){
      message+=" Original page was not restored because the current page is unverified.";
      catalog.issues.push("Original page not restored; current page unverified.");
    }
    if(lastDiagnostics)catalog.issues.push("Displayed link counts (last inspected list): "+JSON.stringify(lastDiagnostics));
    scanTab=null;result=catalog.result();counts();running=false;
    status(message+(completed?" Refresh list in Scheduler.":" Previously committed records remain in SQLite."));
    el("start").disabled=false;el("pending").disabled=false;el("account").disabled=false;el("stop").disabled=true;
  }
}
el("start").addEventListener("click",()=>start(false));
el("pending").addEventListener("click",()=>start(true));
el("stop").addEventListener("click",()=>{stopped=true;el("watch").checked=false;if(watchTimer!==null){clearInterval(watchTimer);watchTimer=null;}status("Stopping after the current read…");});

// Opt-in only; no unattended scan of other tabs, no automatic repeat of
// unresolved URLs. Stop or close the panel to suspend lookup.
let watchTab=null, watchUrl=null, watchAccount=null, watchTimer=null, polling=false;
const attempted=new Set();
el("watch").addEventListener("change",async()=>{
  if(watchTimer!==null){clearInterval(watchTimer);watchTimer=null;}
  attempted.clear();watchTab=null;
  if(!el("watch").checked)return;
  const [tab]=await chrome.tabs.query({active:true,currentWindow:true});
  if(!tab?.id||!supported(tab.url)){el("watch").checked=false;status("Select an idle ChatGPT tab first.");return;}
  watchTab=tab.id;watchUrl=tab.url;watchAccount=String(el("account").value||"Default").trim();
  watchTimer=setInterval(async()=>{
    if(running||polling||!el("watch").checked)return;
    polling=true;
    try{
      const tab=await chrome.tabs.get(watchTab);
      if(!tab.active||!samePage(tab.url,watchUrl)||watchAccount!==String(el("account").value||"Default").trim()){
        el("watch").checked=false;clearInterval(watchTimer);watchTimer=null;status("Automatic lookup paused: tab or account changed.");return;
      }
      accountAlias=watchAccount;
      const p=await bridge("pending");
      const urls=(p.urls||[]).filter(u=>!attempted.has(u));
      if(urls.length){urls.forEach(u=>attempted.add(u));await start(true,urls);}
    }catch{el("watch").checked=false;clearInterval(watchTimer);watchTimer=null;status("Automatic lookup paused; check Scheduler connection.");}
    finally{polling=false;}
  },4000);
});

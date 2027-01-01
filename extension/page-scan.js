// This function is passed to chrome.scripting.executeScript. It has no closures,
// reads only rendered UI and interacts only with explicit list-expansion controls
// and scrolling. It never reads browser storage, cookies, network or chat messages.
export function scanPage(mode, advance = false, expectedProject = null, expectedPath = "/") {
  const normalize = s => (s || "").replace(/\s+/g," ").trim();
  const visible = e => {
    if (!e || !e.getClientRects().length || e.closest('[hidden],[aria-hidden="true"]')) return false;
    const s = getComputedStyle(e);
    return s.visibility !== "hidden" && s.display !== "none";
  };
  const selectors = mode === "sidebar" ? "nav,aside,[role='navigation'],[aria-label='Sidebar'],[aria-label='Sidebar shortcuts'],#history,#stage-slideover-sidebar,#ds-sidebar,[data-testid='sidebar']" : "main";
  const roots = [...document.querySelectorAll(selectors)].filter(visible);
  // A project list may be exposed in a dedicated visible Projects dialog.
  if (mode === "sidebar") for (const d of document.querySelectorAll('[role="dialog"],dialog[open]')) {
    if (visible(d) && [...d.querySelectorAll("h1,h2,h3,[role='heading']")].some(h=>/^projects$/i.test(normalize(h.innerText)))) roots.push(d);
  }
  const path = location.pathname;
  const projectPath=path.match(/^\/g\/g-p-([a-f0-9]{32})(?:-[A-Za-z0-9_-]+)?\/project\/?$/i);
  // Verify the page immediately before any UI action, not only in the controller.
  if(location.origin!=="https://chatgpt.com" ||
     (mode==="sidebar" ? path!==expectedPath : !projectPath || projectPath[1].toLowerCase()!==expectedProject))
    return {url:location.href,blocked:"Unexpected ChatGPT page; no list interaction performed.",links:[]};
  const headline = [...document.querySelectorAll("h1,h2")].filter(visible).slice(0,5).map(n=>normalize(n.innerText)).join(" ");
  const challenge = /just a moment|verify (?:that )?you are human|checking your browser|security verification|access denied|attention required/i.test(document.title+" "+headline)
    || [...document.querySelectorAll("iframe[src*='challenges.cloudflare.com']")].some(visible);
  const login = [...document.querySelectorAll("button,a")].some(e=>visible(e)&&/^(log in|sign in)$/i.test(normalize(e.innerText||e.getAttribute("aria-label"))));
  if (challenge) return {url:location.href, blocked:"Verification or access challenge; stopped without interaction.",links:[]};
  const all = new Set(roots.flatMap(r=>[...r.querySelectorAll("a[href]")]));
  const links = [];
  let renderedAnchors=0, matchingUrls=0, projectRoutes=0, chatRoutes=0;
  const elements = [];
  for (const a of all) {
    if (!visible(a)) continue;
    renderedAnchors++;
    let u;
    try {u = new URL(a.href,location.origin);}catch{continue;}
    if(u.origin !== "https://chatgpt.com" || !/^\/(?:g\/g-p-[^/]+\/(?:project|c\/[^/]+)|c\/[^/]+)\/?$/.test(u.pathname))continue;
    if (mode === "project" && !/\/c\//.test(u.pathname))continue;
    matchingUrls++;
    if(/\/project\/?$/.test(u.pathname))projectRoutes++;else chatRoutes++;
    const name = normalize(a.innerText) || normalize(a.getAttribute("aria-label")) || normalize(a.title);
    if (!name)continue;
    links.push({name,href:u.origin+u.pathname}); elements.push(a);
  }
  if(login && !links.length) return {url:location.href, blocked:"Sign in normally to ChatGPT in Edge before exporting.",links:[]};
  // Title evidence must be within main project content, or a visible exact
  // current-root anchor; never infer a project name from a conversation title.
  let projectName=null, projectEvidence=false;
  if(mode==="project"){
    const generic=/^(chatgpt|new chat|projects?|conversations?|chats?|files?|error|404)$|(?:not found|something went wrong|unable to load|no longer available|where should we begin|what can i help)/i;
    const headingNames=[...new Set(roots.flatMap(r=>[...r.querySelectorAll('h1,[role="heading"][aria-level="1"],[data-testid="project-name"],[data-testid="project-title"],[aria-label="Project name"]')])
      .filter(visible).map(e=>normalize(e.innerText)).filter(n=>n&&!generic.test(n)))];
    if(headingNames.length===1)projectName=headingNames[0];
    if(!projectName){
      const selected=[...document.querySelectorAll('nav a[href],aside a[href],[role="navigation"] a[href]')]
        .filter(visible).filter(a=>{try{const u=new URL(a.href);return u.origin===location.origin&&u.pathname.replace(/\/$/,"")===path.replace(/\/$/,"");}catch{return false;}});
      const names=[...new Set(selected.map(a=>normalize(a.innerText)||normalize(a.getAttribute("aria-label"))).filter(n=>n&&!generic.test(n)))];
      if(names.length===1)projectName=names[0];
    }
    const scopedEvidence=links.some(l=>{
      const p=new URL(l.href).pathname.match(/^\/g\/g-p-([a-f0-9]{32})(?:-[A-Za-z0-9_-]+)?\/c\/[^/]+$/i);
      return p&&p[1].toLowerCase()===expectedProject;
    });
    if(!projectName&&scopedEvidence){
      const secondary=[...new Set(roots.flatMap(r=>[...r.querySelectorAll('h2,[role="heading"][aria-level="2"]')])
        .filter(visible).map(e=>normalize(e.innerText)).filter(n=>n&&!generic.test(n)))];
      if(secondary.length===1)projectName=secondary[0];
    }
    projectEvidence=!!projectName||scopedEvidence;
    // On an unverified project page, never interpret unrelated unscoped chats
    // or activate list controls; the controller can report an unresolved root.
    if(!projectEvidence)return {url:location.href,path,links:[],action:"unverified_project",roots:roots.length,projectName:null,projectEvidence:false,
      diagnostics:{roots:roots.length,renderedAnchors,matchingUrls,projectRoutes,chatRoutes,namedLinks:links.length}};
  }
  const diagnostics={roots:roots.length,renderedAnchors,matchingUrls,projectRoutes,chatRoutes,namedLinks:links.length};
  const snapshot=action=>({url:location.href,path,links,action,roots:roots.length,diagnostics,projectName,projectEvidence});
  if (!advance) return snapshot("none");
  // Limit expansion to named controls in the relevant list. No Share, Send,
  // settings or other controls are clicked. Do not click a control repeatedly
  // unless the list gains links or a scroll step moves it.
  const labels = mode === "sidebar"
    ? /^(show more|see more|load more|show more projects|more projects|see all projects|view all projects|show more chats|load more chats|show more conversations)$/i
    : /^(show more|see more|load more|show more chats|load more chats|show more conversations|load more conversations)$/i;
  const candidates = [...new Set(roots.flatMap(r=>[...r.querySelectorAll("button,[role='button']")]))]
    .filter(b=>visible(b)&&!b.disabled&&b.getAttribute("aria-disabled")!=="true"&&labels.test(normalize(b.innerText||b.getAttribute("aria-label"))));
  if (candidates.length) {
    candidates[0].click();
    return snapshot("expand");
  }
  // Bring a collapsed sidebar into view if its explicit open control exists.
  if(mode === "sidebar"&&!links.length) {
    const open = [...document.querySelectorAll("button")].filter(b=>visible(b)&&/^(open sidebar|show sidebar)$/i.test(normalize(b.getAttribute("aria-label")||b.innerText)));
    if(open.length===1){open[0].click();return snapshot("open_sidebar");}
  }
  if(mode==="sidebar" && !projectRoutes){
    const toggles=[...new Set(roots.flatMap(r=>[...r.querySelectorAll("button,[role='button']")]))]
      .filter(b=>visible(b)&&!b.disabled&&b.getAttribute("aria-expanded")==="false"&&/^projects$/i.test(normalize(b.getAttribute("aria-label")||b.innerText)));
    if(toggles.length===1){toggles[0].click();return snapshot("expand_projects");}
  }
  // Scroll through each relevant rendered scroll container instead of jumping
  // straight to the bottom (virtualized lists may otherwise omit middle rows).
  const containers = new Set();
  for (const node of [...elements,...roots]) for(let p=node;p&&p!==document.body;p=p.parentElement){
    const style=getComputedStyle(p);
    if(p.clientHeight>0&&p.scrollHeight-p.clientHeight>4&&/auto|scroll/.test(style.overflowY)) containers.add(p);
  }
  if(mode==="project"&&document.scrollingElement)containers.add(document.scrollingElement);
  for(const c of containers){
    const previous=c.scrollTop;
    if(c.scrollHeight-c.clientHeight-previous>4){
      c.scrollTop=Math.min(c.scrollHeight-c.clientHeight,previous+Math.max(100,Math.floor(c.clientHeight*.8)));
      if(c.scrollTop>previous+1)return snapshot("scroll");
    }
  }
  return snapshot("end");
}

// Navigation safety check. Only empty/nonempty state is returned, not draft text.
export function navigationSafety(expectedPath, requireComposer=false) {
  if(location.origin!=="https://chatgpt.com" || location.pathname!==expectedPath)
    return {safe:false,reason:"The ChatGPT page changed."};
  const visible=e=>!!e?.getClientRects().length&&!e.closest('[hidden],[aria-hidden="true"]')&&getComputedStyle(e).visibility!=="hidden";
  const heading=[...document.querySelectorAll("h1,h2")].filter(visible).slice(0,5).map(e=>e.innerText||"").join(" ");
  if(/just a moment|verify (?:that )?you are human|checking your browser|security verification|access denied|attention required/i.test(document.title+" "+heading)||
      [...document.querySelectorAll("iframe[src*='challenges.cloudflare.com']")].some(visible))
    return {safe:false,reason:"Verification challenge; navigation stopped."};
  const editors=[...new Set(document.querySelectorAll('#prompt-textarea,textarea[data-testid="prompt-textarea"],[contenteditable="true"][role="textbox"]'))].filter(visible);
  if(requireComposer&&!editors.length)return {safe:false,reason:"Could not verify the conversation composer. Open an idle conversation or project first."};
  const empty=e=>!String(e.value??e.innerText??e.textContent??"").replace(/[\s\u200b\u200c\u200d\ufeff]/g,"");
  if(editors.some(e=>!empty(e)))return {safe:false,reason:"An unsent draft is present. Save or clear it manually first."};
  const busy=[...document.querySelectorAll('button[data-testid="stop-button"],button[aria-label="Stop generating"],button[aria-label="Stop streaming"],[role="progressbar"],button[aria-label*="Remove attachment"],button[aria-label*="Remove file"]')].some(visible);
  const attachments=editors.some(e=>[...e.querySelectorAll('img,[data-attachment-id],[data-file-id]')].some(visible));
  if(busy||attachments)return {safe:false,reason:"A response, upload or attachment appears active. Finish or remove it before exporting."};
  return {safe:true};
}

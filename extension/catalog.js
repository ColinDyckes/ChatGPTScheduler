export const HOME = "https://chatgpt.com/";
export function parseLink(href) {
  let u;
  try { u = new URL(href, HOME); } catch { return null; }
  if (u.origin !== new URL(HOME).origin || u.username || u.password) return null;
  const p = u.pathname.replace(/\/$/, "");
  const root = p.match(/^\/g\/(g-p-([a-f0-9]{32})(?:-[A-Za-z0-9_-]+)?)\/project$/i);
  if (root) return {kind:"project", projectId:root[2].toLowerCase(), url:u.origin+p};
  const scoped = p.match(/^\/g\/(g-p-([a-f0-9]{32})(?:-[A-Za-z0-9_-]+)?)\/c\/([A-Za-z0-9_-]+)$/i);
  if (scoped) return {kind:"conversation", projectId:scoped[2].toLowerCase(), id:scoped[3], url:u.origin+p};
  const chat = p.match(/^\/c\/([A-Za-z0-9_-]+)$/);
  return chat ? {kind:"conversation", projectId:null, id:chat[1], url:u.origin+p} : null;
}
// Derive a candidate only from a displayed, explicitly scoped conversation URL.
export function candidateRoot(href) {
  const c=parseLink(href);
  if(c?.kind!=="conversation"||!c.projectId)return null;
  const url=c.url.replace(/\/c\/[^/]+$/,"/project");
  const root=parseLink(url);
  return root?.kind==="project"&&root.projectId===c.projectId?root:null;
}
const title = s => (typeof s === "string" ? s.replace(/\s+/g," ").trim().slice(0,4096) : "");
export class Catalog {
  constructor() { this.projects = new Map(); this.sidebar = new Map(); this.issues = []; this.sidebarCoverage = "not_started"; }
  ensureProject(p, name=null, rootStatus="candidate") {
    let item=this.projects.get(p.projectId);
    if(!item){
      item={id:p.projectId,name:rootStatus==="observed_link"?name:null,url:p.url,rootStatus,nameStatus:rootStatus==="observed_link"&&name?"observed_link":"unknown",coverage:"not_started",conversations:new Map()};
      this.projects.set(p.projectId,item);
    }
    if(rootStatus==="observed_link"&&item.rootStatus==="candidate"){
      item.url=p.url;item.rootStatus="observed_link";
      if(name){item.name=name;item.nameStatus="observed_link";}
    }
    return item;
  }
  verifyProject(id, evidence) {
    const project=this.projects.get(id), root=parseLink(evidence?.url);
    if(!project||root?.kind!=="project"||root.projectId!==id||!evidence.projectEvidence)return false;
    project.url=root.url;project.rootStatus="verified_page";
    const name=title(evidence.projectName);
    if(name){project.name=name;project.nameStatus="verified_page";}
    return true;
  }
  ingest(links, projectId = null) {
    for (const raw of links) {
      const p = parseLink(raw.href), name = title(raw.name);
      if (!p || !name) continue;
      if (p.kind === "project") {
        if(!projectId)this.ensureProject(p,name,"observed_link");
      } else {
        if (projectId && p.projectId && p.projectId !== projectId) continue;
        if (!projectId && p.projectId) {
          const root=candidateRoot(p.url);
          if(root)this.ensureProject(root);
        }
        const record = {id:p.id, name, url:p.url, projectId:p.projectId || projectId};
        const project = this.projects.get(projectId || p.projectId);
        const map = project ? project.conversations : this.sidebar;
        const old = map.get(p.id);
        if (!old || (p.projectId && !parseLink(old.url)?.projectId)) map.set(p.id,record);
      }
    }
  }
  count() {
    return this.sidebar.size + this.projects.size + [...this.projects.values()].reduce((n,p)=>n+p.conversations.size,0);
  }
  result(now = new Date().toISOString()) {
    const projects = [...this.projects.values()].map(p=>({...p, conversations:[...p.conversations.values()]}));
    const members = new Set(projects.flatMap(p=>p.conversations.map(c=>c.id)));
    return {schemaVersion:2, exportedAt:now, source:"ChatGPT displayed browser pages",
      coverage:{accountWideCompletenessVerified:false, sidebar:this.sidebarCoverage,
        note:"Project roots derived from scoped conversation links are candidates until verified on a displayed project page. Unknown project names remain null. Archived, hidden or unloaded conversations may not be included.", issues:[...this.issues]},
      projects, unassignedConversations:[...this.sidebar.values()].filter(c=>!members.has(c.id))};
  }
}

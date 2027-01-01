import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const original='https://chatgpt.com/c/existing';
const id='0123456789abcdef0123456789abcdef';
const root='https://chatgpt.com/g/g-p-'+id+'-example/project';
const tabId=27;
const installMock=({draft=false,challenge=false,derived=false,unverified=false,pending=[]}={})=>{
  const elements=new Map();
  const controls={};
  globalThis.document={getElementById:id=>{
    if(!elements.has(id))elements.set(id,{textContent:'',disabled:false,addEventListener:(event,fn)=>{controls[id]=fn;}});
    return elements.get(id);
  }};
  let url=original;
  const navigations=[],inspected=[];
  const writes=[];
  globalThis.chrome={
    runtime:{sendNativeMessage:async (host,m)=>{assert.equal(host,"org.wx.scheduler.catalogue");assert.equal(m.account,"Default");writes.push(m);return {ok:true,urls:pending};}},
    tabs:{
      query:async opts=>{assert.deepEqual(opts,{active:true,currentWindow:true});return [{id:tabId,url,active:true,status:'complete'}];},
      get:async id=>{assert.equal(id,tabId);return {id,url,active:true,status:'complete'};},
      update:async(id,opts)=>{assert.equal(id,tabId);navigations.push(opts.url);url=opts.url;return {id,url,active:true,status:'complete'};}
    },
    scripting:{executeScript:async({target,func,args})=>{
      assert.equal(target.tabId,tabId);inspected.push({url,fn:func.name,args});
      if(func.name==='navigationSafety')return [{result:{safe:!draft,reason:'An unsent draft is present.'}}];
      if(challenge&&url===root)return [{result:{url,blocked:'Verification challenge'}}];
      return [{result:{url,roots:1,projectEvidence:url===root&&!unverified,projectName:url===root&&!unverified?'Resolved Project':null,action:args[1]?'end':'none',diagnostics:{roots:1,renderedAnchors:1,matchingUrls:1,projectRoutes:1,chatRoutes:0,namedLinks:1},links:url===original?(derived?[{name:'Scoped chat',href:root.replace('/project','/c/member')}]:[{name:'Project',href:root}]):[{name:'Member',href:'https://chatgpt.com/c/member'}]}}];
    }}
  };
  return {elements,controls,navigations,inspected,writes};
};
test('uses existing tab for sidebar and project, restores original, never creates/closes tab',async()=>{
  const m=installMock();
  const old=setTimeout;globalThis.setTimeout=(fn)=>{fn();return 0;};
  try{
    await import('../export.js?happy');
    await m.controls.start();
    assert.deepEqual(m.navigations,[root,original]);
    assert.equal(m.inspected.find(r=>r.fn==='scanPage').url,original);
    assert.equal(m.elements.get('projects').textContent,1);
    assert.equal(m.elements.get('conversations').textContent,1);
    assert.match(m.elements.get('status').textContent,/Original page restored/);
    assert.equal(m.writes.filter(m=>m.op==='merge').length,2);
  }finally{globalThis.setTimeout=old;}
});
test('blocks navigation for drafts and does not restore through a challenge',async()=>{
  const old=setTimeout;globalThis.setTimeout=(fn)=>{fn();return 0;};
  try{
    let m=installMock({draft:true});
    await import('../export.js?draft');await m.controls.start();
    assert.deepEqual(m.navigations,[]);assert.match(m.elements.get('status').textContent,/unsent draft/);
    m=installMock({challenge:true});
    await import('../export.js?challenge');await m.controls.start();
    assert.deepEqual(m.navigations,[root]);assert.match(m.elements.get('status').textContent,/not restored/);
  }finally{globalThis.setTimeout=old;}
});
test('manifest and toolbar action use native sidebar without tab creation',()=>{
  const manifest=JSON.parse(readFileSync(new URL('../manifest.json',import.meta.url),'utf8'));
  assert.ok(manifest.permissions.includes('sidePanel'));assert.equal(manifest.side_panel.default_path,'export.html');
  const bg=readFileSync(new URL('../background.js',import.meta.url),'utf8');
  assert.match(bg,/openPanelOnActionClick:\s*true/);assert.doesNotMatch(bg,/tabs\.(create|remove)/);
});

test('derives candidate from scoped sidebar link, verifies name and retains conversation',async()=>{
  const m=installMock({derived:true});
  const old=setTimeout;globalThis.setTimeout=(fn)=>{fn();return 0;};
  try{
    await import('../export.js?derived');await m.controls.start();
    assert.deepEqual(m.navigations,[root,original]);
    assert.equal(m.elements.get('projects').textContent,1);
    assert.equal(m.elements.get('conversations').textContent,1);
    assert.match(m.elements.get('details').textContent,/Resolved Project/);
    assert.match(m.elements.get('status').textContent,/1 of 1 project roots verified/);
  }finally{globalThis.setTimeout=old;}
});
test('unverified project retains observed scoped chat without adopting unscoped project entries',async()=>{
  const m=installMock({derived:true,unverified:true});
  const old=setTimeout;globalThis.setTimeout=(fn)=>{fn();return 0;};
  try{
    await import('../export.js?unverified');await m.controls.start();
    assert.deepEqual(m.navigations,[root,original]);
    assert.equal(m.elements.get('conversations').textContent,1);
    assert.match(m.elements.get('details').textContent,/partial_unverified_root/);
    assert.match(m.elements.get('status').textContent,/0 of 1 project roots verified/);
  }finally{globalThis.setTimeout=old;}
});

test('pending lookup is direct IPC, uses existing tab, restores original',async()=>{
  const pending='https://chatgpt.com/c/member';
  const m=installMock({pending:[pending]});
  const old=setTimeout;globalThis.setTimeout=(fn)=>{fn();return 0;};
  try{
    await import('../export.js?pending');await m.controls.pending();
    assert.deepEqual(m.navigations,[pending,original]);
    assert.equal(m.writes[0].op,'pending');
    assert.ok(m.writes.some(m=>m.op==='merge'&&m.catalogue.unassignedConversations.some(c=>c.id==='member')));
    assert.match(m.elements.get('status').textContent,/Pending lookup finished/);
  }finally{globalThis.setTimeout=old;}
});

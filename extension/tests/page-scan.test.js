import test from 'node:test';
import assert from 'node:assert/strict';
import {scanPage} from '../page-scan.js';
const id='0123456789abcdef0123456789abcdef';
const root='/g/g-p-'+id+'-example/project';
function element(text, href) {
  return {innerText:text,href:href?'https://chatgpt.com'+href:undefined,
    getClientRects:()=>[{}],closest:()=>null,getAttribute:()=>null,querySelectorAll:()=>[],
    clientHeight:0,scrollHeight:0,parentElement:null};
}
test('page scanning scopes links, expands named list only, stops on challenge or wrong page',()=>{
  const project=element('Project',root), chat=element('Chat','/c/abc'), hidden=element('Hidden','/c/hidden'), outside=element('Outside','/c/outside');
  hidden.getClientRects=()=>[];
  let clicks=0,sendClicks=0;
  const more=element('Show more'); more.click=()=>clicks++;
  const send=element('Send'); send.click=()=>sendClicks++;
  const nav=element('');nav.querySelectorAll=s=>s==='a[href]'?[project,chat,hidden]:s==='button,[role=\'button\']'?[more]:[];
  const main=element(''),heading=element('Project Name');main.querySelectorAll=s=>s==='a[href]'?[outside]:s==='button,[role=\'button\']'?[send]:s.startsWith('h1,')?[heading]:[];
  globalThis.location={origin:'https://chatgpt.com',href:'https://chatgpt.com/',pathname:'/'};
  globalThis.document={title:'ChatGPT',querySelectorAll:s=>s.startsWith('nav,')?[nav]:s==='main'?[main]:s==='button,a'?[more,send]:[],scrollingElement:null};
  globalThis.getComputedStyle=()=>({visibility:'visible',display:'block',overflowY:'visible'});
  assert.deepEqual(scanPage('sidebar').links.map(l=>l.name),['Project','Chat']);
  assert.equal(scanPage('sidebar',true).action,'expand');assert.equal(clicks,1);
  assert.ok(scanPage('project',true,id).blocked);
  location.pathname=root;location.href='https://chatgpt.com'+root;
  assert.deepEqual(scanPage('project',false,id).links.map(l=>l.name),['Outside']);
  assert.equal(scanPage('project',true,id).action,'end');assert.equal(sendClicks,0);
  document.title='Just a moment';assert.ok(scanPage('project',true,id).blocked);
  assert.equal(sendClicks,0);assert.equal(clicks,1);
});
test('existing conversation sidebar scan works; wrong conversation path is rejected',()=>{
  const nav=element(''), link=element('Project',root);
  nav.querySelectorAll=s=>s==='a[href]'?[link]:[];
  globalThis.location={origin:'https://chatgpt.com',href:'https://chatgpt.com/c/existing',pathname:'/c/existing'};
  globalThis.document={title:'ChatGPT',querySelectorAll:s=>s.startsWith('nav,')?[nav]:[],scrollingElement:null};
  globalThis.getComputedStyle=()=>({visibility:'visible',display:'block',overflowY:'visible'});
  const r=scanPage('sidebar',false,null,'/c/existing');
  assert.equal(r.links.length,1);assert.equal(r.diagnostics.projectRoutes,1);
  assert.ok(scanPage('sidebar',true,null,'/c/other').blocked);
});

test('project page with unscoped links but no title evidence does not expose or act on them',()=>{
  const main=element(''), link=element('Unscoped','/c/abc');
  main.querySelectorAll=s=>s==='a[href]'?[link]:[];
  globalThis.location={origin:'https://chatgpt.com',href:'https://chatgpt.com'+root,pathname:root};
  globalThis.document={title:'ChatGPT',querySelectorAll:s=>s==='main'?[main]:[],scrollingElement:null};
  globalThis.getComputedStyle=()=>({visibility:'visible',display:'block',overflowY:'visible'});
  const r=scanPage('project',true,id);
  assert.equal(r.projectEvidence,false);assert.deepEqual(r.links,[]);assert.equal(r.action,'unverified_project');
});

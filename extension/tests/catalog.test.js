import test from 'node:test';
import assert from 'node:assert/strict';
import {Catalog, parseLink, candidateRoot} from '../catalog.js';
const id='0123456789abcdef0123456789abcdef';
const other='ffffffffffffffffffffffffffffffff';
const root='/g/g-p-'+id+'-example/project';
const scoped='/g/g-p-'+id+'-example/c/abc';
test('parse real route forms, clean query strings; reject untrusted and malformed links',()=>{
  assert.deepEqual(parseLink(root+'?x=1#frag'),{kind:'project',projectId:id,url:'https://chatgpt.com'+root});
  assert.equal(parseLink('/c/abc').projectId,null);
  assert.equal(parseLink(scoped).id,'abc');
  for(const u of ['https://evil.example'+root,'//evil.example'+root,'https://chatgpt.com.evil'+root,'https://user@chatgpt.com'+root,'/c/a%2Fb','/g/g-p-bad/project','/share/abc'])assert.equal(parseLink(u),null);
});
test('scope, deduplication, renamed slugs and unassigned chats',()=>{
  const c=new Catalog();
  c.ingest([{name:'Old chat',href:scoped},{name:' Example ',href:root},{name:'Duplicate',href:'/g/g-p-'+id+'-new/project'},{name:'Recent',href:'/c/abc'},{name:'Free',href:'/c/free'}]);
  c.ingest([{name:'Member',href:'/c/member'},{name:'Wrong scope',href:'/g/g-p-'+other+'/c/wrong'}],id);
  const out=c.result('2026-01-01T00:00:00Z');
  assert.equal(out.projects.length,1);
  assert.equal(out.projects[0].name,'Example');
  assert.deepEqual(out.projects[0].conversations.map(c=>c.id),['abc','member']);
  assert.deepEqual(out.unassignedConversations.map(c=>c.id),['free']);
  assert.equal(out.coverage.accountWideCompletenessVerified,false);
});

test('derive root candidates only from valid scoped links; verify name only against correct project page',()=>{
  const c=new Catalog();
  c.ingest([{name:'Visible chat',href:scoped},{name:'Unscoped chat',href:'/c/free'}]);
  const candidate=c.result().projects[0];
  assert.equal(candidate.url,'https://chatgpt.com'+root);
  assert.equal(candidate.rootStatus,'candidate');assert.equal(candidate.name,null);
  assert.equal(candidateRoot('/c/free'),null);
  assert.equal(candidateRoot('https://evil.example'+scoped),null);
  assert.equal(c.verifyProject(id,{url:'https://chatgpt.com/g/g-p-ffffffffffffffffffffffffffffffff/project',projectEvidence:true,projectName:'Wrong'}),false);
  assert.equal(c.verifyProject(id,{url:candidate.url,projectEvidence:false,projectName:'Unverified'}),false);
  assert.equal(c.verifyProject(id,{url:candidate.url,projectEvidence:true,projectName:'Actual project'}),true);
  const verified=c.result().projects[0];
  assert.equal(verified.rootStatus,'verified_page');assert.equal(verified.name,'Actual project');
  assert.equal(verified.conversations.length,1);
});

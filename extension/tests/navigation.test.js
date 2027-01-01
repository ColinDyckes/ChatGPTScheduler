import test from 'node:test';
import assert from 'node:assert/strict';
import {navigationSafety} from '../page-scan.js';
const setup=(editors=[],busy=[])=>{
  globalThis.location={origin:'https://chatgpt.com',pathname:'/c/example'};
  globalThis.document={title:'ChatGPT',querySelectorAll:s=>s.startsWith('#prompt-textarea')?editors:s.startsWith('button[data-testid="stop-button"]')?busy:[]};
  globalThis.getComputedStyle=()=>({visibility:'visible'});
};
const editor=text=>({innerText:text,getClientRects:()=>[{}],closest:()=>null,querySelectorAll:()=>[]});
test('navigation safety allows empty composer, stops for draft, loading or wrong page',()=>{
  setup([editor(' \n')]);assert.equal(navigationSafety('/c/example',true).safe,true);
  setup([editor('A draft')]);assert.equal(navigationSafety('/c/example',true).safe,false);
  setup([]);assert.equal(navigationSafety('/c/example',true).safe,false);
  setup([editor('')],[editor('Stop')]);assert.equal(navigationSafety('/c/example',true).safe,false);
  assert.equal(navigationSafety('/c/other').safe,false);
});

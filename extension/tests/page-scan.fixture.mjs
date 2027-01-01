// Local synthetic DOM fixture; no real ChatGPT session or network requests.
import {createRequire} from 'node:module';
import assert from 'node:assert/strict';
import {scanPage} from '../page-scan.js';
const require=createRequire(import.meta.url);
const {chromium}=require('playwright');
const browser=await chromium.launch({...(process.env.CHROMIUM_PATH ? {executablePath:process.env.CHROMIUM_PATH} : {}),args:['--no-sandbox']});
try {
  const page=await browser.newPage();
  const project='0123456789abcdef0123456789abcdef';
  const root='/g/g-p-'+project+'-example/project';
  await page.route('https://chatgpt.com/**',r=>r.fulfill({contentType:'text/html',body:'<body><nav><a href="'+root+'">Example Project</a><a href="/c/abc">Recent Chat</a><button onclick="this.remove();document.querySelector(\'nav\').insertAdjacentHTML(\'beforeend\',\'<a href=/c/more>More Chat</a>\')">Show more</button></nav><main><h1>Example Project</h1><button onclick="this.textContent=\'CLICKED\'">Send</button><a href="/c/unrelated">Outside sidebar</a></main></body>'}));
  await page.goto('https://chatgpt.com/');
  let r=await page.evaluate(scanPage,'sidebar');
  assert.equal(r.links.length,2);
  const scan=(mode,advance,expectedProject)=>page.evaluate(({src,mode,advance,expectedProject})=>eval('('+src+')')(mode,advance,expectedProject),{src:scanPage.toString(),mode,advance,expectedProject});
  r=await scan('sidebar',true,null);assert.equal(r.action,'expand');
  r=await scan('sidebar',false,null);assert.equal(r.links.length,3);
  assert.equal(await page.locator('main button').textContent(),'Send');
  r=await scan('project',true,project);assert.ok(r.blocked);
  await page.goto('https://chatgpt.com'+root);
  r=await scan('project',false,project);assert.deepEqual(r.links.map(l=>l.name),['Outside sidebar']);
  await page.setContent('<title>Just a moment</title><nav><button>Show more</button></nav>');
  r=await scan('project',true,project);assert.ok(r.blocked);
  console.log('Synthetic Chromium page scanning fixture passed');
} finally {await browser.close();}

import test from 'node:test';
import assert from 'node:assert/strict';
import {existsSync,readFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {homedir} from 'node:os';
import path from 'node:path';
import {validApplicationSettingsCommand,validApplicationSettingsState} from '../settings-account-protocol.js';
import {createBrowserHarness} from './component-settings-browser.mjs';
const moduleUrl=new URL('../application-settings.js',import.meta.url);
test('独立设置模块验证固定快照，不接受旧更新协议或凭据',async()=>{
  assert.ok(existsSync(moduleUrl),'需要独立 application-settings.js');
  const {mountApplicationSettings,isApplicationSettingsSnapshot}=await import(moduleUrl);
  assert.equal(typeof mountApplicationSettings,'function');
  const message={version:1,type:'app-settings-state',revision:1,language:'zh-CN',uiTheme:'dark-violet',balancedMode:true,autostart:false,
    busy:false,error:'',update:{status:'idle',version:'',progress:0}};
  assert.equal(isApplicationSettingsSnapshot(message),true);
  assert.equal(isApplicationSettingsSnapshot({...message,updateReminders:true}),true);
  assert.equal(isApplicationSettingsSnapshot({...message,updateReminders:false,interfaceScale:70}),true);
  assert.equal(isApplicationSettingsSnapshot({...message,updateReminders:'yes'}),false);
  for(const fields of [{language:'fr'},{uiTheme:'bright-red'},{balancedMode:1},{autostart:null},{busy:'true'},{revision:-1},
    {revision:Infinity},{error:'<script>'},{token:'secret'},{update:{status:'latest',version:'',progress:0}},
    {update:{status:'available',version:'2',progress:101}}])
    assert.equal(isApplicationSettingsSnapshot({...message,...fields}),false,JSON.stringify(fields));
  const css=readFileSync(new URL('../application-settings.css',import.meta.url),'utf8');
  const shared=readFileSync(new URL('../settings-frame.css',import.meta.url),'utf8');
  assert.match(shared,/\.settings--sidebar, \.application-settings\s*\{/);
  assert.doesNotMatch(css,/grid-template-columns:\s*(?:220|190)px/,'application settings reuse the shared responsive sidebar');
  assert.match(css,/width:\s*88px/);
  assert.equal(isApplicationSettingsSnapshot({...message,uiTheme:'light-blue'}),true,'旧云白快照的其他设置仍可读取');
  assert.match(await readFileSync(new URL('../application-settings.js',import.meta.url),'utf8'),/data-setting="autostart"/);
  assert.doesNotMatch(await readFileSync(new URL('../application-settings.js',import.meta.url),'utf8'),/data-support-note/);
});
test('设置 DOM 的 pending、语言、返回与更新兼容性回归',t=>{
  const jsdom=process.env.LUME_JSDOM_PATH || process.env.LUME_JSDOM;
  if(!jsdom) return t.skip('设置 LUME_JSDOM_PATH 为已有 jsdom/lib/api.js 绝对路径后运行 DOM 回归');
  assert.ok(existsSync(moduleUrl),'需要独立 application-settings.js');
  const result=spawnSync(process.execPath,[fileURLToPath(new URL('./application-settings-dom.mjs',import.meta.url)),jsdom],{encoding:'utf8'});
  assert.equal(result.status,0,result.stdout+result.stderr);
  t.diagnostic(result.stdout.trim());
});
test('真实浏览器验证标题栏鼠标退出、头像回退及五种尺寸设置页面',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',
},()=>{
  const playwright=process.env.LUME_PLAYWRIGHT_DIR ||
    path.join(homedir(),'.cache/codex-runtimes/codex-primary-runtime/dependencies/node/node_modules/playwright');
  const output=fileURLToPath(new URL('../../../build-artifacts/native-rebuild/application-settings-browser/',import.meta.url));
  const result=spawnSync(process.execPath,[
    fileURLToPath(new URL('./application-settings-browser.mjs',import.meta.url)),playwright,output,
  ],{encoding:'utf8',timeout:120000});
  assert.equal(result.status,0,result.stdout+result.stderr);
});
test('manager appearance protocol validates both themes and integer font size bounds',()=>{
  const state={version:1,type:'app-settings-state',revision:1,language:'zh-CN',balancedMode:true,
    autostart:false,busy:false,error:'',interfaceScale:75};
  assert.equal(validApplicationSettingsState(state),true);
  for(const fontScale of [90,100,130]) {
    assert.equal(validApplicationSettingsCommand('fontScale',{value:fontScale}),true);
    assert.equal(validApplicationSettingsState({...state,uiTheme:'light-blue',fontScale}),true);
  }
  for(const fontScale of [89,131,100.1,'110',null]) {
    assert.equal(validApplicationSettingsCommand('fontScale',{value:fontScale}),false);
    assert.equal(validApplicationSettingsState({...state,fontScale}),false);
  }
  assert.equal(validApplicationSettingsCommand('fontScale',{value:100,extra:true}),false);
  assert.equal(validApplicationSettingsCommand('uiTheme',{value:'dark-violet'}),true);
  assert.equal(validApplicationSettingsCommand('uiTheme',{value:'system'}),false);
});
test('manager appearance follows native startup, preview, confirmation and rollback',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const output=fileURLToPath(new URL('../../../build-artifacts/application-settings-appearance/',import.meta.url));
  const harness=await createBrowserHarness(output);
  try {
    const page=await harness.browser.newPage({viewport:{width:1280,height:720},reducedMotion:'reduce'});
    const errors=[];
    page.on('pageerror',error=>errors.push(error.message));
    const initial={version:1,type:'app-settings-state',revision:1,language:'zh-CN',
      uiTheme:'light-blue',fontScale:110,balancedMode:true,autostart:false,interfaceScale:75,busy:false,error:''};
    await page.addInitScript(initial=>{
      const listeners=new Set(),commands=[];
      const receive=data=>listeners.forEach(listener=>listener({data}));
      window.appearanceFixture={commands,receive};
      window.chrome={webview:{
        addEventListener(_,listener){listeners.add(listener);},
        removeEventListener(_,listener){listeners.delete(listener);},
        postMessage(command){
          commands.push(command);
          if(command?.scope==='app-settings'&&command.action==='snapshot')queueMicrotask(()=>receive(initial));
        },
      }};
    },initial);
    const last=()=>page.evaluate(()=>appearanceFixture.commands.at(-1));
    const receive=fields=>page.evaluate(data=>appearanceFixture.receive(data),{...initial,...fields});
    const appearance=()=>page.evaluate(()=>({
      theme:document.documentElement.dataset.uiTheme,
      scale:document.documentElement.style.getPropertyValue('--app-font-scale'),
      scheme:getComputedStyle(document.documentElement).colorScheme,
    }));
    await page.goto(harness.origin);
    await page.waitForFunction(()=>document.documentElement.dataset.uiTheme==='light-blue');
    assert.deepEqual(await appearance(),{theme:'light-blue',scale:'1.1',scheme:'light'});
    await page.locator('[data-titlebar-settings]').click();
    const scale=page.locator('#application-font-scale');
    const number=page.locator('#application-font-scale-number');
    const light=page.getByRole('button',{name:'浅色',exact:true});
    const dark=page.getByRole('button',{name:'深色',exact:true});
    assert.equal(await light.getAttribute('aria-pressed'),'true');
    assert.equal(await scale.inputValue(),'110');
    await dark.click();
    assert.deepEqual(await last(),{version:1,scope:'app-settings',action:'uiTheme',value:'dark-violet'});
    assert.deepEqual(await appearance(),{theme:'dark-violet',scale:'1.1',scheme:'dark'});
    await receive({revision:2,error:'preferences-save'});
    assert.equal(await light.getAttribute('aria-pressed'),'true');
    assert.deepEqual(await appearance(),{theme:'light-blue',scale:'1.1',scheme:'light'});
    await dark.click();
    await receive({revision:3,uiTheme:'dark-violet'});
    assert.equal(await dark.getAttribute('aria-pressed'),'true');
    const headingSize=()=>page.locator('[data-settings-heading]').evaluate(heading=>parseFloat(getComputedStyle(heading).fontSize));
    const before=await headingSize();
    await number.fill('125');await number.press('Enter');
    assert.deepEqual(await last(),{version:1,scope:'app-settings',action:'fontScale',value:125});
    assert.equal((await appearance()).scale,'1.25');
    assert.ok(Math.abs((await headingSize())/before-125/110)<0.01);
    await receive({revision:4,uiTheme:'dark-violet',error:'preferences-save'});
    assert.equal(await scale.inputValue(),'110');
    assert.equal((await appearance()).scale,'1.1');
    await number.fill('125');await number.press('Enter');
    await receive({revision:5,uiTheme:'dark-violet',fontScale:125});
    assert.equal(await scale.inputValue(),'125');
    assert.equal(await page.locator('#application-interface-scale').inputValue(),'75');
    await page.screenshot({path:path.join(output,'dark-125.png')});
    await light.click();
    await receive({revision:6,fontScale:125});
    await page.screenshot({path:path.join(output,'light-125.png')});
    assert.deepEqual(errors,[]);
  } finally {await harness.close();}
});

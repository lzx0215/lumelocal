import test from 'node:test';
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
import {createBrowserHarness,createFixturePage} from './component-settings-browser.mjs';

test('real component controls route selections and number commits through the command controller',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const output=fileURLToPath(new URL('../../../build-artifacts/decoupling-20261108-final/ui/browser-commands/',import.meta.url));
  const harness=await createBrowserHarness(output);
  const fixture=await createFixturePage(harness,{width:1536,height:864}),{page}=fixture;
  const last=()=>page.evaluate(()=>componentFixture.commands.at(-1));
  try {
    await page.evaluate(()=>{componentFixture.prepare('weather');componentFixture.navigate('weather');});
    await page.locator('#weather-material').click();
    await page.locator('[data-select-owner="weather-material"][data-select-value="liquid-glass"]').click();
    assert.equal(await last(),'v1|weather|material|liquid-glass');
    assert.equal(await page.locator('#weather-material').isEnabled(),false,
      'a pending native request still prevents repeated component choices');

    await page.evaluate(()=>{componentFixture.prepare('minimize');componentFixture.navigate('minimize');});
    const duration=page.locator('#minimize-durationMs');
    const before=await page.evaluate(()=>componentFixture.commands.length);
    await duration.fill('49');await duration.press('Tab');
    assert.equal(await page.evaluate(()=>componentFixture.commands.length),before,'invalid duration emits no native command');
    assert.equal(await duration.inputValue(),'450','invalid duration restores the confirmed value');
    assert.match(await page.locator('#notice').textContent(),/50 到 2000/);
    await duration.fill('50');await duration.press('Tab');
    assert.equal(await last(),'v1|minimize|durationMs|50');

    await page.evaluate(()=>{componentFixture.prepare('icons');componentFixture.navigate('icons');});
    const delay=page.locator('#icons-delay'),previous=await page.evaluate(()=>componentFixture.commands.length);
    await delay.fill('2');await delay.press('Tab');
    assert.equal(await page.evaluate(()=>componentFixture.commands.length),previous,'invalid delay emits no native command');
    assert.equal(await delay.inputValue(),'5');
    await delay.fill('3');await delay.press('Tab');
    assert.equal(await last(),'v1|icons|delay|3');
    assert.deepEqual(fixture.report.errors,[]);
    assert.deepEqual(fixture.report.consoleErrors,[]);
  } finally {await fixture.context.close();await harness.close();}
});

test('calendar Style 4 routes all materials and restores its own defaults after native acknowledgement',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const output=fileURLToPath(new URL('../../../build-artifacts/calendar-current-style/browser/',import.meta.url));
  const harness=await createBrowserHarness(output);
  const fixture=await createFixturePage(harness,{width:1536,height:864});
  const {page}=fixture;
  const defaults={enabled:true,running:true,theme:'island',material:'solid',locked:false,
    panelColor:'#000000',textColor:'#ffffff',highlightColor:'#ff453a'};
  let current={...defaults,panelColor:'#172341ac',textColor:'#e0e2e8',highlightColor:'#a0114f'};
  const receive=(calendar,applied=false,materialStatus='inactive')=>page.evaluate(message=>componentFixture.receive(message),{
    version:1,type:'calendar-settings',calendar,materialStatus,loadStatus:'loaded',error:'',saved:applied,result:applied?'applied':'snapshot',
  });
  const material=page.locator('#calendar-material');
  const theme=page.locator('#calendar-theme');
  const reset=page.locator('[data-action="calendar-reset"]');
  const commands=()=>page.evaluate(()=>componentFixture.commands.filter(command=>typeof command==='string'&&command.startsWith('v1|calendar|')));
  try {
    await receive(current);
    await page.evaluate(()=>componentFixture.navigate('calendar'));
    await page.locator('[data-settings-scope="calendar"] [data-tab="settings"]').click();
    for(const [value,label] of [['liquid-glass','液态玻璃'],['frosted-glass','磨砂玻璃'],['solid','普通']]) {
      await material.click();
      await page.locator(`[data-select-owner="calendar-material"][data-select-value="${value}"]`).click();
      assert.equal((await commands()).at(-1),`v1|calendar|material|${value}`);
      await receive(current,false,'native-starting');
      assert.equal(await material.getAttribute('aria-disabled'),'true','background material status does not admit a second request');
      current={...current,material:value};
      await receive(current,true,'native-ready');
      assert.match(await material.textContent(),new RegExp(label));
      assert.match(await theme.textContent(),/样式四/);
    }
    await reset.click();
    assert.equal((await commands()).at(-1),'v1|calendar|reset');
    assert.equal(await reset.getAttribute('aria-disabled'),'true');
    assert.equal(await reset.evaluate(button=>document.activeElement===button),true);
    assert.match(await page.locator('#calendar-panelColor').textContent(),/#172341AC/);
    await receive(defaults,true);
    assert.match(await theme.textContent(),/样式四/);
    assert.match(await page.locator('#calendar-panelColor').textContent(),/#000000/);
    assert.match(await page.locator('#calendar-highlightColor').textContent(),/#FF453A/);
    assert.deepEqual(await commands(),['v1|calendar|material|liquid-glass','v1|calendar|material|frosted-glass','v1|calendar|material|solid','v1|calendar|reset']);
    assert.deepEqual(fixture.report.errors,[]);
  } finally {await fixture.context.close();await harness.close();}
});

test('Windows taskbar background choices send native requests and reflect the acknowledged style',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:30000,
},async()=>{
  const output=fileURLToPath(new URL('../../../build-artifacts/taskbar-background/browser/',import.meta.url));
  const harness=await createBrowserHarness(output);
  try {
    const page=await harness.browser.newPage({viewport:{width:1536,height:864}});
    const errors=[];
    page.on('pageerror',error=>errors.push(error.message));
    await page.addInitScript(()=>{
      const listeners=new Set();
      const commands=[];
      const receive=data=>listeners.forEach(listener=>listener({data}));
      window.taskbarFixture={commands,receive};
      window.chrome={webview:{
        addEventListener(_,listener){listeners.add(listener);},
        removeEventListener(_,listener){listeners.delete(listener);},
        postMessage(command){commands.push(command);},
      }};
    });
    await page.goto(harness.origin);
    await page.waitForFunction(()=>window.taskbarFixture?.commands.includes('v1|ready'));
    const snapshot={version:1,type:'taskbar-state',enabled:true,running:true,
      transparentTaskbar:true,backgroundStyle:'transparent',autoHideTaskbar:false,hideBehavior:'auto-hide',
      applying:false,pendingRecovery:false,taskbars:1,mode:'windows11-x64',error:'',loadStatus:'loaded',
      effectStatus:'applied',revision:1};
    const receive=(fields={})=>page.evaluate(message=>taskbarFixture.receive(message),{...snapshot,...fields});
    const writes=()=>page.evaluate(()=>taskbarFixture.commands.filter(command=>typeof command==='string'&&command.startsWith('v1|taskbar|')));
    const card=page.locator('[data-action="taskbar-toggle"]'),open=page.locator('[data-open="taskbar"]');
    const hiding=page.locator('[data-action="taskbar-autoHide"]'),appearance=page.locator('[data-action="taskbar-transparent"]');
    await receive({enabled:false,running:false,autoHideTaskbar:true,hideBehavior:'fully-hidden',effectStatus:'inactive'});
    await page.locator('[data-view="desktopBeauty"]').click();
    assert.equal(await card.getAttribute('aria-checked'),'false');
    await open.click();
    assert.equal(await appearance.getAttribute('aria-checked'),'false');
    assert.equal(await hiding.getAttribute('aria-checked'),'false','disabled legacy preferences must not appear active');
    assert.equal(await page.locator('[data-taskbar-hide-behavior]').isVisible(),false);
    await page.locator('[data-action="back"]').click();
    assert.deepEqual(await writes(),[],'opening and leaving settings must not change taskbar state');
    await card.click();
    assert.deepEqual(await writes(),['v1|taskbar|transparent|true']);
    ++snapshot.revision;
    await receive();
    await open.click();
    assert.equal(await hiding.getAttribute('aria-checked'),'false','enabling the background must not enable hiding');
    const background=page.locator('#taskbar-background-style');
    assert.match(await background.textContent(),/全透明/);
    for(const [style,label] of [['tinted','半透明'],['frosted','磨砂']]) {
      await background.click();
      await page.locator(`[data-select-owner="taskbar-background-style"][data-select-value="${style}"]`).click();
      assert.equal(await page.evaluate(()=>taskbarFixture.commands.at(-1)),`v1|taskbar|backgroundStyle|${style}`);
      assert.equal(await background.getAttribute('aria-disabled'),'true');
      ++snapshot.revision;
      await receive({backgroundStyle:style});
      assert.match(await background.textContent(),new RegExp(label));
      assert.equal(await background.getAttribute('aria-disabled'),'false');
    }
    await hiding.click();
    Object.assign(snapshot,{autoHideTaskbar:true,hideApplied:true,effectiveAutoHide:true,backgroundStyle:'frosted'});
    ++snapshot.revision;
    await receive();
    await page.locator('#taskbar-hide-behavior').click();
    await page.locator('[data-select-owner="taskbar-hide-behavior"][data-select-value="fully-hidden"]').click();
    Object.assign(snapshot,{hideBehavior:'fully-hidden',fullyHidden:true});
    ++snapshot.revision;
    await receive();
    await page.locator('[data-action="back"]').click();
    await card.click();
    assert.equal((await writes()).at(-1),'v1|taskbar|transparent|false');
    Object.assign(snapshot,{transparentTaskbar:false,effectStatus:'inactive'});
    ++snapshot.revision;
    await receive();
    assert.equal(await card.getAttribute('aria-checked'),'false','hide-only mode keeps the background switch off');
    await open.click();
    assert.equal(await hiding.getAttribute('aria-checked'),'true');
    assert.equal(await appearance.getAttribute('aria-checked'),'false');
    assert.match(await page.locator('#taskbar-hide-behavior').textContent(),/完全隐藏/);
    assert.equal(await background.isEnabled(),false);
    await hiding.click();
    await receive({enabled:false,running:false,autoHideTaskbar:false,hideApplied:false,effectiveAutoHide:false,fullyHidden:false,
      revision:snapshot.revision+1});
    assert.equal(await appearance.getAttribute('aria-checked'),'false','turning off hiding leaves the background alone');
    assert.deepEqual(await writes(),['v1|taskbar|transparent|true','v1|taskbar|backgroundStyle|tinted',
      'v1|taskbar|backgroundStyle|frosted','v1|taskbar|autoHide|true','v1|taskbar|hideBehavior|fully-hidden',
      'v1|taskbar|transparent|false','v1|taskbar|autoHide|false']);
    assert.deepEqual(errors,[]);
  } finally {await harness.close();}
});

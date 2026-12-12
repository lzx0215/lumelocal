import test from 'node:test';
import assert from 'node:assert/strict';
import {createBridge,validHostMessage} from '../bridge.js';
import {initialState,reduce} from '../state.js';
import {card,catalog,search} from '../pages.js';
import {modules,widgets} from '../catalog.js';
import {organizerPage,organizerNotice,organizerStatus} from '../organizer.js';
import {setLanguage} from '../localization.js';
const message=(fields={})=>{
  const value={version:1,type:'organizer-state',enabled:false,running:false,locked:false,
  material:'liquid-glass',materialStatus:'inactive',loadStatus:'fresh',error:'',width:420,height:392,
  result:'snapshot',saved:false,title:'桌面收纳',count:0,mode:'expanded',layout:'icons',...fields};
  value.collections=fields.collections??[{id:'default',title:value.title,enabled:value.enabled,running:value.running,count:value.count}];
  return value;
};
test('temporarily hidden radial menu and notes stay out of catalogs and search',()=>{
  assert.equal(modules.find(item=>item.id==='radial').hidden,true);
  assert.equal(widgets.find(item=>item.id==='notes').hidden,true);
  const state=initialState();
  const desktop=catalog(state,false),widgetCatalog=catalog(state,true);
  assert.doesNotMatch(desktop,/轮盘菜单|Radial menu/);
  assert.doesNotMatch(widgetCatalog,/便签|Notes/);
  assert.doesNotMatch(search({...state,query:'轮盘菜单'}),/data-open="radial"/);
  assert.doesNotMatch(search({...state,query:'便签'}),/data-open="notes"/);
});
test('organizer bridge and state use a strict native contract',()=>{
  const sent=[];const bridge=createBridge({postMessage:value=>sent.push(value)});
  for(const c of [['enabled',true],['enabled',false],['material','frosted-glass'],['material','liquid-glass'],['reset'],['rename']])
    assert.equal(bridge.send('organizer',...c),true);
  assert.equal(validHostMessage(message()),true);assert.equal(validHostMessage({version:1,type:'navigate',page:'organizer'}),true);
  for(const fields of [{width:119},{width:1201},{height:215},{count:-1},{count:1.5},{count:Number.MAX_SAFE_INTEGER+1},{mode:'other'},{layout:'grid'},{title:''},{extra:true},{saved:true},
    {material:'solid'},{error:'arbitrary'}])assert.equal(validHostMessage(message(fields)),false,JSON.stringify(fields));
  assert.deepEqual(sent,['v1|organizer|enabled|true','v1|organizer|enabled|false','v1|organizer|material|frosted-glass','v1|organizer|material|liquid-glass','v1|organizer|reset','v1|organizer|rename']);
  let state=reduce(initialState(),{type:'request',scope:'organizer'});assert.equal(state.organizerStatus,'saving');
  state=reduce(state,{type:'host',message:message({enabled:true,running:true,count:3,title:'资料'})});
  assert.equal(state.organizerStatus,'saving');
  state=reduce(state,{type:'host',message:message({enabled:true,running:true,count:3,title:'资料',saved:true,result:'applied',loadStatus:'loaded'})});
  assert.equal(state.organizerStatus,'saved');assert.equal(state.organizer.count,3);
  state=reduce(state,{type:'host',message:message({saved:false,error:'save',result:'applied'})});
  assert.equal(state.organizerStatus,'error');assert.match(organizerStatus(state),/保存失败/);
  assert.equal(reduce(initialState(),{type:'unavailable',scope:'all'}).organizerStatus,'unavailable');
});
test('narrow native organizer snapshots and applied replies reach the real bridge subscriber',()=>{
  let receive;const sent=[];
  const bridge=createBridge({postMessage:value=>sent.push(value),addEventListener:(_,listener)=>{receive=listener;},removeEventListener:()=>{}});
  let state=initialState(),delivered=0;
  const unsubscribe=bridge.subscribe(host=>{++delivered;state=reduce(state,{type:'host',message:host});});
  for(const width of [120,121,160,180,181,319,359,360,420,720,1200]) {
    for(const layout of ['icons','list']) {
      const snapshot=message({width,height:569,layout,enabled:true,running:true,loadStatus:'loaded'});
      receive({data:snapshot});
      assert.equal(state.organizer.width,width,'host geometry must not be silently rejected');
      assert.equal(state.organizerStatus,'idle');
      assert.equal(state.organizer.enabled,true,'running widget must show enabled before any click');
      for(const enabled of [false,true]) {
        assert.equal(bridge.send('organizer','enabled',enabled),true);
        state=reduce(state,{type:'request',scope:'organizer',key:'enabled',value:enabled});
        const before=delivered;
        receive({data:message({width,height:569,layout,enabled,running:enabled,
          loadStatus:'loaded',result:'applied',saved:true})});
        assert.equal(delivered,before+1,'native success must reach the page');
        assert.equal(state.organizer.enabled,enabled);
        assert.equal(state.organizerStatus,'saved','a real reply must end Starting or Stopping');
        assert.equal(state.organizerPending,null);
      }
    }
  }
  for(const width of [119,1201,120.5])assert.equal(validHostMessage(message({width})),false);
  unsubscribe();
});
test('organizer accepts collapsed native geometry and complete collection snapshots without relaxing other widgets',()=>{
  const collapsed=message({mode:'collapsed',width:260,height:44});
  assert.equal(validHostMessage(collapsed),true);
  let receive;
  const bridge=createBridge({addEventListener:(_,listener)=>{receive=listener;},removeEventListener:()=>{}});
  let collapsedState=reduce(initialState(),{type:'request',scope:'organizer'});
  const unsubscribe=bridge.subscribe(host=>{collapsedState=reduce(collapsedState,{type:'host',message:host});});
  receive({data:{...collapsed,enabled:true,running:true,loadStatus:'loaded',result:'applied',saved:true,
    collections:[{...collapsed.collections[0],enabled:true,running:true}]}});
  assert.equal(collapsedState.organizerStatus,'saved','44 DIP native strip acknowledgement must settle a pending request');
  assert.equal(collapsedState.organizer.mode,'collapsed');assert.equal(collapsedState.organizer.height,44);
  unsubscribe();
  const second={id:'12345678-1234-1234-1234-1234567890ab',title:'工作资料',enabled:true,running:true,count:8};
  const multi=message({enabled:true,running:true,collections:[{id:'default',title:'桌面收纳',enabled:true,running:true,count:0},second]});
  assert.equal(validHostMessage(multi),true);
  const state=reduce(initialState(),{type:'host',message:multi});
  assert.deepEqual(state.organizer.collections,multi.collections);
  for(const fields of [{mode:'collapsed',width:180,height:216},{mode:'collapsed',width:259,height:44},
    {mode:'collapsed',width:261,height:44},{mode:'collapsed',width:260,height:43},{mode:'collapsed',width:260,height:45},
    {mode:'collapsed',width:260.5,height:44},{mode:'expanded',width:260,height:44},
    {mode:'expanded',width:119,height:216},{mode:'expanded',width:1201,height:216},{mode:'expanded',width:180,height:215},
    {collections:[]},{collections:[second]},
    {collections:[...multi.collections,second]},
    {collections:[{...multi.collections[0],extra:true}]},
    {collections:[{...multi.collections[0],enabled:'true'}]},
    {collections:[{...multi.collections[0],count:1.5}]},
    {collections:[{...multi.collections[0],id:'not-a-guid'}]}])
    assert.equal(validHostMessage(message(fields)),false,JSON.stringify(fields));
  for(const error of ['editor','open','invalid','target','limit']) {
    assert.equal(validHostMessage(message({error})),true,error);
    const failure=reduce(initialState(),{type:'host',message:message({error})});
    assert.doesNotMatch(organizerStatus(failure),/配置读取失败/);
  }
  for(const type of ['performance-state','almanac-state']) {
    const other={version:1,type,enabled:false,running:false,locked:false,material:'liquid-glass',
      materialStatus:'inactive',loadStatus:'fresh',error:'',width:180,height:216,result:'snapshot',saved:false};
    assert.equal(validHostMessage(other),false,'small organizer bounds do not weaken unrelated widgets');
  }
});
test('large organizer counts reach subscribers and finish pending requests',()=>{
  let receive;
  const bridge=createBridge({postMessage:()=>{},addEventListener:(_,listener)=>{receive=listener;},removeEventListener:()=>{}});
  let state=initialState(),delivered=0;
  const unsubscribe=bridge.subscribe(host=>{++delivered;state=reduce(state,{type:'host',message:host});});
  for(const count of [121,256,257,1025,10000]){
    state=reduce(state,{type:'request',scope:'organizer',key:'enabled',value:true});
    const reply=message({count,enabled:true,running:true,loadStatus:'loaded',result:'applied',saved:true});
    reply.collections.push({id:'12345678-1234-1234-1234-1234567890ab',title:'文件',enabled:true,running:true,count:count+1});
    const before=delivered;receive({data:reply});
    assert.equal(delivered,before+1);assert.equal(state.organizer.count,count);
    assert.equal(state.organizer.collections[1].count,count+1);
    assert.equal(state.organizerStatus,'saved');assert.equal(state.organizerPending,null);
  }
  for(const count of [-1,1.5,Number.MAX_SAFE_INTEGER+1,'1025',null]){
    const reply=message({count:1025});reply.collections[0].count=count;
    assert.equal(validHostMessage(reply),false,'invalid or inconsistent counts remain rejected');
  }
  unsubscribe();
});
test('closed organizer windows are restored individually through settings',()=>{
  const primary={id:'default',title:'桌面',enabled:true,running:false,count:3,windowHidden:true};
  const added={id:'dbb721d8-c09c-4f6e-a97f-6c39374bc320',title:'新增',enabled:true,running:true,count:7};
  const snapshot=message({title:added.title,count:added.count,selectedCollectionId:added.id,
    enabled:true,running:true,collections:[primary,added]});
  assert.equal(validHostMessage(snapshot),true);
  for(const invalid of [{...primary,running:true},{...primary,windowHidden:'true'}])
    assert.equal(validHostMessage({...snapshot,collections:[invalid,added]}),false);
  const state=reduce(initialState(),{type:'host',message:snapshot});
  const html=organizerPage(state);
  assert.match(html,/已关闭的收纳窗口/);
  assert.match(html,/data-organizer-show-collection="default"[^>]*>重新显示/);
  assert.doesNotMatch(html,new RegExp(`data-organizer-show-collection="${added.id}"`));
  for(const disabled of [{...state,organizerStatus:'saving'},{...state,organizerStatus:'unavailable'},
    {...state,organizer:{...state.organizer,enabled:false}}])
    assert.match(organizerPage(disabled),/data-organizer-show-collection="default"[^>]*disabled>/);
  assert.doesNotMatch(organizerPage(initialState()),/已关闭的收纳窗口/);
  const sent=[];
  const bridge=createBridge({postMessage:value=>sent.push(value)});
  assert.equal(bridge.organizer('show-collection',{collectionId:'default'}),true);
  assert.equal(bridge.organizer('show-collection',{collectionId:'invalid'}),false);
  assert.equal(bridge.organizer('show-collection',{collectionId:'default',extra:true}),false);
  assert.deepEqual(sent,[{version:1,scope:'organizer',action:'show-collection',collectionId:'default'}]);
});
test('organizer validates selected collection data separately from the module switch',()=>{
  const primary={id:'default',title:'桌面',enabled:true,running:true,count:3};
  const files={id:'d0c00000-0000-4000-8000-000000000002',title:'文件',enabled:true,running:true,count:7};
  const selected=message({title:files.title,count:files.count,instance:2,instances:2,
    enabled:true,running:true,selectedCollectionId:files.id,collections:[primary,files]});
  let receive;
  const bridge=createBridge({addEventListener:(_,listener)=>{receive=listener;},removeEventListener:()=>{}});
  const delivered=[];
  const unsubscribe=bridge.subscribe(host=>delivered.push(host));
  receive({data:selected});
  assert.deepEqual(delivered,[selected],'selection must reach the page with both independent collection records');
  for(const invalid of [
    {selectedCollectionId:'default'},{selectedCollectionId:'d0c00000-0000-4000-8000-000000000003'},
    {selectedCollectionId:null},{selectedCollectionId:2},{title:primary.title},{count:primary.count},
    {enabled:false},{collections:[files]},
  ]) assert.equal(validHostMessage({...selected,...invalid}),false,JSON.stringify(invalid));
  const legacy={...selected,title:primary.title,count:primary.count,instance:1};
  delete legacy.selectedCollectionId;
  assert.equal(validHostMessage(legacy),true,'legacy snapshots still describe the default collection');
  assert.equal(validHostMessage({...legacy,title:files.title,count:files.count}),false);
  unsubscribe();
});
test('organizer settings distinguish real file returns from legacy reference removal',()=>{
  const state=reduce(initialState(),{type:'host',message:message({enabled:true,running:true,count:7,locked:true,material:'frosted-glass',width:520,height:400})});
  const html=organizerPage(state);
  assert.doesNotMatch(html,/data-action="organizer-toggle"/);
  assert.match(card({id:'organizer',title:'图标收纳'},state,true),/aria-checked="true"[^>]*data-action="organizer-toggle"/);
  assert.match(html,/data-select-value="frosted-glass"/);
  const details=organizerPage(state,'details');
  assert.match(details,/显示方式.*折叠或展开.*列表或图标/);
  assert.match(details,/右键图标.*删除设置.*移出收纳.*保留原文件/);
  assert.match(details,/删除图标.*确认.*回收站/);
  assert.match(details,/拖入文件、文件夹或快捷方式会移动原件/);
  assert.match(details,/送回公共桌面/);
  assert.doesNotMatch(html,/未接入/);
  const pending=reduce(state,{type:'request',scope:'organizer'});
  assert.match(card({id:'organizer',title:'图标收纳'},pending,true),/data-action="organizer-toggle" disabled/);
  assert.equal(organizerNotice(pending),null);
  const closed=reduce(pending,{type:'host',message:message({enabled:false,running:false,result:'applied',saved:true,loadStatus:'loaded'})});
  assert.match(organizerNotice(closed,{previousStatus:'saving'}),/已关闭/);
  assert.equal(organizerNotice(closed,{previousStatus:'saved'}),null,'no repeated close notice on routine snapshots');
});
test('stored files, legacy references and uncollected desktop files are distinct in the picker protocol',()=>{
  const item={id:'fa000000-0000-4000-8000-000000000001',name:'test.txt',kind:'file',collectionId:'default',pinned:false};
  const collection={id:'default',title:'桌面收纳',enabled:false,running:false,count:1,legacyCount:1};
  const snapshot=message({count:1,collections:[collection],items:[{...item,managed:false}]});
  assert.equal(validHostMessage(snapshot),true);
  assert.equal(validHostMessage({...snapshot,items:[{...item,collectionId:'',managed:false}]}),true);
  assert.equal(validHostMessage({...snapshot,items:[{...item,collectionId:'',managed:true}]}),false);
  assert.equal(validHostMessage({...snapshot,collections:[{...collection,legacyCount:2}]}),false);
  assert.equal(initialState().organizer.collectNew,false);
  const html=organizerPage(reduce(initialState(),{type:'host',message:snapshot}));
  assert.match(html,/打开收纳文件夹/);
  assert.match(html,/移入本框旧项目（1）/);
  const bridge=createBridge({postMessage(){}});
  for(const action of ['open-folder','collect-references']){
    assert.equal(bridge.organizer(action,{collectionId:'default'}),true);
    assert.equal(bridge.organizer(action,{collectionId:'../test'}),false);
  }
});

test('organizer settings omit collected-item statistics while retaining controls and native counts',()=>{
  try {
    for(const language of ['zh-CN','en'])for(const count of [0,1,73]){
      setLanguage(language);
      const state=reduce(initialState(),{type:'host',message:message({count,iconScale:70,loadStatus:'loaded'})});
      const html=organizerPage(state);
      assert.equal(state.organizer.count,count,'native count data is still retained');
      assert.doesNotMatch(html,/已收纳项目|Collected items|\d+ 个项目|\d+ items?/);
      assert.equal((html.match(/class="setting-row(?:\s|")/g)||[]).length,6,'settings expose name, material, size, spacing, name visibility and collecting new icons');
      assert.match(html,/data-organizer-title[\s\S]*id="organizer-material"/);
      assert.doesNotMatch(html,/data-action="organizer-rename"/);
      assert.ok(html.indexOf('id="organizer-material"')<html.indexOf('id="organizer-icon-scale"'));
      assert.ok(html.indexOf('id="organizer-icon-scale"')<html.indexOf('id="organizer-icon-spacing"'));
      assert.ok(html.indexOf('id="organizer-icon-spacing"')<html.indexOf('data-action="organizer-show-names"'));
      assert.ok(html.indexOf('data-action="organizer-show-names"')<html.indexOf('data-action="organizer-reset"'));
      const groupTitles=language==='zh-CN'?['材质','图标']:['Material','Icons'];
      assert.ok(html.includes(`<h2>${groupTitles[0]}</h2>`));
      assert.ok(html.includes(`<h2>${groupTitles[1]}</h2>`));
      assert.match(html,/data-settings-scope="organizer"/);
      assert.match(html,/id="organizer-icon-scale-number" type="number"/);
      assert.match(html,/id="organizer-icon-spacing-number" type="number"/);
    }
  } finally {setLanguage('zh-CN');}
});
test('organizer icon size is bounded, acknowledged and exposed as a slider',()=>{
  assert.equal(initialState().organizer.iconScale,70);
  assert.match(organizerPage(initialState(),'details'),/两个标签.*70%/);
  const sent=[];const bridge=createBridge({postMessage:value=>sent.push(value)});
  for(const scale of [50,51,100,119,120]){
    assert.equal(bridge.send('organizer','iconScale',scale),true);
    const host=message({iconScale:scale,width:120});assert.equal(validHostMessage(host),true);
    const state=reduce(initialState(),{type:'host',message:host});
    assert.equal(state.organizer.iconScale,scale);
    assert.match(organizerPage(state),new RegExp(`id="organizer-icon-scale"[^>]*min="50"[^>]*max="120"[^>]*value="${scale}"`));
    assert.match(organizerPage(state),/id="organizer-icon-scale-number" type="number"/);
  }
  for(const scale of [49,121,90.5,'100',null]){
    assert.equal(bridge.send('organizer','iconScale',scale),false);
    assert.equal(validHostMessage(message({iconScale:scale})),false);
  }
  assert.equal(reduce(initialState(),{type:'host',message:message()}).organizer.iconScale,100);
  assert.doesNotMatch(organizerPage(initialState()),/收缩模式|展开模式/);
});

test('organizer spacing and name visibility are persisted settings with compatible defaults',()=>{
  const sent=[],bridge=createBridge({postMessage:value=>sent.push(value)});
  assert.equal(initialState().organizer.iconSpacing,8);
  assert.equal(initialState().organizer.showNames,true);
  for(const spacing of [0,1,8,23,24]){
    assert.equal(bridge.send('organizer','iconSpacing',spacing),true);
    const host=message({iconSpacing:spacing,showNames:false});
    assert.equal(validHostMessage(host),true);
    const state=reduce(initialState(),{type:'host',message:host});
    assert.equal(state.organizer.iconSpacing,spacing);
    assert.equal(state.organizer.showNames,false);
    const html=organizerPage(state);
    assert.match(html,new RegExp(`id="organizer-icon-spacing"[^>]*min="0"[^>]*max="24"[^>]*value="${spacing}"`));
    assert.match(html,/aria-checked="false"[^>]*data-action="organizer-show-names"/);
  }
  for(const spacing of [-1,25,8.5,'8',null]){
    assert.equal(bridge.send('organizer','iconSpacing',spacing),false);
    assert.equal(validHostMessage(message({iconSpacing:spacing})),false);
  }
  for(const showNames of [1,'true',null])assert.equal(validHostMessage(message({showNames})),false);
  const legacy=reduce(initialState(),{type:'host',message:message()});
  assert.equal(legacy.organizer.iconSpacing,8);
  assert.equal(legacy.organizer.showNames,true);
});

test('organizer switch immediately shows the requested direction, then settles on host success or failure',()=>{
  for(const enabled of [true,false]) {
    const confirmed=reduce(initialState(),{type:'host',message:message({enabled:!enabled,running:!enabled})});
    const pending=reduce(confirmed,{type:'request',scope:'organizer',key:'enabled',value:enabled});
    assert.equal(pending.organizer.enabled,!enabled,'request must not overwrite confirmed runtime');
    assert.match(card({id:'organizer',title:'图标收纳'},pending,true),new RegExp(`aria-checked="${enabled}"`));
    assert.match(card({id:'organizer',title:'图标收纳'},pending,true),/aria-busy="true"/);
    assert.match(organizerStatus(pending),enabled?/正在开启/:/正在关闭/);
    const snapshot=reduce(pending,{type:'host',message:message({enabled:!enabled,running:!enabled})});
    assert.match(card({id:'organizer',title:'图标收纳'},snapshot,true),new RegExp(`aria-checked="${enabled}"`));
    for(const error of ['', 'save','runtime']) {
      const actual=error?!enabled:enabled;
      const applied=reduce(snapshot,{type:'host',message:message({enabled:actual,running:actual,error,result:'applied',saved:!error})});
      assert.equal(applied.organizerPending,null);
      assert.match(card({id:'organizer',title:'图标收纳'},applied,true),new RegExp(`aria-checked="${actual}"`));
      assert.doesNotMatch(card({id:'organizer',title:'图标收纳'},applied,true),/aria-busy="true"/);
    }
    for(const scope of ['organizer','all']) {
      const disconnected=reduce(pending,{type:'unavailable',scope});
      assert.equal(disconnected.organizerPending,null);
      assert.match(card({id:'organizer',title:'图标收纳'},disconnected,true),new RegExp(`aria-checked="${!enabled}"`));
    }
  }
});

test('organizer custom classification rules and manual icon selection contracts',()=>{
  const sent=[];const bridge=createBridge({postMessage:value=>sent.push(value)});
  assert.equal(bridge.organizer('add-rule',{name:'图片',presets:['images'],extensions:['.psd'],collectionId:'',targetMode:'standalone'}),true);
  assert.equal(bridge.organizer('add-rule',{name:'常用软件',presets:['applications'],extensions:[],collectionId:'',targetMode:'tab'}),true);
  assert.equal(bridge.organizer('detach-tab',{collectionId:'default'}),true);
  assert.equal(bridge.organizer('update-rule',{id:'11111111-1111-4111-8111-111111111111',name:'图片',collectionId:'default',enabled:true,presets:['images'],extensions:[]}),true);
  assert.equal(bridge.organizer('toggle-rule',{id:'11111111-1111-4111-8111-111111111111',enabled:false}),true);
  assert.equal(bridge.organizer('move-rule',{id:'11111111-1111-4111-8111-111111111111',direction:'up'}),true);
  assert.equal(bridge.organizer('delete-rule',{id:'11111111-1111-4111-8111-111111111111'}),true);
  assert.equal(bridge.organizer('create-collection',{title:'工作区',itemIds:['22222222-2222-4222-8222-222222222222']}),true);
  assert.equal(bridge.organizer('move-items',{targetCollectionId:'default',itemIds:['22222222-2222-4222-8222-222222222222']}),true);

  assert.equal(bridge.organizer('add-rule',{name:'空',presets:[],extensions:[]}),false);
  assert.equal(bridge.organizer('add-rule',{name:'坏模式',presets:['images'],extensions:[],targetMode:'other'}),false);
  assert.equal(bridge.organizer('add-rule',{name:'坏后缀',presets:[],extensions:['bad ext']}),false);
  assert.equal(bridge.organizer('move-items',{targetCollectionId:'default',itemIds:[]}),false);
  assert.equal(sent.length,9);

  const rules=[{id:'11111111-1111-4111-8111-111111111111',name:'图片',collectionId:'default',enabled:true,presets:['images'],extensions:['.psd']}];
  const items=[{id:'22222222-2222-4222-8222-222222222222',name:'photo.png',kind:'file',collectionId:'default',pinned:true}];
  const rich=message({rules,items,canDetach:true});
  assert.equal(validHostMessage(rich),true);
  assert.equal(validHostMessage(message({canDetach:'yes'})),false);
  assert.equal(validHostMessage(message({rules:[{...rules[0],collectionId:'33333333-3333-4333-8333-333333333333'}]})),false);
  assert.equal(validHostMessage(message({items:[{...items[0],kind:'other'}]})),false);

  const reduced=reduce(initialState(),{type:'host',message:rich});
  assert.deepEqual(reduced.organizer.rules,rules);
  assert.deepEqual(reduced.organizer.items,items);
  assert.equal(reduced.organizer.canDetach,true);

  const html=organizerPage(reduced);
  assert.equal((html.match(/class="setting-row(?:\s|")/g)||[]).length,6,'still keeps exact 6 setting-rows');
  assert.doesNotMatch(html,/已收纳项目|Collected items|\d+ 个项目|\d+ items?/);
  assert.ok(html.indexOf('data-organizer-open-picker="create"')<html.indexOf('id="organizer-material"'));
  assert.match(html,/data-organizer-detach-tab(?:\s|>)/);
  assert.doesNotMatch(html,/data-organizer-detach-tab[^>]*hidden/);
  assert.match(organizerPage(reduce(initialState(),{type:'host',message:message({canDetach:false})})),/data-organizer-detach-tab[^>]*hidden/);
  assert.match(html,/data-organizer-preset-add="applications"/);
  assert.match(html,/data-organizer-preset-add="images"/);
  assert.match(html,/data-organizer-rule-id="11111111-1111-4111-8111-111111111111"/);
  assert.match(html,/data-organizer-open-picker="move"/);
  assert.match(html,/data-organizer-open-picker="create"/);
  assert.match(organizerPage(reduced,'details'),/自动分类规则[\s\S]*移动到收纳盒/);
});

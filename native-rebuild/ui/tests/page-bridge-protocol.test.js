// The page's send() allowlist (ui/bridge.js) and the host's parser
// (core/ui/page_bridge.cpp) are written separately. This test reads the C++
// table and checks both directions: every message the host accepts can be
// sent by the page, and every message the page sends is accepted by the host.
import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {createBridge} from '../bridge.js';
import {dockIconSpacings,dockPage,validDockState} from '../dock.js';
import {validRadialShortcut} from '../radial.js';
import {validExpandedLayout} from '../expanded-widgets.js';
import {initialState,reduce} from '../state.js';

const source = readFileSync(new URL('../../core/ui/page_bridge.cpp', import.meta.url), 'utf8');
const layoutSource = readFileSync(new URL('../../core/dynamic_island/expanded_widgets.h', import.meta.url), 'utf8');
const layoutConstants=new Map();
for(const [,name,expression] of layoutSource.matchAll(/inline constexpr unsigned (\w+)=([^;]+);/g)){
  const terms=expression.split('+').map(term=>term.trim());
  assert.ok(terms.every(term=>/^\d+$/.test(term)||layoutConstants.has(term)),`unrecognized layout limit: ${expression}`);
  layoutConstants.set(name,terms.reduce((value,term)=>value+(layoutConstants.has(term)?layoutConstants.get(term):Number(term)),0));
}
const exact = new Set([...source.matchAll(/\{\s*L"(v1\|[^"]*)"\s*,\s*PageCommand::\w+\s*\}/g)].map(m => m[1]));
const dockModel = readFileSync(new URL('../../core/dock/dock_model.h', import.meta.url), 'utf8');
const namedLimits = {'dynamic_island::ExpandedLayoutMaximum': layoutConstants.get('ExpandedLayoutMaximum')};
for (const [,name,value] of dockModel.matchAll(/\b((?:Min|Max)(?:IconSpacing|ControlIconScale|ControlIconSpacing))\s*=\s*(\d+)/g))
  namedLimits[`dock::${name}`] = Number(value);
const numeric = [...source.matchAll(/\{L"(v1\|[^"]*\|)",(\w+(?:::\w+)?),(\w+(?:::\w+)?),PageCommand::\w+\}/g)]
  .map(([,prefix,min,max]) => ({prefix, min: namedLimits[min] ?? Number(min), max: namedLimits[max] ?? Number(max)}));
const delay = source.match(/delayPrefix = L"(v1\|[^"]*\|)";[\s\S]*?if \(delay < (\d+) \|\| delay > (\d+)\)/);
numeric.push({prefix: delay[1], min: Number(delay[2]), max: Number(delay[3])});
// Drops carry files and go through postMessageWithAdditionalObjects, not send().
const dropMessages = ['v1|wallpaper|dropFiles', 'v1|music|dropFiles'];

const hostAccepts = message => exact.has(message) || numeric.some(({prefix, min, max}) => {
  if (!message.startsWith(prefix)) return false;
  const digits = message.slice(prefix.length);
  if (!/^(0|[1-9]\d{0,3})$/.test(digits)) return false;
  const value = Number(digits);
  if (value < min || value > max) return false;
  if (prefix === 'v1|dock|summonShortcut|') return hostSummonShortcut(value);
  return prefix !== 'v1|radial|shortcut|' || hostRadialShortcut(value);
});

// Evaluate the same shortcut predicates as the native host.
function shortcutPredicate(cpp, pattern) {
  const body = cpp.match(pattern)[1].replace(/const (int|bool|unsigned) /g, 'const ')
    .replace('code / 256', 'Math.trunc(code / 256)');
  return new Function('code', body);
}
const hostRadialShortcut = shortcutPredicate(source, /bool ValidRadialShortcut\(int code\) noexcept \{([\s\S]*?)\n\}/);
const dockSource = readFileSync(new URL('../../core/dock/dock_model.cpp', import.meta.url), 'utf8');
const hostSummonShortcut = shortcutPredicate(dockSource, /bool ValidSummonShortcut\(unsigned code\) noexcept \{([\s\S]*?)\n\}/);

const pageSends = parts => {
  const sent = [];
  const ok = createBridge({postMessage: value => sent.push(value)}).send(...parts);
  return ok ? sent[0] : null;
};
const toParts = message => message.split('|').slice(1)
  .map(part => part === 'true' ? true : part === 'false' ? false : part);

test('the C++ table was read', () => {
  assert.ok(exact.size > 100, `exact commands: ${exact.size}`);
  assert.ok(numeric.length >= 16, `numeric command ranges: ${numeric.length}`);
  for (const {prefix,min,max} of numeric) assert.ok(Number.isInteger(min) && Number.isInteger(max), prefix);
  for (const message of dropMessages) assert.ok(exact.has(message), message);
});

test('every exact host command can be sent by the page', () => {
  for (const message of exact) {
    if (dropMessages.includes(message)) continue;
    assert.equal(pageSends(toParts(message)), message, message);
  }
});

test('numeric ranges agree at and beyond both ends', () => {
  for (const {prefix, min, max} of numeric) {
    // Per-style settings carry an extra word: v1|spectrum|blocks|barWidth|9.
    const words = prefix.split('|').slice(1, -1);
    if (words[0] === 'radial' || prefix === 'v1|dock|summonShortcut|') continue;  // checked value by value below
    for (const value of [min, max]) {
      const message=pageSends([...words, value]);
      if(prefix==='v1|dynamicIsland|expandedLayout|') {
        assert.equal(message!==null,validExpandedLayout(value),prefix+value);
        if(message!==null)assert.equal(hostAccepts(message),true,message);
      } else assert.equal(message,prefix+value,prefix+value);
    }
    for (const value of [min - 1, max + 1]) assert.equal(pageSends([...words, value]), null, prefix + value);
  }
});

test('radial shortcuts agree for every code', () => {
  for (let code = -1; code <= 4096; ++code) {
    assert.equal(validRadialShortcut(code), code >= 1 && code <= 4095 && hostRadialShortcut(code), String(code));
    assert.equal(pageSends(['radial', 'shortcut', code]) !== null, hostAccepts(`v1|radial|shortcut|${code}`), String(code));
  }
});

test('Dock summon shortcuts agree for every code', () => {
  for (let code = -1; code <= 4096; ++code) {
    assert.equal(pageSends(['dock', 'summonShortcut', code]) !== null, hostAccepts(`v1|dock|summonShortcut|${code}`), String(code));
  }
});

test('everything the page sends is accepted by the host', () => {
  const words = new Set(), numbers = new Set([0, 1, -1]);
  for (const message of exact) for (const part of message.split('|').slice(1)) words.add(part);
  for (const {prefix, min, max} of numeric) {
    for (const part of prefix.split('|').slice(1, -1)) words.add(part);
    for (const value of [min - 1, min, min + 1, max - 1, max, max + 1]) numbers.add(value);
  }
  // Names the page knows that the host table may not mention.
  const page = readFileSync(new URL('../bridge.js', import.meta.url), 'utf8');
  const send = page.slice(page.indexOf('send(...parts)'), page.indexOf('subscribe(callback)'));
  for (const m of send.matchAll(/['"]([A-Za-z][\w-]*)['"]/g)) words.add(m[1]);
  for (const m of page.matchAll(/^const (?:styles|themes|materials|cities) = \[([^\]]*)\]/gm))
    for (const w of m[1].matchAll(/"([^"]+)"/g)) words.add(w[1]);
  words.add('solid');
  const kinds = [...words], values = [...words, true, false, ...numbers];
  let accepted = 0;
  for (const kind of kinds) {
    const single = pageSends([kind]);
    if (single !== null) { ++accepted; assert.ok(hostAccepts(single), single); }
    for (const action of kinds) {
      const pair = pageSends([kind, action]);
      if (pair !== null) { ++accepted; assert.ok(hostAccepts(pair), pair); }
      for (const value of values) {
        const triple = pageSends([kind, action, value]);
        if (triple !== null) { ++accepted; assert.ok(hostAccepts(triple), triple); }
      }
    }
  }
  assert.ok(accepted > exact.size, `accepted ${accepted}`);
});

test('Dock icon spacing accepts the same range in the controls, bridge and host snapshots', () => {
  const prefix = 'v1|dock|iconSpacing|';
  const {min,max} = numeric.find(command=>command.prefix===prefix);
  assert.deepEqual(dockIconSpacings,Array.from({length:max-min+1},(_,index)=>min+index));
  const state = initialState();
  const snapshot = {version:1,type:'dock-state',...state.dock,materialStatus:'native-ready',
    loadStatus:'loaded',error:'',result:'snapshot',saved:false};
  for (const value of [min,24,48,max,min-1,max+1]) {
    const valid = value>=min&&value<=max;
    assert.equal(pageSends(['dock','iconSpacing',value]),valid?prefix+value:null);
    assert.equal(validDockState({...snapshot,iconSpacing:value}),valid);
  }
  const renderedDock = dockPage({...state,dock:{...state.dock,iconSpacing:max}});
  for (const id of ['dock-icon-spacing','dock-icon-spacing-number'])
    assert.match(renderedDock,new RegExp(`id="${id}"[^>]*min="${min}" max="${max}"[^>]*value="${max}"`));
});

test('Dock system button size and spacing are separate settings through the page bridge', () => {
  const state = initialState();
  const snapshot = {version:1,type:'dock-state',...state.dock,iconScale:83,iconSpacing:23,materialStatus:'native-ready',
    loadStatus:'loaded',error:'',result:'snapshot',saved:false};
  delete snapshot.controlIconScale;
  delete snapshot.controlIconSpacing;
  const previous = reduce(state,{type:'host',message:snapshot});
  assert.equal(validDockState(snapshot),true);
  assert.equal(previous.dock.controlIconScale,83);
  assert.equal(previous.dock.controlIconSpacing,10);

  const message = {...snapshot,controlIconScale:104,controlIconSpacing:13,result:'applied',saved:true};
  assert.equal(validDockState(message),true);
  const confirmed = reduce(previous,{type:'host',message});
  assert.equal(confirmed.dockStatus,'saved');
  assert.equal(confirmed.dock.iconScale,83);
  assert.equal(confirmed.dock.iconSpacing,23);
  const rendered = dockPage(confirmed);
  for (const [key,id] of [['controlIconScale','dock-control-icon-scale'],['controlIconSpacing','dock-control-icon-spacing']]) {
    const prefix = `v1|dock|${key}|`;
    const {min,max} = numeric.find(command=>command.prefix===prefix);
    const selected = message[key];
    assert.equal(confirmed.dock[key],selected);
    for (const value of [min,selected,max,min-1,max+1]) {
      const valid = value>=min&&value<=max;
      assert.equal(pageSends(['dock',key,value]),valid?prefix+value:null);
      assert.equal(validDockState({...message,[key]:value}),valid);
    }
    for (const fieldId of [id,`${id}-number`])
      assert.match(rendered,new RegExp(`id="${fieldId}"[^>]*min="${min}" max="${max}"[^>]*value="${selected}"`));
  }
});

// Slider, number field and validator ranges must match the host command ranges.
test('settings page controls use the host ranges', () => {
  const read = name => readFileSync(new URL(`../${name}`, import.meta.url), 'utf8');
  const host = Object.fromEntries(numeric.map(({prefix, min, max}) => [prefix, [min, max]]));
  const found = [];
  const expect = (where, prefix, min, max) => found.push({where, prefix, actual: [Number(min), Number(max)]});
  const dock = read('dock.js'), organizer = read('organizer.js'), minimize = read('minimize.js'),
    icons = read('desktop-icons.js'), controls = read('component-settings-commands.js');
  const dockKey = {'dock-icon-scale': 'iconScale', 'dock-bottom-offset': 'bottomOffset', 'dock-icon-spacing': 'iconSpacing',
    'dock-position-offset': 'positionOffset', 'dock-reflection-ratio': 'reflectionRatio', 'dock-reflection-transparency': 'reflectionTransparency',
    'dock-launchpad-scale': 'launchpadScale', 'dock-launchpad-icon-scale': 'launchpadIconScale'};
  for (const m of dock.matchAll(/rangeControl\('([\w-]+)',t\([^)]*\),[^,]+,(\d+),(\d+),/g))
    expect(`dock.js slider ${m[1]}`, `v1|dock|${dockKey[m[1]]}|`, m[2], m[3]);
  for (const m of dock.matchAll(/syncRange\('([\w-]+)',[^,]+,(\d+),(\d+),/g))
    expect(`dock.js sync ${m[1]}`, `v1|dock|${dockKey[m[1]]}|`, m[2], m[3]);
  for (const m of dock.matchAll(/inRange\(message\.(\w+),(\d+),(\d+)\)/g))
    if (host[`v1|dock|${m[1]}|`]) expect(`dock.js state ${m[1]}`, `v1|dock|${m[1]}|`, m[2], m[3]);
  for (const [id,key,label] of [['organizer-icon-scale','iconScale','icon scale'],
    ['organizer-icon-spacing','iconSpacing','icon spacing']]) {
    const range=organizer.match(new RegExp(`ettingsRange\\((?:root,)?'${id}',[^]*?\\?\\?\\d+,(\\d+),(\\d+),`));
    assert.ok(range,`organizer.js declares ${label} range`);
    expect(`organizer.js ${label}`, `v1|organizer|${key}|`, range[1], range[2]);
  }
  for (const m of minimize.matchAll(/'(durationMs|unhideDurationMs)',(\d+),(\d+)\)/g))
    expect(`minimize.js ${m[1]}`, `v1|minimize|${m[1]}|`, m[2], m[3]);
  const duration = controls.match(/const min=key==='durationMs'\?(\d+):(\d+),max=key==='durationMs'\?(\d+):(\d+);/);
  assert.ok(duration,'component number controller declares both duration limits');
  expect('component durationMs', 'v1|minimize|durationMs|', duration[1], duration[3]);
  expect('component unhideDurationMs', 'v1|minimize|unhideDurationMs|', duration[2], duration[4]);
  const delay = icons.match(/id="icons-delay" type="number" min="(\d+)" max="(\d+)"/);
  expect('desktop-icons.js delay', 'v1|icons|delay|', delay[1], delay[2]);
  assert.ok(found.length >= 19, `controls found: ${found.length}`);
  for (const {where, prefix, actual} of found) assert.deepEqual(actual, host[prefix], `${where} (${prefix})`);
});

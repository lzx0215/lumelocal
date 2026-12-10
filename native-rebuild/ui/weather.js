import {escapeHTML as h} from './dom.js';
import {settingsFrame,settingsSelect,syncSettingsSelect,settingsReset} from './settings-frame.js';
import {glassSettingsSection} from './glass-settings.js';
import {t} from './localization.js';

export const weatherStyles=()=>[['1',t('样式一','Style 1')],['2',t('样式二','Style 2')],['3',t('样式三','Style 3')],['4',t('样式四','Style 4')]];
const materials=()=>[['liquid-glass',t('液态玻璃','Liquid glass')],['frosted-glass',t('磨砂玻璃','Frosted glass')],['none',t('无材质','No material')]];
export const weatherCities=[['auto','自动定位'],['beijing','北京'],['shanghai','上海'],['guangzhou','广州'],
  ['shenzhen','深圳'],['hangzhou','杭州'],['chengdu','成都'],['wuhan','武汉'],['nanjing','南京']];
const importLimit=4*1024;
const dateLabel=value=>new Date(value).toLocaleString();
const recordKey=record=>JSON.stringify(record?[record.observedAt,record.city,record.condition,record.temperature,record.humidity]:[]);
const localSummary=data=>data.localRecord?
  t(`上次记录：${data.localRecord.city}，${data.localRecord.condition}，${data.localRecord.temperature} °C（${dateLabel(data.localRecord.observedAt)}）`,
    `Last observation: ${data.localRecord.city}, ${data.localRecord.condition}, ${data.localRecord.temperature} °C (${dateLabel(data.localRecord.observedAt)})`):
  t('尚未录入本地天气。','No local observation yet.');
function observationForm(data,disabled){
  const record=data.localRecord||{};
  const field=(key,label,type,value,extra='')=>
    `<div class="setting-row"><label for="weather-local-${key}">${h(label)}</label><input id="weather-local-${key}" name="${key}" type="${type}" value="${h(String(value??''))}" ${extra}></div>`;
  return `<form data-local-weather-form data-weather-record="${h(recordKey(data.localRecord))}"><p data-weather-local-summary>${h(localSummary(data))}</p><fieldset ${disabled?'disabled':''} style="border:0;margin:0;padding:0">`+
    field('city',t('地点名称','Place name'),'text',record.city,'required maxlength="60"')+
    field('condition',t('天气状况','Conditions'),'text',record.condition,'required maxlength="40"')+
    field('temperature',t('气温（°C）','Temperature (°C)'),'number',record.temperature,'required min="-100" max="70" step="any"')+
    field('humidity',t('相对湿度（%）','Relative humidity (%)'),'number',record.humidity,'required min="0" max="100" step="any"')+
    field('observedAt',t('观测时间（留空使用当前时间）','Observation time (defaults to now)'),'datetime-local','')+
    `<div class="setting-row"><button class="settings-reset-button" type="submit">${t('保存本地天气','Save local weather')}</button></div>`+
    `<div class="setting-row"><label for="weather-local-file">${t('导入并替换当前天气（JSON）','Import and replace current weather (JSON)')}</label><input id="weather-local-file" type="file" accept=".json,application/json"></div>`+
    `<details><summary>${t('JSON 格式','JSON format')}</summary><pre>{"city":"上海","temperature":23,"humidity":56,"condition":"晴","observedAt":"2026-06-01T06:00:00Z"}</pre><p>${t('observedAt 使用 UTC 时间。可选 hourly（最多 6 项：time、temperature、condition）、forecast（最多 3 项：date、high、low、condition）。选择文件后导入，替换当前记录。','Use UTC for observedAt. Optional hourly (up to 6 rows: time, temperature, condition) and forecast (up to 3 rows: date, high, low, condition). Selecting a file replaces the current observation.')}</p></details>`+
    `</fieldset><p data-local-weather-feedback role="status"></p></form>`;
}
function setFeedback(form,text){const node=form?.querySelector('[data-local-weather-feedback]');if(node)node.textContent=text;}
function sendRecord(form,record){
  const host=globalThis.chrome?.webview;
  if(!host?.postMessage){setFeedback(form,t('桌面宿主未连接，无法保存。','The desktop host is disconnected.'));return;}
  try { host.postMessage({version:1,scope:'weather-local',action:'save',record}); }
  catch { setFeedback(form,t('本地保存失败。','Could not save locally.')); }
}
if(typeof document!=='undefined'){
  document.addEventListener('submit',event=>{
    const form=event.target.closest?.('[data-local-weather-form]');
    if(!form)return;
    event.preventDefault();
    if(!form.reportValidity())return;
    const values=new FormData(form), when=values.get('observedAt');
    const date=when?new Date(when):new Date();
    if(!Number.isFinite(date.valueOf())||date.valueOf()<=0||date>Date.now()){
      setFeedback(form,t('请填写 1970 年后且不晚于现在的观测时间。','Enter an observation time after 1970 and no later than now.'));return;
    }
    sendRecord(form,{city:values.get('city').trim(),condition:values.get('condition').trim(),
      temperature:Number(values.get('temperature')),humidity:Number(values.get('humidity')),observedAt:date.toISOString()});
  });
  document.addEventListener('change',async event=>{
    if(event.target.id!=='weather-local-file')return;
    const input=event.target, form=input.closest('form'), file=input.files?.[0];
    if(!file)return;
    try{
      if(file.size>importLimit)throw new Error();
      sendRecord(form,JSON.parse(await file.text()));
    }catch{setFeedback(form,t('请选择不超过 4 KiB 的天气 JSON 文件。','Choose a weather JSON file of 4 KiB or less.'));}
    finally{input.value='';}
  });
  globalThis.chrome?.webview?.addEventListener?.('message',({data})=>{
    if(data?.type!=='weather-local-result')return;
    const form=document.querySelector('[data-local-weather-form]');
    setFeedback(form,data.result==='saved'?t('本地记录已保存。','Saved locally.'):data.result==='write-error'?
      t('无法写入本地数据目录，原记录已保留。','Could not write to the local data directory. The previous observation was retained.'):
      t('数据格式或数值无效，请检查字段和观测时间。','Check the fields, ranges and observation time.'));
  });
}
export function weatherStatus(state) {
  if(state.weatherStatus==='saving')return '';
  if(state.weatherStatus==='loading')return t('正在读取设置...','Loading settings...');
  if(state.weatherStatus==='unavailable')return t('桌面宿主未连接，天气设置未保存','Desktop host disconnected. Weather settings were not saved.');
  if(state.weatherStatus==='error')return {
    runtime:t('天气组件启动失败，请检查安装文件','Could not start the weather widget. Check the installation files.'),
    layer:t('无法把天气组件放到桌面层，可能有更高权限的覆盖窗口；请关闭后重试','Could not place the weather widget on the desktop layer. A higher-privilege overlay may block it; close it and try again.'),
    save:t('天气设置保存失败，已恢复此前设置，请重试','Could not save weather settings. Previous settings restored. Please try again.'),
    rollback:t('天气组件恢复失败，请重新启用组件','Could not restore the weather widget. Enable it again.'),
  }[state.weatherError] || t('天气配置读取失败，当前使用默认设置；尚未保存','Could not load weather settings. Using defaults; not yet saved.');
  if(state.weatherLoadStatus==='recovered')return t('已从备份恢复天气配置，尚未保存到主配置','Weather settings restored from backup; not yet saved to the main configuration.');
  if(!state.weather.enabled)return '';
  if(state.weatherData.loading)return t('正在读取本地记录…','Reading the local observation…');
  if(!state.weatherData.localRecord&&!state.weatherData.hasWeather)return t('未录入本地天气','No local observation yet.');
  if(state.weatherMaterialStatus==='transparent-fallback')return t('当前使用兼容材质','Using a compatible material.');
  return '';
}
export function weatherNotice(state,{previousStatus,hasInlineStatus=false}={}) {
  if(hasInlineStatus)return null;
  if(['error','unavailable','recovered'].includes(state.weatherStatus))return weatherStatus(state);
  if(state.weatherStatus==='saved'&&previousStatus==='saving')return t('天气设置已应用并保存','Weather settings applied and saved');
  return null;
}
export function weatherPage(state,tab='settings') {
  const description=t('在桌面显示手动录入或从本地文件导入的天气。','Display weather entered here or imported from a local file.');
  const disabled=state.weatherStatus==='saving',p=state.weather;
  const body=tab==='settings'?
    observationForm(state.weatherData,disabled)+
    `<div class="setting-row"><label for="weather-style">${t('样式','Style')}</label>${settingsSelect('weather-style',t('样式','Style'),p.style||'1',weatherStyles(),disabled)}</div>`+
    `<div class="setting-row"><label for="weather-material">${t('材质设置','Material')}</label>${settingsSelect('weather-material',t('材质设置','Material'),p.material,materials(),disabled)}</div>`+
    glassSettingsSection('weather')+
    `${settingsReset('weather-reset',disabled)}`:
    `<div class="settings-details"><h3>${t('功能说明','About this widget')}</h3><p>${h(description)}</p><p>${t('组件可拖动、调整大小或锁定，位置随拖动保存。右键菜单或 F5 可重新读取本地天气。退出本地桌面 时组件一同关闭。','Drag, resize or lock the widget. Its position is saved when dragged. Reload local weather with the context menu or F5. The widget closes when you exit Local Desktop.')}</p>`+
    `</div>`;
  return settingsFrame({title:t('天气','Weather'),description,tab,body,status:weatherStatus(state),error:state.weatherStatus==='error',scope:'weather'});
}
export function syncWeatherControls(root,state) {
  const disabled=state.weatherStatus==='saving';
  root.querySelectorAll('[data-action="weather-toggle"]').forEach(button=>{
    button.classList.toggle('checked',state.weather.enabled);
    button.setAttribute('aria-checked',String(state.weather.enabled));button.disabled=disabled;
  });
  syncSettingsSelect(root,'weather-style',state.weather.style||'1',weatherStyles(),disabled);
  syncSettingsSelect(root,'weather-material',state.weather.material,materials(),disabled);
  const summary=root.querySelector('[data-weather-local-summary]');
  if(summary)summary.textContent=localSummary(state.weatherData);
  const form=root.querySelector('[data-local-weather-form]'),record=state.weatherData.localRecord;
  if(form && form.dataset.weatherRecord!==recordKey(record)){
    form.dataset.weatherRecord=recordKey(record);
    for(const key of ['city','condition','temperature','humidity'])form.elements.namedItem(key).value=record?.[key]??'';
    form.elements.namedItem('observedAt').value='';
  }
  const reset=root.querySelector('[data-action="weather-reset"]');if(reset)reset.disabled=disabled;
  const status=root.querySelector('[data-settings-scope="weather"] .status');
  if(status) {
    status.textContent=weatherStatus(state);status.hidden=!status.textContent;
    status.setAttribute('role',state.weatherStatus==='error'?'alert':'status');
    status.classList.toggle('error',state.weatherStatus==='error');
  }
}

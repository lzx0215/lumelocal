import {settingsFrame,settingsSelect,settingsGroup,syncSettingsSelect,settingsReset,syncSettingsControlBusy} from './settings-frame.js';
import {glassSettingsSection} from './glass-settings.js';
import {escapeHTML,toggle} from './dom.js';
import {t} from './localization.js';
import {organizerDisplayedEnabled} from './state.js';
import {settingsRange,syncSettingsRange} from './settings-range.js';
import {ORGANIZER_PRESETS,parseExtensionList} from './organizer-protocol.js';

const materials=()=>[['liquid-glass',t('液态玻璃','Liquid glass')],['frosted-glass',t('磨砂玻璃','Frosted glass')],['none',t('无材质','No material')]];
const presetLabels=()=>({
  applications:t('应用程序','Applications'),
  folders:t('文件夹','Folders'),
  images:t('图片','Images'),
  documents:t('文档','Documents'),
  videos:t('视频','Videos'),
  audio:t('音频','Audio'),
  archives:t('压缩包','Archives'),
  code:t('代码','Code'),
});
const storedHere=(item,id)=>item?.collectionId===id && item?.managed!==false;
const legacyCount=p=>(p.collections??[]).find(c=>c.id===(p.selectedCollectionId||'default'))?.legacyCount??0;
const migrationLabel=n=>t(`移入本框旧项目（${n}）…`,`Move legacy items here (${n})…`);
const kindLabel=kind=>({
  folder:t('文件夹','Folder'),
  shortcut:t('快捷方式','Shortcut'),
  file:t('文件','File'),
}[kind]||t('文件','File'));

function renderRulesList(state) {
  const rules=state.organizer.rules??[];
  const collections=state.organizer.collections??[];
  const disabled=['loading','saving','unavailable'].includes(state.organizerStatus);
  if(!rules.length) {
    return `<div class="organizer-empty-note">${escapeHTML(t('尚未添加自动分类规则，可点击上方常用分类快速创建。','No automatic classification rules yet. Use a preset above to create one.'))}</div>`;
  }
  const byId=new Map(collections.map(c=>[c.id,c.title]));
  const labels=presetLabels();
  return rules.map((rule,index)=>{
    const targetTitle=byId.get(rule.collectionId)||rule.collectionId;
    const parts=[
      ...rule.presets.map(p=>labels[p]||p),
      ...rule.extensions,
    ];
    return `<div class="organizer-rule-card${rule.enabled?'':' is-paused'}" data-organizer-rule-id="${escapeHTML(rule.id)}">
      <div class="organizer-rule-info">
        <div class="organizer-rule-title-line">
          <span class="organizer-rule-name">${escapeHTML(rule.name)}</span>
          <span class="organizer-badge">${escapeHTML(t(`标签：${targetTitle}`,`Tab: ${targetTitle}`))}</span>
          ${rule.enabled?'':`<span class="organizer-badge organizer-badge--muted">${escapeHTML(t('已停用','Paused'))}</span>`}
        </div>
        <div class="organizer-rule-meta">${escapeHTML(parts.join(' · '))}</div>
      </div>
      <div class="organizer-rule-actions">
        <button type="button" class="organizer-btn organizer-btn--sm" data-organizer-rule-move="up" data-rule-id="${escapeHTML(rule.id)}" ${disabled||index===0?'disabled':''} aria-label="${escapeHTML(t('上移优先级','Move up'))}">${escapeHTML(t('上移','Up'))}</button>
        <button type="button" class="organizer-btn organizer-btn--sm" data-organizer-rule-move="down" data-rule-id="${escapeHTML(rule.id)}" ${disabled||index===rules.length-1?'disabled':''} aria-label="${escapeHTML(t('下移优先级','Move down'))}">${escapeHTML(t('下移','Down'))}</button>
        <button type="button" class="organizer-btn organizer-btn--sm" data-organizer-rule-toggle="${escapeHTML(rule.id)}" data-rule-enabled="${String(rule.enabled)}" ${disabled?'disabled':''}>${escapeHTML(rule.enabled?t('停用','Pause'):t('启用','Enable'))}</button>
        <button type="button" class="organizer-btn organizer-btn--sm" data-organizer-rule-edit="${escapeHTML(rule.id)}" ${disabled?'disabled':''}>${escapeHTML(t('编辑','Edit'))}</button>
        <button type="button" class="organizer-btn organizer-btn--sm organizer-btn--danger" data-organizer-rule-delete="${escapeHTML(rule.id)}" ${disabled?'disabled':''}>${escapeHTML(t('删除','Delete'))}</button>
      </div>
    </div>`;
  }).join('');
}

function renderPresetBar(disabled) {
  const labels=presetLabels();
  return [...ORGANIZER_PRESETS.map(key=>
    `<button type="button" class="organizer-preset-chip" data-organizer-preset-add="${key}" ${disabled?'disabled':''}>+ ${escapeHTML(labels[key])}</button>`
  ),`<button type="button" class="organizer-preset-chip" data-organizer-preset-add="custom" ${disabled?'disabled':''}>+ ${escapeHTML(t('自定义','Custom'))}</button>`].join('');
}
const canShowWindow=state=>state.organizer.enabled&&!['loading','saving','unavailable'].includes(state.organizerStatus);
const hiddenWindowMarkup=new WeakMap();
function renderHiddenWindows(state) {
  const windows=(state.organizer.collections??[]).filter(collection=>collection.windowHidden===true);
  if(!windows.length)return '';
  const disabled=canShowWindow(state)?'':'disabled';
  const rows=windows.map(({id,title})=>`<div class="setting-row">
    <span class="setting-row__label">${escapeHTML(title)}</span>
    <button type="button" class="organizer-btn" data-organizer-show-collection="${escapeHTML(id)}"
      aria-label="${escapeHTML(t(`重新显示「${title}」`,`Show "${title}" again`))}" ${disabled}>${escapeHTML(t('重新显示','Show again'))}</button>
  </div>`).join('');
  return settingsGroup(rows,t('已关闭的收纳窗口','Closed organizer windows'));
}
export function organizerStatus(state){
  if(state.organizerStatus==='saving')return typeof state.organizerPending==='boolean'
    ? state.organizerPending?t('正在开启...','Starting...'):t('正在关闭...','Stopping...')
    : '';
  if(state.organizerStatus==='loading')return t('正在读取设置...','Loading settings...');
  if(state.organizerStatus==='unavailable')return t('桌面宿主未连接，图标收纳设置未保存','Desktop host disconnected. Icon organizer settings were not saved.');
  if(state.organizerStatus==='error')return {
    runtime:t('图标收纳启动失败，请检查安装文件','Could not start the icon organizer. Check the installation files.'),save:t('图标收纳设置保存失败，已恢复此前设置，请重试','Could not save icon organizer settings. Previous settings restored. Please try again.'),
    rollback:t('图标收纳恢复失败，请重新启用组件','Could not restore the icon organizer. Enable the widget again.'),editor:t('收纳标题编辑器启动失败，请重试','Could not open the organizer title editor. Please try again.'),
    open:t('无法打开收纳项目，请检查默认应用和访问权限','Could not open the item. Check the default app and access permissions.'),invalid:t('收纳项目无效，请选择有效的本地文件或文件夹','Invalid item. Select a valid local file or folder.'),
    storage:t('无法读取或写入收纳文件夹，请检查目录权限。','Cannot access the organizer folder. Check its permissions.'),
    move:t('有项目未能移动。请检查源文件和收纳文件夹。','Some items could not be moved. Check the source and organizer folders.'),
    access:t('没有移动权限，或文件正在使用。请检查文件后重试。','Access was denied or the item is in use. Check the file and try again.'),
    conflict:t('目标已有同名项目，未覆盖。请改名后重试。','A name is already in use. Nothing was overwritten. Rename the item and try again.'),
    'cross-volume':t('源文件与收纳文件夹位于不同磁盘，未移动。','The source and organizer folder are on different volumes. The item was not moved.'),
    recycle:t('部分图标未移入回收站，已保留在收纳中','Some icons could not be recycled and remain in the collection.'),
    target:t('收纳项目不存在或无法访问，请检查原文件','The item is missing or inaccessible. Check the original file.'),limit:t('收纳框数量已达上限，请合并收纳框或删除空收纳框后重试','The collection limit has been reached. Merge collections or delete empty collections and try again.'),
  }[state.organizerError]||t('图标收纳配置读取失败，当前使用默认设置；尚未保存','Could not load icon organizer settings. Using defaults; not yet saved.');
  if(state.organizerLoadStatus==='recovered')return t('已从备份恢复图标收纳配置，尚未保存到主配置','Icon organizer settings restored from backup; not yet saved to the main configuration.');
  if(state.organizerMaterialStatus==='transparent-fallback')return t('当前使用兼容材质','Using a compatible material.');
  return '';
}
export function organizerNotice(state,{previousStatus,hasInlineStatus=false}={}){
  if(hasInlineStatus)return null;
  if(['error','unavailable','recovered'].includes(state.organizerStatus))return organizerStatus(state);
  if(state.organizerStatus==='saved'&&previousStatus==='saving')return !state.organizer.enabled&&!state.organizer.running
    ?t('图标收纳已关闭','Icon organizer closed')
    :t('图标收纳设置已应用并保存','Icon organizer settings applied and saved');
  return null;
}
export function organizerPage(state,tab='settings'){
  const description=t('每个收纳框都有自己的文件夹。拖入时移动原件，拖回桌面时取出。','Each box has its own folder. Drag items in to move them there, or drag them back to the desktop.');
  const disabled=state.organizerStatus==='saving',p=state.organizer;
  const hiddenWindows=tab==='settings'?renderHiddenWindows(state):'';
  const body=tab==='settings'?
    `<div data-organizer-hidden-windows ${hiddenWindows?'':'hidden'}>${hiddenWindows}</div>`+
    settingsGroup(`<div class="setting-row organizer-title-row">
      <button type="button" id="organizer-title" class="organizer-collection-name" data-organizer-title
        title="${escapeHTML(t('双击或按 F2 编辑名称','Double-click or press F2 to edit the name'))}"
        ${!canEditTitle(state)?'disabled':''}>${escapeHTML(p.title)}</button>
      <input type="text" class="organizer-title-input" data-organizer-title-input
        aria-label="${escapeHTML(t('收纳名称','Collection name'))}" maxlength="160" hidden>
    </div>`,t('名称','Name'))+
    settingsGroup(
    `<div class="organizer-manual-section" data-organizer-picker-root>
      <div class="organizer-manual-actions">
        <button type="button" class="organizer-btn organizer-btn--primary" data-organizer-open-picker="create" ${disabled||['loading','unavailable'].includes(state.organizerStatus)?'disabled':''}>${escapeHTML(t('新建独立收纳并选入图标','Create standalone & pick icons'))}</button>
        <button type="button" class="organizer-btn" data-organizer-open-picker="move" ${disabled||['loading','unavailable'].includes(state.organizerStatus)?'disabled':''}>${escapeHTML(t(`选择图标加入「${p.title}」`,`Pick icons for "${p.title}"`))}</button>
        <button type="button" class="organizer-btn" data-organizer-storage="open-folder" ${disabled||['loading','unavailable'].includes(state.organizerStatus)?'disabled':''}>${escapeHTML(t('打开收纳文件夹','Open organizer folder'))}</button>
        <button type="button" class="organizer-btn" data-organizer-storage="collect-references" ${legacyCount(p)?'':'hidden'} ${disabled||['loading','unavailable'].includes(state.organizerStatus)?'disabled':''}>${escapeHTML(migrationLabel(legacyCount(p)))}</button>
        <button type="button" class="organizer-btn" data-organizer-detach-tab ${p.canDetach?'':'hidden'} ${disabled||['loading','unavailable'].includes(state.organizerStatus)?'disabled':''}>${escapeHTML(t('拆分为独立窗口','Detach to standalone window'))}</button>
      </div>
      <div class="organizer-picker-panel" data-organizer-picker-panel hidden></div>
      <p class="organizer-section-note">${escapeHTML(t('勾选后会移动原文件。旧版项目仍留在原处，可逐项勾选，或确认后整框移入。','Selected files will move. Legacy items stay at their original paths until you select them or confirm moving the whole box.'))}</p>
    </div>`,t('独立收纳与图标','Standalone boxes & icons'))+
    settingsGroup(`<div class="setting-row"><label for="organizer-material">${t('材质设置','Material')}</label>${settingsSelect('organizer-material',t('材质设置','Material'),p.material,materials(),disabled)}</div>`,t('材质','Material'))+
    glassSettingsSection('organizer')+
    settingsGroup(
    `<div class="setting-row">${settingsRange('organizer-icon-scale',t('图标大小','Icon size'),p.iconScale??70,50,120,'%',disabled,'organizer','iconScale')}</div>`+
    `<div class="setting-row">${settingsRange('organizer-icon-spacing',t('图标间距','Icon spacing'),p.iconSpacing??8,0,24,' px',disabled,'organizer','iconSpacing')}</div>`+
    `<div class="setting-row"><label>${t('图标名称','Icon names')}</label>${toggle(p.showNames??true,t('图标名称','Icon names'),'organizer-show-names',disabled)}</div>`,t('图标','Icons'))+
    settingsGroup(
    `<div class="setting-row"><label>${t('自动移入个人桌面的新项目','Move new personal desktop items')}</label>${toggle(p.collectNew??false,t('自动移入个人桌面的新项目','Move new personal desktop items'),'organizer-collect-new',disabled)}</div>`,t('自动收纳','Automatic collection'))+
    settingsGroup(
    `<div class="organizer-rules-section" data-organizer-rules-root>
      <div class="organizer-preset-bar" data-organizer-preset-bar>${renderPresetBar(disabled||['loading','unavailable'].includes(state.organizerStatus))}</div>
      <div class="organizer-rules-list" data-organizer-rules-list>${renderRulesList(state)}</div>
      <div class="organizer-rule-editor" data-organizer-rule-editor hidden></div>
      <p class="organizer-section-note">${escapeHTML(t('启用自动移入后，按规则顺序匹配新项目。已有项目和公共桌面项目不会因此被移动。','Automatic moves match new items against these rules in order. Existing items and public desktop files stay where they are.'))}</p>
    </div>`,t('自动分类规则','Automatic classification'))+
    settingsReset('organizer-reset',disabled,{currentStyle:true}):
    `<div class="settings-details"><h3>${t('功能说明','About this widget')}</h3>
      <p>${t('默认有「桌面」和「文件」两个标签，图标大小为 70%。右键打开「显示方式」，可以折叠或展开收纳框，选择列表或图标布局。','The Desktop and Files tabs start at 70% icon size. Use Display in the context menu to expand or collapse a box, or switch between list and icon layouts.')}</p>
      <p>${t('拖入文件、文件夹或快捷方式会移动原件。移动快捷方式只移动 .lnk 文件，指向的程序保持原位。双击可打开项目，右键「打开收纳文件夹」可查看实际位置。','Dropping files, folders or shortcuts moves the originals. Moving a .lnk leaves the program it points to in place. Double-click an item to open it, or choose Open organizer folder to see its location.')}</p>
      <p>${t('将项目拖到桌面空白处，或右键图标，在「删除设置」中选「移出收纳」，可将原件送回桌面。对旧版引用，「移出收纳」仅移除条目，保留原文件。「删除图标」在确认后会将可删除的原件送入回收站。移入公共桌面项目会影响这台电脑的其他用户，移出时会送回公共桌面。','Drag an item onto a blank desktop area or choose Remove from organizer to return it. For a legacy reference, Remove from organizer leaves the original in place. Delete icon asks for confirmation and sends eligible originals to the Recycle Bin. Moving a public desktop item affects other users. Returning it restores it to the public desktop.')}</p>
      <p>${t('关闭收纳窗口不会移走其中的文件。旧版收纳升级后仍保留原路径，只有明确选择移入时才会移动。若桌面图标已整体隐藏，送回的项目可在文件资源管理器的桌面目录中找到。','Closing a box keeps its files in place. Legacy entries keep their paths until you choose to move them. If desktop icons are hidden, returned items are still in the desktop folder in File Explorer.')}</p>
      <p>${t('「自动移入个人桌面的新项目」默认关闭。开启后，新的个人桌面项目才会按自动分类规则移入，已有文件保持原位。','Automatic moves are off by default. When enabled, newly arriving personal desktop items follow the classification rules. Existing files stay where they are.')}</p>
      <p>${t('可通过设置页顶部的「独立收纳与图标」或右键菜单「新建收纳 / 拆分为独立窗口 / 移动到收纳盒」直接创建独立桌面窗口并挑选图标，移入后归属将保持固定。','Use Standalone boxes & icons at the top of Settings or right-click to create standalone windows, detach tabs, or move selected items with pinned placement.')}</p>
    </div>`;
  return settingsFrame({title:t('图标收纳','Icon organizer'),description,tab,body,status:organizerStatus(state),error:state.organizerStatus==='error',scope:'organizer'});
}
const titleEdits=new WeakMap();
const canEditTitle=state=>!['loading','saving','unavailable'].includes(state.organizerStatus) && !!state.organizer.selectedCollectionId;

function closeTitleEditor(input,restoreFocus=false) {
  titleEdits.delete(input);
  const label=input.previousElementSibling;
  label.hidden=false;
  input.hidden=true;
  if(restoreFocus)label.focus();
}

export function mountOrganizerTitleEditor(root,{getState,save}) {
  const begin=label=>{
    const state=getState();
    if(!canEditTitle(state)||label.hidden)return;
    const input=label.nextElementSibling;
    const {selectedCollectionId,title}=state.organizer;
    titleEdits.set(input,{selectedCollectionId,title});
    input.value=title;
    input.setCustomValidity('');
    input.hidden=false;
    label.hidden=true;
    input.focus();
    input.select();
  };
  const end=(input,{commit,restoreFocus})=>{
    const edit=titleEdits.get(input);
    if(!edit)return;
    const state=getState(),name=input.value.trim();
    if(commit && [...name].length>80 && restoreFocus) {
      input.setCustomValidity(t('名称不能超过 80 个字符','The name must be 80 characters or fewer'));
      input.reportValidity();
      return;
    }
    closeTitleEditor(input,restoreFocus);
    if(commit && name && [...name].length<=80 && name!==edit.title && canEditTitle(state) &&
      state.organizer.selectedCollectionId===edit.selectedCollectionId && state.organizer.title===edit.title)
      save(edit.selectedCollectionId,name);
  };
  const dblclick=event=>{
    const label=event.target.closest?.('[data-organizer-title]');
    if(label && event.button===0)begin(label);
  };
  const click=event=>{
    const label=event.target.closest?.('[data-organizer-title]');
    if(label && event.detail===0)begin(label);
  };
  const keydown=event=>{
    if(event.isComposing||event.keyCode===229)return;
    if(event.target.matches?.('[data-organizer-title-input]') && ['Enter','Escape'].includes(event.key)) {
      event.preventDefault();
      end(event.target,{commit:event.key==='Enter',restoreFocus:true});
    } else if(event.target.matches?.('[data-organizer-title]') && event.key==='F2') {
      event.preventDefault();
      begin(event.target);
    }
  };
  const focusout=event=>{
    if(titleEdits.has(event.target))end(event.target,{commit:true,restoreFocus:false});
  };
  const input=event=>{
    if(titleEdits.has(event.target))event.target.setCustomValidity('');
  };
  const handlers={dblclick,click,keydown,focusout,input};
  for(const [event,handler] of Object.entries(handlers))root.addEventListener(event,handler);
  return ()=>{for(const [event,handler] of Object.entries(handlers))root.removeEventListener(event,handler);};
}

export function syncOrganizerControls(root,state){
  const disabled=state.organizerStatus==='saving';
  root.querySelectorAll('[data-action="organizer-toggle"]').forEach(button=>{
    const enabled=organizerDisplayedEnabled(state);
    button.classList.toggle('checked',enabled);button.setAttribute('aria-checked',String(enabled));button.disabled=disabled;
    button.setAttribute('aria-busy',String(disabled));
    button.title=disabled?organizerStatus(state):'';
  });
  root.querySelectorAll('[data-organizer-pending]').forEach(label=>{
    label.textContent=disabled?organizerStatus(state):'';label.hidden=!disabled;
  });
  syncSettingsSelect(root,'organizer-material',state.organizer.material,materials(),disabled);
  const title=root.querySelector('[data-organizer-title]');
  if(title) {
    if(title.textContent!==state.organizer.title)title.textContent=state.organizer.title;
    const input=title.nextElementSibling,editing=input&&titleEdits.get(input);
    const editable=canEditTitle(state);
    if(editing && (!editable || editing.selectedCollectionId!==state.organizer.selectedCollectionId ||
      editing.title!==state.organizer.title))closeTitleEditor(input);
    syncSettingsControlBusy(title,!editable);
  }
  syncSettingsRange(root,'organizer-icon-scale',state.organizer.iconScale??70,50,120,'%',disabled);
  syncSettingsRange(root,'organizer-icon-spacing',state.organizer.iconSpacing??8,0,24,' px',disabled);
  root.querySelectorAll('[data-action="organizer-show-names"]').forEach(button=>{
    const enabled=state.organizer.showNames??true;
    button.classList.toggle('checked',enabled);button.setAttribute('aria-checked',String(enabled));button.disabled=disabled;
  });
  root.querySelectorAll('[data-action="organizer-collect-new"]').forEach(button=>{
    const enabled=state.organizer.collectNew??false;
    button.classList.toggle('checked',enabled);button.setAttribute('aria-checked',String(enabled));button.disabled=disabled;
  });
  const reset=root.querySelector('[data-action="organizer-reset"]');if(reset)reset.disabled=disabled;
  const status=root.querySelector('[data-settings-scope="organizer"] .status');
  if(status){status.textContent=organizerStatus(state);status.hidden=!status.textContent;status.setAttribute('role',state.organizerStatus==='error'?'alert':'status');status.classList.toggle('error',state.organizerStatus==='error');}
  const unavailable=['loading','saving','unavailable'].includes(state.organizerStatus);
  root.querySelectorAll('[data-organizer-preset-add],[data-organizer-open-picker],[data-organizer-detach-tab]').forEach(button=>{button.disabled=unavailable;});
  root.querySelectorAll('[data-organizer-storage]').forEach(button=>{
    button.disabled=unavailable;
    if(button.dataset.organizerStorage==='collect-references'){
      const count=legacyCount(state.organizer);
      button.hidden=count===0;button.textContent=migrationLabel(count);
    }
  });
  const detachBtn=root.querySelector('[data-organizer-detach-tab]');
  if(detachBtn)detachBtn.hidden=!state.organizer.canDetach;
  const moveBtn=root.querySelector('[data-organizer-open-picker="move"]');
  if(moveBtn)moveBtn.textContent=t(`选择图标加入「${state.organizer.title}」`,`Pick icons for "${state.organizer.title}"`);
  const rulesList=root.querySelector('[data-organizer-rules-list]');
  if(rulesList)rulesList.innerHTML=renderRulesList(state);
  const hiddenWindows=root.querySelector('[data-organizer-hidden-windows]');
  if(hiddenWindows){
    const markup=renderHiddenWindows(state);
    if(hiddenWindowMarkup.get(hiddenWindows)!==markup){
      hiddenWindows.innerHTML=markup;
      hiddenWindows.hidden=!markup;
      hiddenWindowMarkup.set(hiddenWindows,markup);
    }
  }
}

export function mountOrganizerManager(root,{getState,send}) {
  let ruleDraft=null; // { mode: 'add'|'edit', id?, name, collectionId, presets:Set<string>, extensionsText, error:'' }
  let pickerDraft=null; // { mode: 'move'|'create', title, query, sourceId, selected:Set<string>, error:'' }
  let awaitingRuleSave=false;
  let awaitingPickerSave=false;

  const isBusy=state=>['loading','saving','unavailable'].includes(state.organizerStatus);

  const renderRuleEditor=()=>{
    const host=root.querySelector('[data-organizer-rule-editor]');
    if(!host)return;
    if(!ruleDraft){host.hidden=true;host.innerHTML='';return;}
    const state=getState(),busy=isBusy(state),collections=state.organizer.collections??[];
    const labels=presetLabels();
    const targetOptions=ruleDraft.mode==='add'
      ?[`<option value="__standalone__"${ruleDraft.collectionId==='__standalone__'?' selected':''}>${escapeHTML(t('新建独立收纳窗口（同名）','New standalone organizer window (same name)'))}</option>`,
        `<option value="__tab__"${ruleDraft.collectionId==='__tab__'?' selected':''}>${escapeHTML(t('合并为主收纳盒标签页（同名）','New tab in primary organizer (same name)'))}</option>`,
        ...collections.map(c=>`<option value="${escapeHTML(c.id)}"${ruleDraft.collectionId===c.id?' selected':''}>${escapeHTML(c.title)}</option>`)]
      :collections.map(c=>`<option value="${escapeHTML(c.id)}"${ruleDraft.collectionId===c.id?' selected':''}>${escapeHTML(c.title)}</option>`);
    host.hidden=false;
    host.innerHTML=`
      <div class="organizer-field">
        <label for="organizer-rule-name-input">${escapeHTML(t('规则与标签名称','Rule & tab name'))}</label>
        <input id="organizer-rule-name-input" class="organizer-input" type="text" maxlength="80" data-organizer-rule-name value="${escapeHTML(ruleDraft.name)}" ${busy?'disabled':''}>
      </div>
      <div class="organizer-field">
        <label for="organizer-rule-target-select">${escapeHTML(t('归入目标标签/收纳盒','Target tab / collection'))}</label>
        <select id="organizer-rule-target-select" class="organizer-native-select" data-organizer-rule-target ${busy?'disabled':''}>${targetOptions.join('')}</select>
      </div>
      <div class="organizer-field">
        <span class="organizer-field-label">${escapeHTML(t('匹配预设类别','Preset categories'))}</span>
        <div class="organizer-rule-presets">
          ${ORGANIZER_PRESETS.map(key=>{
            const checked=ruleDraft.presets.has(key);
            return `<label class="organizer-preset-toggle${checked?' is-selected':''}">
              <input type="checkbox" data-organizer-rule-preset="${key}" ${checked?'checked':''} ${busy?'disabled':''}>
              <span>${escapeHTML(labels[key])}</span>
            </label>`;
          }).join('')}
        </div>
      </div>
      <div class="organizer-field">
        <label for="organizer-rule-ext-input">${escapeHTML(t('自定义扩展名（用逗号或空格分隔）','Custom extensions (comma or space separated)'))}</label>
        <input id="organizer-rule-ext-input" class="organizer-input" type="text" data-organizer-rule-extensions placeholder="${escapeHTML(t('例如：.psd, .fig, .blend','e.g. .psd, .fig, .blend'))}" value="${escapeHTML(ruleDraft.extensionsText)}" ${busy?'disabled':''}>
      </div>
      <p class="organizer-form-error" data-organizer-rule-error ${ruleDraft.error?'':'hidden'}>${escapeHTML(ruleDraft.error)}</p>
      <div class="organizer-form-footer">
        <button type="button" class="organizer-btn" data-organizer-rule-cancel ${busy?'disabled':''}>${escapeHTML(t('取消','Cancel'))}</button>
        <button type="button" class="organizer-btn organizer-btn--primary" data-organizer-rule-save ${busy?'disabled':''}>${escapeHTML(t('保存规则','Save rule'))}</button>
      </div>`;
  };

  const filteredPickerItems=(state)=>{
    const items=state.organizer.items??[];
    const q=(pickerDraft?.query||'').trim().toLowerCase();
    const src=pickerDraft?.sourceId||'';
    return items.filter(item=>{
      if(src&&item.collectionId!==src)return false;
      if(q&&!item.name.toLowerCase().includes(q))return false;
      return true;
    });
  };

  const renderPicker=()=>{
    const host=root.querySelector('[data-organizer-picker-panel]');
    if(!host)return;
    if(!pickerDraft){host.hidden=true;host.innerHTML='';return;}
    const state=getState(),busy=isBusy(state),collections=state.organizer.collections??[];
    const byId=new Map(collections.map(c=>[c.id,c.title]));
    const targetId=pickerDraft.mode==='move'?(state.organizer.selectedCollectionId||'default'):'';
    const visible=filteredPickerItems(state);
    const selectable=visible.filter(item=>pickerDraft.mode==='create'||!storedHere(item,targetId));
    const count=pickerDraft.selected.size;
    host.hidden=false;
    host.innerHTML=`
      ${pickerDraft.mode==='create'?`<div class="organizer-field">
        <label for="organizer-picker-title-input">${escapeHTML(t('新收纳组件名称','New organizer name'))}</label>
        <input id="organizer-picker-title-input" class="organizer-input" type="text" maxlength="80" data-organizer-picker-title value="${escapeHTML(pickerDraft.title)}" ${busy?'disabled':''}>
      </div>`:''}
      <div class="organizer-picker-filters">
        <input type="search" class="organizer-input" data-organizer-picker-search placeholder="${escapeHTML(t('搜索桌面与收纳图标','Search icons'))}" value="${escapeHTML(pickerDraft.query)}" ${busy?'disabled':''}>
        <select class="organizer-native-select" data-organizer-picker-filter aria-label="${escapeHTML(t('按来源筛选','Filter by collection'))}" ${busy?'disabled':''}>
          <option value="">${escapeHTML(t('全部来源','All sources'))}</option>
          ${collections.map(c=>`<option value="${escapeHTML(c.id)}"${pickerDraft.sourceId===c.id?' selected':''}>${escapeHTML(c.title)}</option>`).join('')}
        </select>
      </div>
      <div class="organizer-picker-toolbar">
        <span data-organizer-picker-summary>${escapeHTML(t(`已选 ${count} 项`,`${count} selected`))}</span>
        <div class="organizer-picker-toolbar__buttons">
          <button type="button" class="organizer-btn organizer-btn--sm" data-organizer-picker-select-all ${busy||!selectable.length?'disabled':''}>${escapeHTML(t('全选当前','Select shown'))}</button>
          <button type="button" class="organizer-btn organizer-btn--sm" data-organizer-picker-clear ${busy||!count?'disabled':''}>${escapeHTML(t('清空','Clear'))}</button>
        </div>
      </div>
      <div class="organizer-picker-list" data-organizer-picker-list>
        ${visible.length?visible.map(item=>{
          const inTarget=pickerDraft.mode==='move'&&storedHere(item,targetId);
          const checked=pickerDraft.selected.has(item.id);
          const collectionTitle=byId.get(item.collectionId);
          const sourceTitle=item.managed===false
            ?collectionTitle?t(`待收纳 · ${collectionTitle}`,`Legacy · ${collectionTitle}`):t('桌面 · 未收纳','Desktop · uncollected')
            :collectionTitle||'';
          return `<label class="organizer-picker-item${inTarget?' is-disabled':''}">
            <span class="organizer-picker-item__left">
              <input type="checkbox" data-organizer-picker-item="${escapeHTML(item.id)}" ${checked?'checked':''} ${busy||inTarget?'disabled':''}>
              <span class="organizer-picker-item__name" title="${escapeHTML(item.name)}">${escapeHTML(item.name)}</span>
            </span>
            <span class="organizer-picker-item__meta">
              <span class="organizer-badge organizer-badge--muted">${escapeHTML(kindLabel(item.kind))}</span>
              <span class="organizer-badge">${escapeHTML(inTarget?t('已在当前收纳','Already here'):sourceTitle)}</span>
              ${item.pinned?`<span class="organizer-badge organizer-badge--muted">${escapeHTML(t('已固定','Pinned'))}</span>`:''}
            </span>
          </label>`;
        }).join(''):`<div class="organizer-empty-note">${escapeHTML(t('没有匹配的图标','No matching icons'))}</div>`}
      </div>
      <p class="organizer-form-error" data-organizer-picker-error ${pickerDraft.error?'':'hidden'}>${escapeHTML(pickerDraft.error)}</p>
      <div class="organizer-form-footer">
        <button type="button" class="organizer-btn" data-organizer-picker-cancel ${busy?'disabled':''}>${escapeHTML(t('取消','Cancel'))}</button>
        <button type="button" class="organizer-btn organizer-btn--primary" data-organizer-picker-confirm ${busy||(pickerDraft.mode==='move'&&count===0)?'disabled':''}>${escapeHTML(pickerDraft.mode==='create'?t('创建并移入所选图标','Create & move selected'):t(`移入「${state.organizer.title}」`,`Move to "${state.organizer.title}"`))}</button>
      </div>`;
  };

  const sync=()=>{
    if(!root.querySelector('[data-organizer-rules-root]')){
      ruleDraft=null;pickerDraft=null;awaitingRuleSave=false;awaitingPickerSave=false;
      return;
    }
    const state=getState();
    if(state.organizerStatus==='saved'){
      if(awaitingRuleSave){awaitingRuleSave=false;ruleDraft=null;}
      if(awaitingPickerSave){awaitingPickerSave=false;pickerDraft=null;}
    }else if(state.organizerStatus==='error'||state.organizerStatus==='unavailable'){
      awaitingRuleSave=false;
      awaitingPickerSave=false;
    }
    if(pickerDraft){
      const existingIds=new Set((state.organizer.items??[]).map(i=>i.id));
      const targetId=pickerDraft.mode==='move'?(state.organizer.selectedCollectionId||'default'):'';
      for(const id of [...pickerDraft.selected]){
        const item=(state.organizer.items??[]).find(i=>i.id===id);
        if(!existingIds.has(id)||(targetId&&storedHere(item,targetId)))pickerDraft.selected.delete(id);
      }
    }
    renderRuleEditor();
    renderPicker();
  };

  const onClick=event=>{
    const button=event.target.closest?.('button');
    if(!button||button.disabled)return;
    const state=getState();
    if(isBusy(state))return;

    const storageAction=button.dataset.organizerStorage;
    if(storageAction==='open-folder'||storageAction==='collect-references'){
      send(storageAction,{collectionId:state.organizer.selectedCollectionId||'default'});return;
    }
    const hiddenId=button.dataset.organizerShowCollection;
    if(hiddenId){
      if(canShowWindow(state)&&state.organizer.collections?.some(collection=>collection.id===hiddenId&&collection.windowHidden))
        send('show-collection',{collectionId:hiddenId});
      return;
    }

    const preset=button.dataset.organizerPresetAdd;
    if(preset){
      const labels=presetLabels();
      ruleDraft={
        mode:'add',
        name:preset==='custom'?t('自定义分类','Custom category'):(labels[preset]||t('新分类','New category')),
        collectionId:'__standalone__',
        presets:new Set(preset==='custom'?[]:[preset]),
        extensionsText:'',
        error:'',
      };
      renderRuleEditor();
      root.querySelector('[data-organizer-rule-name]')?.focus();
      return;
    }

    const editId=button.dataset.organizerRuleEdit;
    if(editId){
      const rule=(state.organizer.rules??[]).find(r=>r.id===editId);
      if(!rule)return;
      ruleDraft={
        mode:'edit',
        id:rule.id,
        name:rule.name,
        collectionId:rule.collectionId,
        presets:new Set(rule.presets),
        extensionsText:rule.extensions.join(', '),
        error:'',
      };
      renderRuleEditor();
      root.querySelector('[data-organizer-rule-name]')?.focus();
      return;
    }

    if(button.hasAttribute('data-organizer-rule-cancel')){
      ruleDraft=null;renderRuleEditor();return;
    }

    if(button.hasAttribute('data-organizer-rule-save')){
      if(!ruleDraft)return;
      const name=ruleDraft.name.trim();
      if(!name||[...name].length>80){
        ruleDraft.error=t('请输入 1-80 个字符的规则名称','Enter a rule name between 1 and 80 characters.');
        renderRuleEditor();return;
      }
      const {extensions,invalid}=parseExtensionList(ruleDraft.extensionsText);
      if(invalid.length){
        ruleDraft.error=t(`扩展名格式无效：${invalid.join(', ')}（仅支持字母数字及 _ + -）`,`Invalid extensions: ${invalid.join(', ')}`);
        renderRuleEditor();return;
      }
      const presets=[...ruleDraft.presets];
      if(presets.length===0&&extensions.length===0){
        ruleDraft.error=t('请至少选择一个预设类别或填写一个扩展名','Select at least one category or enter an extension.');
        renderRuleEditor();return;
      }
      if(extensions.length>64){
        ruleDraft.error=t('单条规则最多支持 64 个自定义扩展名','A rule supports at most 64 custom extensions.');
        renderRuleEditor();return;
      }
      let ok=false;
      if(ruleDraft.mode==='add'){
        const payload={name,presets,extensions};
        if(ruleDraft.collectionId==='__standalone__'){payload.collectionId='';payload.targetMode='standalone';}
        else if(ruleDraft.collectionId==='__tab__'){payload.collectionId='';payload.targetMode='tab';}
        else payload.collectionId=ruleDraft.collectionId;
        ok=send('add-rule',payload);
      }else{
        ok=send('update-rule',{id:ruleDraft.id,name,collectionId:ruleDraft.collectionId,enabled:((state.organizer.rules??[]).find(r=>r.id===ruleDraft.id)?.enabled)??true,presets,extensions});
      }
      if(ok)awaitingRuleSave=true;
      return;
    }

    if(button.hasAttribute('data-organizer-detach-tab')){
      const collectionId=state.organizer.selectedCollectionId||'default';
      send('detach-tab',{collectionId});
      return;
    }

    const moveDir=button.dataset.organizerRuleMove;
    if(moveDir&&button.dataset.ruleId){
      send('move-rule',{id:button.dataset.ruleId,direction:moveDir});return;
    }

    const toggleId=button.dataset.organizerRuleToggle;
    if(toggleId){
      const enabled=button.dataset.ruleEnabled!=='true';
      send('toggle-rule',{id:toggleId,enabled});return;
    }

    const deleteId=button.dataset.organizerRuleDelete;
    if(deleteId){
      if(ruleDraft?.mode==='edit'&&ruleDraft.id===deleteId){ruleDraft=null;renderRuleEditor();}
      send('delete-rule',{id:deleteId});return;
    }

    const pickerMode=button.dataset.organizerOpenPicker;
    if(pickerMode){
      pickerDraft={
        mode:pickerMode==='create'?'create':'move',
        title:t('新建收纳','New collection'),
        query:'',
        sourceId:'',
        selected:new Set(),
        error:'',
      };
      renderPicker();
      return;
    }

    if(button.hasAttribute('data-organizer-picker-cancel')){
      pickerDraft=null;renderPicker();return;
    }

    if(button.hasAttribute('data-organizer-picker-select-all')){
      if(!pickerDraft)return;
      const targetId=pickerDraft.mode==='move'?(state.organizer.selectedCollectionId||'default'):'';
      for(const item of filteredPickerItems(state)){
        if(pickerDraft.mode==='create'||!storedHere(item,targetId))pickerDraft.selected.add(item.id);
      }
      renderPicker();return;
    }

    if(button.hasAttribute('data-organizer-picker-clear')){
      if(!pickerDraft)return;
      pickerDraft.selected.clear();renderPicker();return;
    }

    if(button.hasAttribute('data-organizer-picker-confirm')){
      if(!pickerDraft)return;
      const itemIds=[...pickerDraft.selected];
      if(pickerDraft.mode==='create'){
        const title=pickerDraft.title.trim();
        if(!title||[...title].length>80){
          pickerDraft.error=t('请输入 1-80 个字符的收纳名称','Enter a collection name between 1 and 80 characters.');
          renderPicker();return;
        }
        if(send('create-collection',{title,itemIds}))awaitingPickerSave=true;
      }else{
        if(!itemIds.length)return;
        const targetCollectionId=state.organizer.selectedCollectionId||'default';
        if(send('move-items',{targetCollectionId,itemIds}))awaitingPickerSave=true;
      }
    }
  };

  const onInput=event=>{
    const target=event.target;
    if(ruleDraft){
      if(target.matches?.('[data-organizer-rule-name]')){ruleDraft.name=target.value;ruleDraft.error='';}
      else if(target.matches?.('[data-organizer-rule-extensions]')){ruleDraft.extensionsText=target.value;ruleDraft.error='';}
    }
    if(pickerDraft){
      if(target.matches?.('[data-organizer-picker-title]')){pickerDraft.title=target.value;pickerDraft.error='';}
      else if(target.matches?.('[data-organizer-picker-search]')){
        const start=target.selectionStart,end=target.selectionEnd;
        pickerDraft.query=target.value;
        renderPicker();
        const fresh=root.querySelector('[data-organizer-picker-search]');
        if(fresh){fresh.focus();if(start!==null&&end!==null)fresh.setSelectionRange(start,end);}
      }
    }
  };

  const onChange=event=>{
    const target=event.target;
    if(ruleDraft){
      if(target.matches?.('[data-organizer-rule-target]')){ruleDraft.collectionId=target.value;}
      else if(target.matches?.('[data-organizer-rule-preset]')){
        const key=target.dataset.organizerRulePreset;
        if(target.checked)ruleDraft.presets.add(key);else ruleDraft.presets.delete(key);
        target.closest('.organizer-preset-toggle')?.classList.toggle('is-selected',target.checked);
        ruleDraft.error='';
      }
    }
    if(pickerDraft){
      if(target.matches?.('[data-organizer-picker-filter]')){pickerDraft.sourceId=target.value;renderPicker();}
      else if(target.matches?.('[data-organizer-picker-item]')){
        const id=target.dataset.organizerPickerItem;
        if(target.checked)pickerDraft.selected.add(id);else pickerDraft.selected.delete(id);
        renderPicker();
      }
    }
  };

  root.addEventListener('click',onClick);
  root.addEventListener('input',onInput);
  root.addEventListener('change',onChange);
  return {
    sync,
    dispose(){
      root.removeEventListener('click',onClick);
      root.removeEventListener('input',onInput);
      root.removeEventListener('change',onChange);
    },
  };
}

import {GEAR_ICON_PATH} from "./icons.js";
import {localizeChinese} from "./localization.js";

const labels={
  "zh-CN":{settings:"设置",minimize:"最小化",maximize:"全屏",restore:"还原",close:"关闭"},
  en:{settings:"Settings",minimize:"Minimize",maximize:"Fullscreen",restore:"Restore",close:"Close"},
};
labels["zh-TW"]=Object.fromEntries(Object.entries(labels["zh-CN"]).map(([key,value])=>[key,localizeChinese(value,"zh-TW")]));

export function mountTitlebar(host,bridge,unavailable=()=>{},callbacks={}) {
  const doc=host.ownerDocument;
  const controls=[["minimize","&#xE921;"],["maximize","&#xE922;"],["close","&#xE8BB;"]];
  host.innerHTML=`<div data-lume-shared-titlebar data-visible="true"><div class="lume-titlebar__drag"></div><div class="lume-titlebar__controls">
    <button type="button" class="lume-titlebar__button lume-titlebar__launcher" data-titlebar-settings><svg class="svg-inline--fa" viewBox="0 0 512 512" aria-hidden="true"><path fill="currentColor" d="${GEAR_ICON_PATH}"/></svg></button>
    ${controls.map(([action,glyph])=>`<button type="button" class="lume-titlebar__button lume-titlebar__window lume-titlebar__${action}" data-window="${action}"><span class="lume-titlebar__window-glyph" aria-hidden="true">${glyph}</span></button>`).join("")}</div></div>`;
  const root=host.firstElementChild;
  const listeners=[];
  const listen=(target,type,fn)=>{target.addEventListener(type,fn);listeners.push(()=>target.removeEventListener(type,fn));};
  let fullscreen=false,hovered=false,immersive=false,language="zh-CN";
  function visible(){
    const show=(!fullscreen&&!immersive)||hovered||!!root.querySelector(":focus-visible");
    root.dataset.visible=String(show);
    for(const button of root.querySelectorAll("button"))button.tabIndex=show?0:-1;
  }
  function sync(){
    for(const button of root.querySelectorAll("button")){
      const action=button.dataset.window||"settings";
      const label=labels[language][action==="maximize"&&fullscreen?"restore":action];
      button.title=label;button.setAttribute("aria-label",label);
    }
    root.querySelector('[data-window="maximize"] span').textContent=fullscreen?"\uE923":"\uE922";
    visible();
  }
  listen(root,"click",event=>{
    const button=event.target.closest("button");
    if(!button||!root.contains(button))return;
    if(button.dataset.window)bridge?.send?.("window",button.dataset.window);
    else if(callbacks.onSettings)callbacks.onSettings("general");
    else unavailable(labels[language].settings);
  });
  listen(root.querySelector(".lume-titlebar__drag"),"pointerdown",event=>{
    if(event.button===0&&!fullscreen){event.preventDefault();bridge?.send?.("window","drag");}
  });
  listen(host,"pointerenter",()=>{hovered=true;visible();});
  listen(host,"pointerleave",()=>{hovered=false;visible();});
  listen(root,"focusin",visible);
  listen(root,"focusout",()=>queueMicrotask(visible));
  listen(doc,"mousemove",event=>{
    if(!fullscreen)return;
    const r=root.getBoundingClientRect();hovered=event.clientX>=r.left&&event.clientX<=r.right&&event.clientY>=r.top&&event.clientY<=r.bottom;visible();
  });
  listen(doc,"keydown",event=>{
    if(event.key==="F6"&&fullscreen&&!root.contains(doc.activeElement)){event.preventDefault();root.querySelector("button").focus();visible();}
  });
  listen(doc.defaultView,"blur",()=>{hovered=false;visible();});
  sync();
  return {
    update(value){fullscreen=!!value;sync();},
    setImmersive(value){immersive=!!value;visible();},
    setLanguage(value){language=Object.hasOwn(labels,value)?value:"zh-CN";sync();},
    dispose(){listeners.splice(0).forEach(remove=>remove());root.remove();},
  };
}

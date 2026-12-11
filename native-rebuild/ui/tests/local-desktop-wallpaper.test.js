import test from "node:test";
import assert from "node:assert/strict";
import {createBridge, validHostMessage, validWallpaperMediaUrl} from "../bridge.js";
import {initialState, reduce} from "../state.js";
import {library} from "../pages.js";

test("offline navigation starts in the local library and offers the import picker", () => {
  const state=initialState();
  assert.equal(state.view,"wallpaperLocal");
  const page=library(state);
  assert.match(page,/data-wallpaper-action="import"/);
  assert.match(page,/data-view="desktopBeauty"/);
  assert.doesNotMatch(page,/data-view="(?:music|wallpaperOfficial)"/);
  for (const view of ["music","wallpaperOfficial"])
    assert.equal(reduce(state,{type:"navigate",view}),state);
});

test("local wallpaper bridge permits import and apply while rejecting remote requests", () => {
  const messages=[];
  const bridge=createBridge({postMessage:message=>messages.push(message)});
  assert.ok(bridge.wallpaper("import"));
  assert.ok(bridge.wallpaper("apply",{id:"custom-123",display:"1"}));
  for (const action of ["refresh","refreshVideos","download","like","stats","endStats"])
    assert.equal(bridge.wallpaper(action),false);
  assert.deepEqual(messages.map(message=>message.action),["import","apply"]);
});

test("the Add card becomes available on the first local snapshot and after dismissal", () => {
  const snapshot={version:1,type:"wallpaper-state",revision:1,status:"idle",error:"",loadStatus:"loaded",
    playerAvailable:true,displays:[],library:[],pauseFullscreen:false};
  const importCard=state=>library(state).match(/<button[^>]+data-wallpaper-action="import"[^>]*>/)[0];
  const request=state=>reduce(state,{type:"request",scope:"wallpaper",key:"import"});
  let state=initialState();
  const host=message=>{
    assert.equal(validHostMessage(message),true);
    state=reduce(state,{type:"host",message});
  };
  assert.match(importCard(state),/ disabled>/);
  host(snapshot);
  assert.doesNotMatch(importCard(state),/ disabled>/);
  state=request(state);
  assert.match(importCard(state),/ disabled>/);
  const {library:_,...partial}=snapshot;
  host({...partial,revision:2});
  assert.doesNotMatch(importCard(state),/ disabled>/);
  state=request(state);
  host({...partial,revision:3,error:"WALLPAPER_IMPORT_PICKER"});
  assert.doesNotMatch(importCard(state),/ disabled>/);
  assert.match(library(state),/无法打开文件选择窗口，请重试/);
});

test("preview media is restricted to the native virtual folder", () => {
  assert.ok(validWallpaperMediaUrl("https://lume-wallpaper.local/custom-123.png"));
  for (const source of ["https://example.org/photo.jpg","https://static.lumedesktop.com/image.jpg",
      "https://example.org@lume-wallpaper.local/file.jpg","file:///C:/photo.jpg","http://127.0.0.1:8080/media.mp4"])
    assert.equal(validWallpaperMediaUrl(source),false);
});

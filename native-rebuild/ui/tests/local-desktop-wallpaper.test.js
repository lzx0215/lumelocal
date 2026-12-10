import test from "node:test";
import assert from "node:assert/strict";
import {createBridge, validWallpaperMediaUrl} from "../bridge.js";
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

test("preview media is restricted to the native virtual folder", () => {
  assert.ok(validWallpaperMediaUrl("https://lume-wallpaper.local/custom-123.png"));
  for (const source of ["https://example.org/photo.jpg","https://static.lumedesktop.com/image.jpg",
      "https://example.org@lume-wallpaper.local/file.jpg","file:///C:/photo.jpg","http://127.0.0.1:8080/media.mp4"])
    assert.equal(validWallpaperMediaUrl(source),false);
});

import {validWallpaperMediaUrl} from "./bridge.js";
import {t} from "./localization.js";

export const wallpaperPageSize = 36;

const MAX_WALLPAPER_ASSET_STATES = 256;
export const WALLPAPER_INITIAL_PRELOAD_COUNT = 8;
const wallpaperAssetStates = new Map();

function wallpaperAssetUrl(value) {
  if (!validWallpaperMediaUrl(value)) return "";
  try {
    return new URL(value).href;
  } catch {
    return "";
  }
}

function wallpaperAssetKey(value) {
  return wallpaperAssetUrl(value);
}

function wallpaperAssetBaseCandidates(value) {
  const href=wallpaperAssetUrl(value);
  return href ? [href] : [];
}

function wallpaperAssetState(key) {
  let state = wallpaperAssetStates.get(key);
  if (state) return state;
  if (wallpaperAssetStates.size >= MAX_WALLPAPER_ASSET_STATES)
    wallpaperAssetStates.delete(wallpaperAssetStates.keys().next().value);
  state = {preferred:"",failed:new Set()};
  wallpaperAssetStates.set(key, state);
  return state;
}

export function wallpaperAssetCandidates(value) {
  const key = wallpaperAssetKey(value);
  if (!key) return [];
  const state = wallpaperAssetStates.get(key);
  // Individual surfaces own their bounded retries; reopening can try again.
  const candidates = wallpaperAssetBaseCandidates(key);
  if (state?.preferred && candidates.includes(state.preferred))
    return [state.preferred, ...candidates.filter(candidate => candidate !== state.preferred)];
  return candidates;
}

export function wallpaperAssetPreferredUrl(value) {
  return wallpaperAssetCandidates(value)[0] || "";
}

export function rememberWallpaperAssetSuccess(source, resolved) {
  const key = wallpaperAssetKey(source);
  const candidate = wallpaperAssetUrl(resolved);
  if (!key || !wallpaperAssetBaseCandidates(key).includes(candidate)) return;
  const state = wallpaperAssetState(key);
  state.preferred = candidate;
  state.failed.delete(candidate);
}

export function rememberWallpaperAssetFailure(source, resolved) {
  const key = wallpaperAssetKey(source);
  const candidate = wallpaperAssetUrl(resolved);
  if (!key || !wallpaperAssetBaseCandidates(key).includes(candidate)) return;
  const state = wallpaperAssetState(key);
  state.failed.add(candidate);
  if (state.preferred === candidate) state.preferred = "";
}

export function wallpaperAssetFallbackUrl(value) {
  return wallpaperAssetCandidates(value)[1] || "";
}

export function wallpaperHeroImageUrl(item) {
  if (!item) return "";
  const explicit=item.heroThumbnail || item.heroThumbnailUrl;
  if (validWallpaperMediaUrl(explicit)) return explicit;
  const thumbnail=validWallpaperMediaUrl(item.thumbnail) ? item.thumbnail : "";
  if (thumbnail) {
    const url=new URL(thumbnail);
    if (url.pathname.includes("/wallpapers/official/thumbnails/")) {
      url.pathname=url.pathname.replace("/wallpapers/official/thumbnails/","/wallpapers/official/hero-thumbnails/");
      return url.href;
    }
    return thumbnail;
  }
  return item.kind==="image" && validWallpaperMediaUrl(item.url) ? item.url : "";
}

export function wallpaperThumbnailUrl(item) {
  if (!item) return "";
  if (validWallpaperMediaUrl(item.thumbnail)) return item.thumbnail;
  return item.kind==="image" && validWallpaperMediaUrl(item.url) ? item.url : "";
}

export function wallpaperCollection(state) {
  const source="local";
  const filter=state.wallpaperBrowse[source];
  const all=state.wallpaper.library;
  const query=filter.query.trim().toLocaleLowerCase();
  const filtered=all.filter(item=>(filter.kind === "all" || item.kind === filter.kind) &&
    item.title.toLocaleLowerCase().includes(query));
  const pages=Math.max(1,Math.ceil(filtered.length/wallpaperPageSize));
  const page=Math.min(filter.page,pages);
  return {source,...filter,page,pages,total:filtered.length,
    items:filtered.slice((page-1)*wallpaperPageSize,page*wallpaperPageSize)};
}

export function selectedWallpaper(state) {
  const selection=state.wallpaperSelection;
  if (selection?.source !== "local") return null;
  const item=state.wallpaper.library.find(entry=>entry.id === selection.id);
  return item ? {...item, source:"local", libraryItem:item} : null;
}

export function selectedWallpaperDisplay(state) {
  return state.wallpaper.displays.find(display=>display.id === state.wallpaperDisplay) || null;
}

export function wallpaperPages(page, total) {
  if (total <= 7) return Array.from({length:total},(_,index)=>index+1);
  const chosen=new Set([1,total,page-1,page,page+1]);
  if (page <= 3) [2,3,4,5].forEach(value=>chosen.add(value));
  if (page >= total-2) [total-4,total-3,total-2,total-1].forEach(value=>chosen.add(value));
  const numbers=[...chosen].filter(value=>value>=1 && value<=total).sort((a,b)=>a-b);
  return numbers.flatMap((value,index)=>index && value-numbers[index-1]>1 ? ["…",value] : [value]);
}

export function wallpaperBytes(value) {
  if (!value) return "";
  if (value >= 1024*1024*1024) return `${(value/(1024*1024*1024)).toFixed(1)} GB`;
  if (value >= 1024*1024) return `${(value/(1024*1024)).toFixed(1)} MB`;
  return `${Math.max(1,Math.round(value/1024))} KB`;
}

export function wallpaperNotice(state) {
  const wallpaper=state.wallpaper;
  if (state.wallpaperStatus === "unavailable") return t("宿主未连接，壁纸操作不可用","Host disconnected. Wallpaper operations are unavailable.");
  if (wallpaper.loadStatus === "failed") return t("壁纸库读取失败，请重试","Could not load the wallpaper library. Please try again.");
  if (wallpaper.error) return wallpaperError(wallpaper.error);
  if (wallpaper.loadStatus === "recovered") return t("壁纸库已从备份恢复","Wallpaper library restored from backup.");
  return "";
}

export function wallpaperError(error) {
  const category=/^(video|image):/.exec(error);
  if (category) return `${category[1]==="video"?t("动态壁纸：","Dynamic wallpapers: "):t("静态壁纸：","Static wallpapers: ")}${wallpaperError(error.slice(category[0].length))}`;
  const messages={
    "WALLPAPER_PLAYER_EXITED":t("壁纸播放器意外退出，请点击“应用”重试",'The wallpaper player exited unexpectedly. Click "Apply" to try again.'),
    "WALLPAPER_RUNTIME_FAILED":t("壁纸服务异常，请重新启动本地桌面","The wallpaper service failed. Restart Local Desktop."),
    "WALLPAPER_BUSY":t("正在处理壁纸，请稍候","Processing wallpaper. Please wait."),
    "WALLPAPER_SAVE_FAILED":t("壁纸设置保存失败，请重试","Could not save wallpaper settings. Please try again."),
    "WALLPAPER_FAVORITES_LOAD":t("本地喜欢记录读取失败，请重试","Could not load local likes. Please try again."),
    "WALLPAPER_FAVORITES_SAVE":t("本地喜欢记录保存失败，请重试","Could not save local likes. Please try again."),
    "WALLPAPER_MEDIA_IN_USE":t("这张壁纸正在使用，请先停止壁纸和预览","This wallpaper is in use. Stop wallpaper playback and its preview first."),
    "WALLPAPER_FILE_BUSY":t("壁纸文件正在使用，请停止播放后重试","The wallpaper file is in use. Stop playback and try again."),
    "WALLPAPER_DISPLAY_MISSING":t("所选显示器已断开，请重新选择显示器","The selected display was disconnected. Select a display again."),
    "WALLPAPER_PLAYER_MISSING":t("应用视频壁纸需要本地播放器 wallpaper-runtime/mpv.exe","Video wallpaper playback requires the local wallpaper-runtime/mpv.exe player."),
    "MPV_EXECUTABLE_NOT_FOUND":t("播放器不可用，请检查安装文件","Player unavailable. Check the installation files."),
    "WALLPAPER_FILE_MISSING":t("文件已丢失，请重新导入","File missing. Import it again."),
    "WALLPAPER_IMPORT_PICKER":t("无法打开文件选择窗口，请重试","Could not open the file picker. Please try again."),
    "WALLPAPER_IMPORT_PATH":t("请选择本机磁盘上的文件。网络路径、目录链接和云占位文件不能导入。","Choose a file on a local drive. Network locations, linked folders and cloud placeholders cannot be imported."),
    "WALLPAPER_LOCAL_ONLY":t("此版本仅使用本地壁纸","This edition uses local wallpapers only."),
    "WALLPAPER_IMPORT_MISSING":t("文件已丢失，请重新选择文件","File missing. Select the file again."),
    "WALLPAPER_NOT_PLAYING":t("所选显示器尚未播放壁纸","No wallpaper is playing on the selected display."),
    "WALLPAPER_IMPORT_FORMAT":t("不支持此壁纸格式","This wallpaper format is not supported."),
    "WALLPAPER_IMPORT_LIMIT":t("一次最多导入 32 个壁纸文件","You can import up to 32 wallpaper files at a time."),
    "WALLPAPER_CANCELLED":t("操作已取消","Operation cancelled."),
    "WALLPAPER_MEDIA_SERVER":t("壁纸预览暂时不可用，请重试","Wallpaper preview is temporarily unavailable. Please try again."),
    "WALLPAPER_MEDIA_CAPABILITY":t("壁纸媒体暂时不可用，请重新应用","Wallpaper media is temporarily unavailable. Apply it again."),
    "WALLPAPER_SYSTEM_EFFECTS_DISABLED":t("此验证环境未启用桌面壁纸","Desktop wallpapers are disabled in this validation environment."),
    "player-unavailable":t("播放器不可用，请检查安装文件","Player unavailable. Check the installation files."),
    "missing-player":t("播放器不可用，请检查安装文件","Player unavailable. Check the installation files."),
    "player-start":t("壁纸启动失败，请重试","Could not start the wallpaper. Please try again."),
    "missing":t("文件已丢失，请重新导入","File missing. Please import it again."),
    "missing-file":t("文件已丢失，请重新导入","File missing. Please import it again."),
    "download":t("下载失败，请重试","Download failed. Please try again."),
    "network":t("网络连接失败，请重试","Network connection failed. Please try again."),
    "save":t("壁纸设置保存失败，请重试","Could not save wallpaper settings. Please try again."),
    "load":t("壁纸库读取失败，请重试","Could not load the wallpaper library. Please try again."),
    "busy":t("正在处理壁纸，请稍候","Processing wallpaper. Please wait."),
    "unsupported":t("不支持此壁纸格式","This wallpaper format is not supported."),
    "import":t("导入失败，请检查文件后重试","Import failed. Check the file and try again."),
    "cancelled":t("下载已取消","Download cancelled."),
  };
  const code=error?.split(":",1)[0];
  if (messages[code]) return messages[code];
  if (/^WALLPAPER_(PROTECTION_|PROTECTED_FILE_)/.test(error)) return t("壁纸文件读取失败，请重新下载","Could not read the wallpaper file. Download it again.");
  if (/^WALLPAPER_IMPORT_/.test(error)) return t("导入失败，请检查文件后重试","Import failed. Check the file and try again.");
  if (/^WALLPAPER_LIBRARY_/.test(error)) return t("壁纸库操作失败，请重试","Wallpaper library operation failed. Please try again.");
  if (/^WALLPAPER_(CATALOG_|DOWNLOAD_|CONTENT_)/.test(error)) return t("官方壁纸读取失败，请刷新后重试","Could not load official wallpapers. Refresh and try again.");
  if (/^MPV_/.test(error)) return t("壁纸播放失败，请重新应用壁纸","Wallpaper playback failed. Apply the wallpaper again.");
  return messages[error] || (error ? t(`壁纸操作失败：${error}`,`Wallpaper operation failed: ${error}`) : "");
}

// Playback intent belongs to the page. This controller owns only the current
// media source and decoder, which are released whenever the surface is hidden.
export function createWallpaperPreviewController({getVideo,getImage=()=>null,onChange=()=>{},onError=()=>{},timeoutMs=12000}) {
  let active=null,generation=0;
  const visible=surface=>surface.nativeVisible && surface.documentVisible && surface.view === "wallpaperDetail";
  function stop() {
    generation++;
    if (!active) return;
    const {element,kind,previousSrc,previousAssetSource,cancel}=active;
    active=null;
    cancel?.();
    if (kind==="video") {
      if(element.dataset)delete element.dataset.ready;
      element.pause();
      element.removeAttribute("src");
      element.load();
    } else {
      element.removeAttribute("src");
      if (previousSrc) element.setAttribute("src",previousSrc);
      if (element.dataset) {
        if (previousAssetSource) element.dataset.wallpaperAssetSource=previousAssetSource;
        else delete element.dataset.wallpaperAssetSource;
      }
    }
    onChange(false);
  }
  async function decodeImage(image) {
    if (typeof image.decode==="function") {
      await image.decode();
      return;
    }
    if (image.complete) return;
    await new Promise((resolve,reject)=>{
      const loaded=()=>{cleanup();resolve();};
      const failed=()=>{cleanup();reject(Error("image decode failed"));};
      const cleanup=()=>{
        image.removeEventListener?.("load",loaded);
        image.removeEventListener?.("error",failed);
      };
      image.addEventListener?.("load",loaded,{once:true});
      image.addEventListener?.("error",failed,{once:true});
    });
  }
  return {
    get playing() { return active?.playing===true; },
    async play(item,surface,{reportError=true}={}) {
      if (!visible(surface) || !["video","image"].includes(item?.kind) || item.missing ||
        !validWallpaperMediaUrl(item.url)) return false;
      stop();
      const kind=item.kind,element=kind==="video" ? getVideo() : getImage();
      if (!element) return false;
      const token=++generation;
      active={element,kind,id:item.id,previousSrc:element.getAttribute?.("src") || "",
        previousAssetSource:element.dataset?.wallpaperAssetSource || ""};
      if (kind==="image" && element.dataset) {
        if (item.assetSource) element.dataset.wallpaperAssetSource=item.assetSource;
        else delete element.dataset.wallpaperAssetSource;
      }
      element.src=item.url;
      if (kind==="video") {
        element.muted=true;
        element.loop=true;
      }
      let timer;
      try {
        const stopped=new Promise((_,reject)=>{
          active.cancel=()=>reject(Error("preview stopped"));
          // must not turn that pending playback into a permanent preview error.
          // Navigation still cancels immediately, and media errors reject play().
          if(kind!=="video")timer=setTimeout(()=>reject(Error("preview timeout")),timeoutMs);
        });
        await Promise.race([kind==="video"?element.play():decodeImage(element),stopped]);
        if(token!==generation || active?.element!==element)return false;
        active.playing=true;
        if(kind==="video"&&element.dataset)element.dataset.ready="true";
        onChange(true);
        return true;
      } catch {
        if (token===generation) {
          stop();
          if (reportError) onError(t("预览播放失败，请检查网络或媒体文件","Preview playback failed. Check the network or media file."));
        }
        return false;
      } finally {
        clearTimeout(timer);
        if(token===generation&&active)active.cancel=null;
      }
    },
    update(surface) {
      if (active && (!visible(surface) || active.id !== surface.id)) stop();
    },
    stop,
    dispose:stop,
  };
}

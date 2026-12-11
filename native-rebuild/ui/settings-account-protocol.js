const exact = (value, keys) => value !== null && typeof value === "object" &&
  !Array.isArray(value) && keys.length === Object.keys(value).length &&
  keys.every((key) => Object.hasOwn(value, key));
const integer = (value) => Number.isSafeInteger(value) && value >= 0;
const text = (value, max) => typeof value === "string" && value.length <= max &&
  !/[\u0000-\u001f\u007f-\u009f]/u.test(value) &&
  ![...value].some((character) => /^[\ud800-\udfff]$/u.test(character));
const errorCode = (value) => typeof value === "string" && /^[a-z0-9-]{0,64}$/.test(value);
export const applicationFontScale = Object.freeze({min:90,max:130,initial:100});
const validFontScale = (value) => Number.isInteger(value) &&
  value >= applicationFontScale.min && value <= applicationFontScale.max;
export const applicationThemes = Object.freeze(["light-blue", "dark-violet"]);

export function validApplicationSettingsCommand(action, fields) {
  if (action==="removeGame") return exact(fields,["value"]) && integer(fields.value) && fields.value<16;
  if (["interfaceScale","previewInterfaceScale"].includes(action))
    return exact(fields,["value"]) && Number.isInteger(fields.value) && fields.value>=50 && fields.value<=75;
  if (action === "fontScale")
    return exact(fields,["value"]) && validFontScale(fields.value);
  if (action === "language")
    return exact(fields, ["value"]) && ["zh-CN", "zh-TW", "en"].includes(fields.value);
  if (action === "uiTheme")
    return exact(fields, ["value"]) && applicationThemes.includes(fields.value);
  if (["balancedMode", "autostart"].includes(action))
    return exact(fields, ["value"]) && typeof fields.value === "boolean";
  return ["snapshot",
    "chooseWallpaperDirectory", "chooseDataDirectory", "chooseGame"].includes(action) && exact(fields, []);
}

export function validApplicationSettingsState(message) {
  const base = ["version", "type", "revision", "language", "balancedMode", "autostart", "busy",
    "error"];
  const hasTheme = Object.hasOwn(message || {}, "uiTheme");
  const hasFontScale = Object.hasOwn(message || {}, "fontScale");
  if (hasTheme) base.push("uiTheme");
  if (hasFontScale) base.push("fontScale");
  if (Object.hasOwn(message||{},"gamePrograms")) {
    if (!Array.isArray(message.gamePrograms)||message.gamePrograms.length>16||!message.gamePrograms.every(p=>text(p,2048)&&p.length>0))return false;
    base.push("gamePrograms");
  }
  const settingsKeys=Object.hasOwn(message||{},"update")?[...base,"update",...(Object.hasOwn(message,"updateReminders")?["updateReminders"]:[])]:base;
  const withPaths = [...settingsKeys, "dataDirectory", "wallpaperDirectory"];
  // Older states carry no paths; accept both shapes so a host upgrade cannot
  // lock the page out, but validate the paths whenever they are present.
  const withScale=Object.hasOwn(message||{},'interfaceScale');
  const keys=withScale?[...settingsKeys,'interfaceScale']:settingsKeys;
  const pathKeys=withScale?[...withPaths,'interfaceScale']:withPaths;
  const shapes=[settingsKeys,withPaths,keys,pathKeys];
  if (!shapes.some(shape=>exact(message,shape))) return false;
  if (withScale && (!Number.isInteger(message.interfaceScale)||message.interfaceScale<50||message.interfaceScale>75))return false;
  if (hasFontScale && !validFontScale(message.fontScale)) return false;
  if (Object.hasOwn(message||{},"dataDirectory") &&
    !(text(message.dataDirectory, 260) && text(message.wallpaperDirectory, 260))) return false;
  if (hasTheme && !applicationThemes.includes(message.uiTheme)) return false;
  if (message.version !== 1 || message.type !== "app-settings-state" || !integer(message.revision) ||
    !["zh-CN", "zh-TW", "en"].includes(message.language) ||
    !["balancedMode", "autostart", "busy"].every((key) => typeof message[key] === "boolean") ||
    (Object.hasOwn(message||{},"updateReminders")&&typeof message.updateReminders!=="boolean") ||
    !errorCode(message.error)) return false;
  return true;
}

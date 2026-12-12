# 本地桌面 · 个人版

基于 Lume Desktop 1.1.6 客户端（Git 标签提交 `340e278772f96a6a6b502e4dd4130a6372cccb75`）。这个 Windows x64 个人版使用本机素材和数据；天气由使用者录入。源码和修改按随附 AGPL-3.0 许可提供，第三方组件见 `THIRD-PARTY.md`。

## 使用

双击 `LocalDesktop.exe`，同目录的 DLL、`ui`、`taskbar-runtime`、`wallpaper-runtime` 需一起保留。程序使用本机已安装的 Microsoft Edge WebView2 Runtime，无需登录。退出程序可在系统托盘的「本地桌面」菜单中选择「退出本地桌面」。

| 功能 | 操作 |
| --- | --- |
| 本地壁纸 | 从「本地壁纸」点加号，或把本机图片或视频拖入图库。选中素材、选显示器后应用。导入会复制素材到壁纸库；使用普通本机磁盘文件。 |
| 桌面美化 | 打开「桌面美化」，选择需要的桌面组件及外观。 |
| 日历 | 在「桌面美化 → 桌面组件」打开「日历」开关。点击卡片可调整日历样式。 |
| 天气 | 在同一列表点击「天气」卡片，填写地点、天气状况、气温和相对湿度，然后点「保存本地天气」。打开卡片开关即可在桌面显示。留空观测时间会使用保存时的本机时间。 |
| 本地天气文件 | 在天气设置里选择 JSON 文件导入。有效的新记录会替换旧记录。界面会显示观测时间，直到你录入下一条。填写可选的逐时或多日数据即可显示相应预报。 |

天气文件示例（UTF-8，最多 4 KiB；使用你实际观察的数值和 UTC 时间）：

```json
{
  "city": "上海",
  "condition": "多云",
  "temperature": 12.5,
  "humidity": 68,
  "observedAt": "2026-12-09T00:00:00Z"
}
```

默认设置和天气记录位于 `%LOCALAPPDATA%\LocalDesktopPersonal\`，天气文件名为 `weather-local-observation.json`。壁纸库优先位于可写的程序目录 `Wallpapers\`。程序目录只读时使用个人数据目录内的壁纸库。

### 图标收纳

每个收纳框有自己的文件夹。右键收纳框，点「打开收纳文件夹」，就能在资源管理器里看到里面的原件。

- **拖进框里**会移动文件或整个文件夹。拖入快捷方式只移动 `.lnk`，指向的程序保持原位。
- **拖到桌面空白处**会将原件送回桌面。也可以右键图标，选「删除设置 → 移出收纳」。原来在公共桌面的项目会送回公共桌面。目标位置已有同名项目时会保留两份。Windows 桌面图标处于隐藏状态时，可在资源管理器的「桌面」中查看归还的文件。
- **升级后**，旧项目仍保留在原位置。要把原件移入已有收纳框，在该框的设置中点「移入本框旧项目」并确认。也可以右键单个旧项目，选「将所选原件移入此框」。移动公共桌面项目会影响这台电脑上的其他用户。
- **备份时**，保留 `%LOCALAPPDATA%\LocalDesktopPersonal\OrganizerFiles\` 整个目录和同级的 `organizer-preferences.json`。前者包含原件及归还位置记录，后者保存框名和排列。当前支持同一磁盘卷内移动，跨卷会保留源文件并提示。

## 联网边界

个人版的源码和构建目标均已移除官方壁纸下载、账号、在线音乐、在线更新和天气定位与远端请求。旧版壁纸清单的读取只处理既有磁盘数据。天气、日历及相关桌面组件共用本地观测。灵动岛剪贴板监听和诊断包导出已关闭。设置页面中的 `https://lume.local` 和壁纸预览地址由内嵌 WebView2 映射到本机目录。WebView2 和 Windows 由系统独立维护；从 Dock 主动打开的其他应用沿用各自的联网设置。

## 从源码重建

Windows x64 需要 Visual Studio 2022 C++ Build Tools、CMake、Ninja 和带 C++/WinRT 头文件的 Windows SDK。首次构建时需要微软的 WebView2 SDK，并从固定发布版本下载本地视频播放器。这些是构建机的依赖。下载缓存位于 `build-artifacts\dependencies`。

在源码根目录运行：

```powershell
.\build-personal.ps1 -VsRoot 'D:\vs-buildtools' -Destination 'D:\ai\LumeLocal\dist\LocalDesktop-rebuilt'
```

使用标准安装位置的 Build Tools 可以省略 `-VsRoot`。打包脚本只写入新输出目录，以保护已有壁纸库。最终入口是输出目录的 `LocalDesktop.exe`。本地视频播放随包提供 mpv Windows x64，来源和归档校验值见 `wallpaper-runtime\SOURCE.txt`。

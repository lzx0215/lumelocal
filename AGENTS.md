# LumeLocal Workspace Guidelines

## Build & Deploy to `dist\LocalDesktop` (Mandatory After Any Code/UI Change)

Whenever implementing a new feature, UI update, or bug fix in this repository, **always complete the full build, deploy, and restart cycle** without waiting to be asked:

1. **Build in VS x64 environment** (load `vcvars64.bat` via `vswhere.exe` from `native-rebuild\`):
   ```powershell
   cmake --build --preset windows-release --target LumeShell LumeIconHost --parallel 6
   ```
   (Build any additional modified runtime targets such as `LumeGlass`, `LumeMinimizeHost64`, etc. as needed.)
2. **Run relevant C++ & UI unit tests** (`ctest` / `node --test`).
3. **Stop running app processes** before replacing binaries:
   - Stop `LocalDesktop` and `LumeIconHost` (e.g., `Stop-Process -Name LocalDesktop, LumeIconHost -Force -ErrorAction SilentlyContinue`) and wait until they exit.
4. **Sync updated artifacts from `build-artifacts\native-rebuild\release\` to `dist\LocalDesktop\`**:
   - **NEVER delete or overwrite `dist\LocalDesktop\Wallpapers\` or `dist\LocalDesktop\wallpaper-runtime\`** (the user's local wallpaper library and runtime live there).
   - Copy updated binaries (`LocalDesktop.exe`, `LumeIconHost.exe`, and any modified DLLs/EXEs such as `LumeGlass.dll`, `LumeMinimizeHook64.dll`, `LumeMinimizeHost64.exe`).
   - Replace `dist\LocalDesktop\ui\` with `build-artifacts\native-rebuild\release\ui\` (and `taskbar-runtime\` if modified).
5. **Relaunch `dist\LocalDesktop\LocalDesktop.exe`** (`Start-Process -FilePath D:\aiproject\lumelocal\dist\LocalDesktop\LocalDesktop.exe -WorkingDirectory D:\aiproject\lumelocal\dist\LocalDesktop`) and confirm the new process is running and `Wallpapers\` remains intact.

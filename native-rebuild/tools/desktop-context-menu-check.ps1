# Optional interactive Windows smoke test. Use Windows PowerShell with its built-in UI Automation.
# Read-only by default. To run, choose a physical screen pixel expected to be blank after Show Desktop:
# powershell.exe -NoProfile -STA -File .\native-rebuild\tools\desktop-context-menu-check.ps1 -Run -X 1850 -Y 480
# Do not use the mouse or keyboard during the test. Exit 0 = pass, 1 = menu not observed, 2 = inconclusive.
param([switch]$Run, [int]$X, [int]$Y, [ValidateRange(0,3000)][int]$DelayMs = 600)
$ErrorActionPreference = 'Stop'
if ($Run -and (!($PSBoundParameters.ContainsKey('X')) -or !($PSBoundParameters.ContainsKey('Y')))) {
    Write-Warning 'Specify the physical coordinates of a blank point using -X and -Y.'; exit 2
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, WindowsBase, System.Windows.Forms, System.Drawing
Add-Type -ReferencedAssemblies System.Windows.Forms,System.Drawing -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class DesktopMenuProbe {
    public struct Point { public int X,Y; public Point(int x,int y){X=x;Y=y;} }
    public struct Rect { public int L,T,R,B; }
    delegate bool EnumProc(IntPtr h,IntPtr arg);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f,IntPtr a);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h,EnumProc f,IntPtr a);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c,string t);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr h,IntPtr a,string c,string t);
    public static IntPtr ChildByClass(IntPtr parent,string cls){return FindWindowEx(parent,IntPtr.Zero,cls,null);}
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h,StringBuilder s,int n);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h,out Rect r);
    [DllImport("user32.dll")] public static extern IntPtr GetAncestor(IntPtr h,uint mode);
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(Point p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out Point p);
    [DllImport("user32.dll")] static extern void mouse_event(uint f,uint x,uint y,uint d,UIntPtr info);
    [DllImport("user32.dll")] static extern void keybd_event(byte k,byte s,uint f,UIntPtr info);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int height,uint flags);
    public static IntPtr OpenMarker(int x,int y){
        var ready=new System.Threading.Tasks.TaskCompletionSource<IntPtr>();
        {
            var t=new System.Threading.Thread(()=>{
                try{
                    SetThreadDpiAwarenessContext(new IntPtr(-4));
                    using(var marker=new System.Windows.Forms.Form()){
                        marker.StartPosition=System.Windows.Forms.FormStartPosition.Manual;
                        marker.Text="Lume desktop menu check";
                        marker.SetBounds(x-90,y-90,270,170);
                        marker.Shown+=(a,b)=>{
                            IntPtr hwnd=marker.Handle;
                            SetWindowPos(hwnd,new IntPtr(-1),x-90,y-90,270,170,0x10);
                            ready.TrySetResult(hwnd);
                        };
                        System.Windows.Forms.Application.Run(marker);
                    }
                }catch(Exception e){ready.TrySetException(e);}
            });
            t.IsBackground=true;t.SetApartmentState(System.Threading.ApartmentState.STA);t.Start();
            if(!ready.Task.Wait(5000))throw new InvalidOperationException("Test window unavailable.");
        }
        return ready.Task.Result;
    }
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
    public static bool CursorAt(Point expected){Point p;return GetCursorPos(out p)&&p.X==expected.X&&p.Y==expected.Y;}
    public static uint Pid(IntPtr h){uint p;GetWindowThreadProcessId(h,out p);return p;}
    public static string Class(IntPtr h){var b=new StringBuilder(128);GetClassName(h,b,128);return b.ToString();}
    public static Rect Bounds(IntPtr h){Rect r;GetWindowRect(h,out r);return r;}
    public static void Escape(){keybd_event(27,0,0,UIntPtr.Zero);keybd_event(27,0,2,UIntPtr.Zero);}
    public static void Click(bool right){mouse_event(right?8u:2u,0,0,0,UIntPtr.Zero);System.Threading.Thread.Sleep(22);mouse_event(right?16u:4u,0,0,0,UIntPtr.Zero);}
    // Look across Explorer threads and nested XAML islands, including hit-tested windows skipped by EnumWindows.
    public static long[] NearbyMenus(uint shell,int x,int y){
        var result=new HashSet<long>();
        Action<IntPtr> add=h=>{
            if(Pid(h)!=shell||!IsWindowVisible(h))return;
            string c=Class(h);
            if(c!="#32768" && c!="Microsoft.UI.Content.PopupWindowSiteBridge" && c!="Xaml_WindowedPopupClass")return;
            Rect r=Bounds(h);
            if(r.R-r.L>=40 && r.B-r.T>=28 && x>=r.L-32 && x<=r.R+32 && y>=r.T-32 && y<=r.B+32)result.Add(h.ToInt64());
        };
        EnumWindows((h,a)=>{if(Pid(h)==shell && IsWindowVisible(h)){add(h);EnumChildWindows(h,(k,b)=>{add(k);return true;},IntPtr.Zero);}return true;},IntPtr.Zero);
        foreach(int dx in new[]{-10,0,10})foreach(int dy in new[]{-10,0,10}){
            IntPtr h=WindowFromPoint(new Point(x+dx,y+dy));while(h!=IntPtr.Zero){add(h);h=GetAncestor(h,1);}
        }
        var handles=new long[result.Count];result.CopyTo(handles);return handles;
    }
}
"@
$zero = [IntPtr]::Zero
$oldDpi = [DesktopMenuProbe]::SetThreadDpiAwarenessContext([IntPtr](-4))
$tray = [DesktopMenuProbe]::FindWindow('Shell_TrayWnd',$null)
$shellPid = [DesktopMenuProbe]::Pid([DesktopMenuProbe]::GetShellWindow())
function Get-ShowDesktopPoint {
    if (!$shellPid -or [DesktopMenuProbe]::Pid($tray) -ne $shellPid) { throw 'Explorer taskbar unavailable.' }
    $task = [System.Windows.Automation.AutomationElement]::FromHandle($tray)
    foreach ($class in 'SystemTray.ShowDesktopButton','TrayShowDesktopButtonWClass') {
        $condition = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ClassNameProperty,$class)
        $button = $task.FindFirst('Descendants',$condition)
        if (!$button) {continue}
        $e = $button.Current; $b = $e.BoundingRectangle
        if ($e.ProcessId -ne $shellPid -or !$e.IsEnabled -or $e.IsOffscreen -or $b.IsEmpty -or $b.Width -lt 1 -or $b.Height -lt 1) {continue}
        $pt = [DesktopMenuProbe+Point]::new([int]($b.Left+$b.Width/2),[int]($b.Top+$b.Height/2))
        if ([DesktopMenuProbe]::GetAncestor([DesktopMenuProbe]::WindowFromPoint($pt),2) -eq $tray) {return $pt}
    }
    throw 'Corner is not an enabled Show Desktop button. No click was sent.'
}
function Test-DesktopBlank {
    $pt = [DesktopMenuProbe+Point]::new($X,$Y)
    $hit = [DesktopMenuProbe]::WindowFromPoint($pt)
    $root = [DesktopMenuProbe]::GetAncestor($hit,2)
    if ([DesktopMenuProbe]::Pid($hit) -ne $shellPid -or [DesktopMenuProbe]::Class($root) -notin 'Progman','WorkerW') {return $false}
    $view = [DesktopMenuProbe]::ChildByClass($root,'SHELLDLL_DefView')
    $list = [DesktopMenuProbe]::ChildByClass($view,'SysListView32')
    if ($view -eq $zero -or $list -eq $zero) {return $false}
    if (![DesktopMenuProbe]::IsWindowVisible($list)) {return $hit -eq $view}
    if ($hit -ne $list) {return $false}
    $at = [System.Windows.Automation.AutomationElement]::FromPoint([Windows.Point]::new($X,$Y)).Current
    return ($at.ProcessId -eq $shellPid -and $at.NativeWindowHandle -eq $list.ToInt64() -and
        $at.ControlType -eq [System.Windows.Automation.ControlType]::List)
}
function Invoke-TaskbarCorner {
    $p = Get-ShowDesktopPoint
    if (![DesktopMenuProbe]::SetCursorPos($p.X,$p.Y)) {throw 'Could not position the cursor.'}
    $again = Get-ShowDesktopPoint
    if ($p.X -ne $again.X -or $p.Y -ne $again.Y -or ![DesktopMenuProbe]::CursorAt($p)) {throw 'Taskbar moved.'}
    [DesktopMenuProbe]::Click($false)
}
function Wait-InputState([scriptblock]$Condition,[int]$Timeout) {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    do {
        [System.Windows.Forms.Application]::DoEvents()
        if (& $Condition) {return $true}
        Start-Sleep -Milliseconds 35
    } while ($timer.ElapsedMilliseconds -lt $Timeout)
    return $false
}
$oldCursor=[DesktopMenuProbe+Point]::new(0,0)
$haveCursor=[DesktopMenuProbe]::GetCursorPos([ref]$oldCursor)
$oldWindow=[DesktopMenuProbe]::GetForegroundWindow()
$marker=$zero; $toggled=$false; $clicked=$false; $status=2
try {
    $corner = Get-ShowDesktopPoint
    Write-Output "Verified Explorer Show Desktop button at ($($corner.X), $($corner.Y))."
    if (!$Run) {Write-Output 'Inspection only. No input sent.'; $status=0}
    else {
        if (!$haveCursor) {throw 'No interactive cursor.'}
        $point=[DesktopMenuProbe+Point]::new($X,$Y)
        $marker=[DesktopMenuProbe]::OpenMarker($X,$Y)
        if (!(Wait-InputState { [DesktopMenuProbe]::GetAncestor([DesktopMenuProbe]::WindowFromPoint($point),2) -eq $marker } 1500) -or
            ![DesktopMenuProbe]::SetCursorPos($X,$Y)) {throw 'Test window does not cover target.'}
        if (![DesktopMenuProbe]::CursorAt($point) -or
            [DesktopMenuProbe]::GetAncestor([DesktopMenuProbe]::WindowFromPoint($point),2) -ne $marker) {throw 'Test window moved or was covered.'}
        [DesktopMenuProbe]::Click($false)
        if (![DesktopMenuProbe]::SetWindowPos($marker,[IntPtr](-2),0,0,0,0,0x13) -or
            !(Wait-InputState { [DesktopMenuProbe]::GetForegroundWindow() -eq $marker } 1200)) {throw 'Test window did not become the foreground application.'}
        Invoke-TaskbarCorner; $toggled=$true
        if (![DesktopMenuProbe]::SetCursorPos($X,$Y)) {throw 'Could not position cursor on desktop.'}
        if (!(Wait-InputState { [DesktopMenuProbe]::IsIconic($marker) -and (Test-DesktopBlank) } 3000)) {
            $hit = [DesktopMenuProbe]::WindowFromPoint([DesktopMenuProbe+Point]::new($X,$Y))
            throw "Desktop transition or blank target unconfirmed (minimized=$([DesktopMenuProbe]::IsIconic($marker)), hit=$([DesktopMenuProbe]::Class($hit))). No right-click sent."
        }
        Start-Sleep -Milliseconds $DelayMs
        $before=@([DesktopMenuProbe]::NearbyMenus($shellPid,$X,$Y))
        if (!(Test-DesktopBlank) -or ![DesktopMenuProbe]::CursorAt($point)) {throw 'Blank desktop target changed. No right-click sent.'}
        [DesktopMenuProbe]::Click($true); $clicked=$true
        $watch=[Diagnostics.Stopwatch]::StartNew(); $first=$null
        do {
            $fresh=@([DesktopMenuProbe]::NearbyMenus($shellPid,$X,$Y) | Where-Object {$_ -notin $before})
            if ($fresh.Count) {
                if ($null -eq $first) {$first=$watch.ElapsedMilliseconds}
                if ($watch.ElapsedMilliseconds-$first -ge 350) {break}
            } else {$first=$null}
            Start-Sleep -Milliseconds 35
        } while ($watch.ElapsedMilliseconds -lt 2500)
        if ($null -ne $first -and $watch.ElapsedMilliseconds-$first -ge 350 -and $fresh.Count) {
            Write-Output 'PASS: one right-click opened an Explorer menu that remained visible for at least 350 ms.'; $status=0
        } else {Write-Output 'FAIL: no stable Explorer menu observed after the only right-click.'; $status=1}
    }
} catch {Write-Warning $_.Exception.Message}
finally {
    try {
        if ($clicked -and [DesktopMenuProbe]::Pid([DesktopMenuProbe]::GetForegroundWindow()) -eq $shellPid) {
            [DesktopMenuProbe]::Escape(); Start-Sleep -Milliseconds 150
        }
        if ($toggled -and [DesktopMenuProbe]::IsIconic($marker) -and
            [DesktopMenuProbe]::Pid([DesktopMenuProbe]::GetForegroundWindow()) -eq $shellPid) {
            Invoke-TaskbarCorner; Start-Sleep -Milliseconds 250
        }
    } catch {Write-Warning "Could not restore Show Desktop automatically: $_"}
    if ($marker -ne $zero) {[void][DesktopMenuProbe]::PostMessage($marker,0x10,$zero,$zero)}
    if ($Run -and $haveCursor) {[void][DesktopMenuProbe]::SetCursorPos($oldCursor.X,$oldCursor.Y)}
    if ($Run -and $oldWindow -ne $zero -and ![DesktopMenuProbe]::IsIconic($oldWindow)) {[void][DesktopMenuProbe]::SetForegroundWindow($oldWindow)}
    if ($oldDpi -ne $zero) {[void][DesktopMenuProbe]::SetThreadDpiAwarenessContext($oldDpi)}
}
exit $status

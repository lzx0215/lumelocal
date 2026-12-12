"""Check how quickly desktop widgets return after Show Desktop (Windows, primary screen).

Inspection only by default. For an interactive trial, leave the mouse and keyboard idle.
    python native-rebuild/tools/show-desktop-latency.py --run --output-dir build-artifacts/widget-timing
Use --mode window, maximized, or fullscreen. Windowed trials click Explorer's Show
Desktop button. Fullscreen trials use Win+D. Requires Tk, Pillow, NumPy and
uiautomation. The report contains timings and region errors. No screenshots are saved.

A trial compares composited screen samples with the last three samples of the trial.
For a stable measurement, use a static wallpaper and a widget with visible content.
Hit tests, actual window order and the app's content-occlusion flag distinguish
missing widgets from a stable wallpaper. Times include the Windows transition.
"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import json
from pathlib import Path
import statistics
import sys
import time


def arguments():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--run", action="store_true", help="allow switching the interactive desktop")
    parser.add_argument("--output-dir", type=Path, help="directory for timing JSON")
    parser.add_argument("--mode", choices=["window", "maximized", "fullscreen"], default="window")
    parser.add_argument("--runs", type=int, choices=range(1, 11), default=3)
    parser.add_argument("--seconds", type=float, default=3, help="observation time for each switch")
    args = parser.parse_args()
    if args.run and (args.output_dir is None or not 1 <= args.seconds <= 15):
        parser.error("--run requires --output-dir and an observation time between 1 and 15 seconds")
    return args


def main(args):
    if not args.run:
        print("Inspection only. No input sent. Use --help for the interactive trial.")
        return 0
    if sys.platform != "win32":
        raise RuntimeError("An interactive Windows desktop is required.")
    import numpy as np
    from PIL import ImageGrab
    import tkinter as tk
    import uiautomation as automation

    user = c.WinDLL("user32", use_last_error=True)

    def api(name, result, *params):
        func = getattr(user, name)
        func.restype, func.argtypes = result, params
        return func

    H, B, D, I, U, Pt = w.HWND, w.BOOL, w.DWORD, c.c_int, w.UINT, w.POINT
    api("SetProcessDpiAwarenessContext", B, c.c_void_p)(-4)
    foreground = api("GetForegroundWindow", H)
    focus = api("SetForegroundWindow", B, H)
    get_class = api("GetClassNameW", I, H, w.LPWSTR, I)
    get_rect = api("GetWindowRect", B, H, c.POINTER(w.RECT))
    hit = api("WindowFromPoint", H, Pt)
    ancestor = api("GetAncestor", H, H, U)
    child = api("FindWindowExW", H, H, H, w.LPCWSTR, w.LPCWSTR)
    visible = api("IsWindowVisible", B, H)
    minimized = api("IsIconic", B, H)
    prop = api("GetPropW", H, H, w.LPCWSTR)
    mouse = api("mouse_event", None, D, D, D, D, c.c_size_t)
    key = api("keybd_event", None, w.BYTE, w.BYTE, D, c.c_size_t)
    place_pointer = api("SetCursorPos", B, I, I)
    get_pointer = api("GetCursorPos", B, c.POINTER(Pt))
    callback = c.WINFUNCTYPE(B, H, w.LPARAM)
    enum = api("EnumWindows", B, callback, w.LPARAM)
    screen_size = api("GetSystemMetrics", I, I)
    find_window = api("FindWindowW", H, w.LPCWSTR, w.LPCWSTR)

    def windows():
        handles = []
        enum(callback(lambda hwnd, _: handles.append(hwnd) or True), 0)
        return handles

    def classname(hwnd):
        buf = c.create_unicode_buffer(128)
        get_class(hwnd, buf, len(buf))
        return buf.value

    def bounds(hwnd):
        rect = w.RECT()
        get_rect(hwnd, c.byref(rect))
        return rect.left, rect.top, rect.right, rect.bottom

    def at(pt):
        return ancestor(hit(Pt(*pt)), 2)

    def family(hwnd):
        return prop(hwnd, "LumeDesktopCompanionOwner") or prop(hwnd, "LumeGlassSurfaceOwner") or hwnd

    def cursor():
        pt = Pt()
        if not get_pointer(c.byref(pt)):
            raise RuntimeError("No interactive pointer.")
        return pt.x, pt.y

    tray = find_window("Shell_TrayWnd", None)
    desktop = next((h for h in windows() if classname(h) in ("WorkerW", "Progman") and
                    child(h, None, "SHELLDLL_DefView", None)), None)
    if not desktop or not tray:
        raise RuntimeError("Explorer desktop or taskbar was not found.")
    width, height = screen_size(0), screen_size(1)
    targets, regions, checks = {}, {}, {}
    for h in windows():
        cls = classname(h)
        if not visible(h) or minimized(h) or not cls.startswith("LumeNativeDesktop"):
            continue
        left, top, right, bottom = bounds(h)
        r = max(0, left + 8), max(0, top + 8), min(width, right - 8), min(height, bottom - 8)
        if r[2] - r[0] < 32 or r[3] - r[1] < 32:
            continue
        label = "organizer" if prop(h, "LumeDesktopShelf") else "clock" if "Clock" in cls else "widget"
        name = f"{label}@{left},{top}"
        targets[name], regions[name] = h, r
        checks[name] = [(int(r[0] + (r[2]-r[0])*x), int(r[1] + (r[3]-r[1])*y))
                        for x in (.16, .5, .84) for y in (.2, .51, .81)]
    if not targets:
        raise RuntimeError("No visible Lume desktop widget on the primary display.")
    background = next(((int(width*x), int(height*y)) for x in (.85, .65, .25, .5, .75, .12)
                       for y in (.26, .62, .4, .82) if all(x*width+24 < l or x*width-24 > r or
                       y*height+24 < t or y*height-24 > b for l,t,r,b in regions.values())), None)
    if not background:
        raise RuntimeError("No clear wallpaper area for comparison.")
    bx, by = background
    regions["desktop"] = bx-24, by-24, bx+24, by+24

    output = args.output_dir.resolve()
    # The desktop may have been redirected to another folder.
    desktop_path = c.create_unicode_buffer(260)
    if c.windll.shell32.SHGetFolderPathW(None, 0x10, None, 0, desktop_path) == 0:
        if output.is_relative_to(Path(desktop_path.value).resolve()):
            raise RuntimeError("Choose a test output directory outside the desktop.")
    output.mkdir(parents=True, exist_ok=True)
    out_file = output / f"widget-reveal-{args.mode}-{time.time_ns()}.json"
    button = automation.Control(ClassName="Shell_TrayWnd", searchDepth=1).ButtonControl(
        ClassName="SystemTray.ShowDesktopButton")
    previous_focus, previous_cursor = foreground(), cursor()
    own_pointer = None
    marker = tk.Tk()
    marker.title("Desktop widget timing check")
    marker.configure(bg="#232126")
    if args.mode == "fullscreen":
        marker.attributes("-fullscreen", True)
    elif args.mode == "maximized":
        marker.state("zoomed")
    else:
        marker.geometry(f"{int(width*.68)}x{int(height*.62)}+24+45")
    marker.update()
    hwnd = ancestor(marker.winfo_id(), 2)

    def pulse(seconds):
        end = time.perf_counter() + seconds
        while time.perf_counter() < end:
            marker.update()
            time.sleep(.01)

    def click(point, expected):
        nonlocal own_pointer
        own_pointer = point
        place_pointer(*point)
        time.sleep(.016)
        if cursor() != point or at(point) != expected:
            raise RuntimeError("Window or pointer moved. No click sent.")
        mouse(2, 0, 0, 0, 0)
        try:
            time.sleep(.016)
        finally:
            stamp = time.perf_counter()
            mouse(4, 0, 0, 0, 0)
        return stamp

    def switch():
        if args.mode == "fullscreen":
            key(0x5B, 0, 0, 0)
            try:
                key(68, 0, 0, 0)
            finally:
                stamp = time.perf_counter()
                key(68, 0, 2, 0)
                key(0x5B, 0, 2, 0)
            return stamp
        if not button.Exists(.8, 0) or not button.IsEnabled:
            raise RuntimeError("Show Desktop button unavailable. No click sent.")
        rect = button.BoundingRectangle
        return click((int((rect.left+rect.right)/2), int((rect.top+rect.bottom)/2)), tray)

    def frame():
        image = np.asarray(ImageGrab.grab())
        return {n: np.array(image[t:b:12, l:r:12, :3], dtype=np.int16)
                for n, (l,t,r,b) in regions.items()}

    def shell_has_focus():
        return foreground() in (desktop, tray) and at(background) == desktop

    class LastInput(c.Structure):
        _fields_ = [("size", U), ("tick", D)]

    def last_input():
        info = LastInput(c.sizeof(LastInput), 0)
        return info.tick if user.GetLastInputInfo(c.byref(info)) else 0

    runs, switched, changed_input = [], False, False
    try:
        for trial in range(args.runs):
            marker.deiconify()
            marker.lift()
            marker.focus_force()
            pulse(.32)
            if foreground() != hwnd:
                marker.attributes("-topmost", True)
                marker.update()
                l,t,r,b = bounds(hwnd)
                click(((l+r)//2,(t+b)//2), hwnd)
                marker.attributes("-topmost", False)
                pulse(.1)
            if foreground() != hwnd:
                raise RuntimeError("Test window did not gain focus.")
            covered = [n for n in targets if at(checks[n][4]) == hwnd]
            if not covered:
                raise RuntimeError("Test window did not cover any widgets.")
            before = frame()
            start = switch()
            switched = True
            samples, frames = [], []
            last_tick = None
            expected_pointer = cursor()
            while time.perf_counter()-start < args.seconds:
                marker.update()
                # Ignore our own mouse-up until it has reached the input queue.
                if last_tick is None and time.perf_counter()-start > .18:
                    last_tick = last_input()
                if cursor() != expected_pointer or (last_tick and last_input() != last_tick):
                    changed_input = True
                    raise RuntimeError("Input changed during measurement. Stopping.")
                z = windows()
                snapshot = {}
                for n,h in targets.items():
                    snapshot[n] = [bool(visible(h) and not minimized(h) and h in z and z.index(h)<z.index(desktop)),
                                   bool(prop(h,"LumeContentOccluded")),
                                   sum(family(at(point))==h for point in checks[n])]
                state_ms = round((time.perf_counter()-start)*1000,1)
                host_focus, blank = foreground()==desktop, at(background)==desktop
                frames.append(frame())
                samples.append(dict(stateMs=state_ms,frameMs=round((time.perf_counter()-start)*1000,1),
                                    hostFocus=host_focus,backgroundHit=blank,windows=snapshot))
            if not shell_has_focus():
                changed_input = True
                raise RuntimeError("Explorer did not expose the sampled desktop or focus changed.")
            switch()
            switched = False
            pulse(.4)
            if foreground() != hwnd or minimized(hwnd):
                changed_input = True
                raise RuntimeError("Window restoration was not confirmed.")
            metrics = {}
            for n in regions:
                ref = np.median(np.stack([im[n] for im in frames[-3:]]), axis=0)
                errors = [float(np.abs(im[n]-ref).mean()) for im in frames]
                limit = max(3, min(11, .08*float(np.abs(before[n]-ref).mean())))
                def eligible(sample):
                    if n == "desktop":
                        return sample["backgroundHit"]
                    ordered, occluded, hits = sample["windows"][n]
                    return ordered and not occluded and (hits>0 or n.startswith("widget@"))
                broad = [eligible(s) and e<=max(6,2*limit) for s,e in zip(samples,errors)]
                strict = [eligible(s) and e<=limit for s,e in zip(samples,errors)]
                first = next((i for i in range(len(broad)-1) if all(broad[i:i+2])), None)
                stable = next((i for i in range(len(strict)-2) if all(strict[-3:]) and
                               all(strict[i:i+3]) and sum(strict[i:])/len(strict[i:])>=.95), None)
                flicker = first is not None and any(not any(broad[i:i+2]) for i in range(first+2,len(broad)-1))
                metrics[n] = {"firstVisibleMs":None if first is None else samples[first]["frameMs"],
                              "stableMs":None if stable is None else samples[stable]["frameMs"],
                              "lostForTwoFrames":flicker}
            for n in targets:
                a,b = metrics[n]["stableMs"],metrics["desktop"]["stableMs"]
                metrics[n]["extraAfterWallpaperMs"] = None if a is None or b is None else round(a-b,1)
            host_ms = next((samples[i]["stateMs"] for i in range(len(samples)-1) if
                            samples[i]["hostFocus"] and samples[i+1]["hostFocus"]),None)
            runs.append(dict(shellHostForegroundMs=host_ms,mode=args.mode,trigger="Win+D" if args.mode=="fullscreen" else "taskbarMouseUp",
                             trial=trial+1,covered=covered,metrics=metrics,samples=samples,
                             sampleIntervalMedianMs=round(statistics.median(b["frameMs"]-a["frameMs"]
                                 for a,b in zip(samples,samples[1:])),1)))
            out_file.write_text(json.dumps(runs,indent=2),encoding="utf-8")
            print(f"Trial {trial+1}",json.dumps(metrics))
    finally:
        try:
            if switched and not changed_input and (own_pointer is None or cursor()==own_pointer) and shell_has_focus():
                switch()
                pulse(.4)
        finally:
            may_restore_focus = foreground()==hwnd
            marker.destroy()
            if not changed_input:
                if may_restore_focus and previous_focus and not minimized(previous_focus):
                    focus(previous_focus)
                if own_pointer is not None and cursor()==own_pointer:
                    place_pointer(*previous_cursor)
    print(out_file)
    return 1 if any(t["metrics"][n]["stableMs"] is None or t["metrics"][n]["lostForTwoFrames"]
                    for t in runs for n in t["covered"]) else 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(arguments()))
    except (OSError, RuntimeError, ValueError, ImportError) as error:
        print(error, file=sys.stderr)
        raise SystemExit(2)

import ctypes
import os
import subprocess
import sys
import time
from ctypes import wintypes

user32 = ctypes.windll.user32
WM_CLOSE = 0x0010

def find_window_for_pid(pid):
    found = []
    WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(hwnd, _):
        wpid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value == pid and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True
    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None

def run_case(name, cmd, cwd, expect_success=True, wait_seconds=4.0):
    proc = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace")
    try:
        time.sleep(wait_seconds)
        if proc.poll() is None:
            hwnd = find_window_for_pid(proc.pid)
            if hwnd:
                user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
            else:
                proc.terminate()
        try:
            out, _ = proc.communicate(timeout=25)
        except subprocess.TimeoutExpired:
            proc.kill()
            out, _ = proc.communicate()
            print(f"FAIL {name}: timeout after WM_CLOSE")
            return False
        code = proc.returncode
        errors = [line for line in out.splitlines() if "[ERROR]" in line or "[FATAL]" in line]
        ok = (code == 0 if expect_success else code != 0) and (not errors if expect_success else True)
        print(f"{'PASS' if ok else 'FAIL'} {name}: exit={code} errors={len(errors)}")
        if not ok and errors:
            for line in errors[:5]:
                print("   ", line)
        return ok
    except Exception as exc:
        print(f"FAIL {name}: {exc}")
        try:
            proc.kill()
        except Exception:
            pass
        return False

def main():
    root = r"F:\SmartCpp\AetherEngine"
    outside = r"C:\Users\ASUS\WorkBuddy\2026-12-25-08-46-43"
    results = []
    for cfg, sub in (("Debug", "Debug"), ("Release", "Release")):
        for exe in ("AetherEditor.exe", "AetherRuntime.exe"):
            for scene in (None, "stage6", "procedural"):
                cmd = [os.path.join(root, "Build", "vs2026-" + cfg.lower(), sub, exe),
                       "--width=640", "--height=480"]
                if scene:
                    cmd.append("--scene=" + scene)
                label = f"{cfg}/{exe[:-4]}/{scene or 'default'}"
                results.append(run_case(label, cmd, root))

    dbg_rt = os.path.join(root, "Build", "vs2026-debug", "Debug", "AetherRuntime.exe")
    rel_rt = os.path.join(root, "Build", "vs2026-release", "Release", "AetherRuntime.exe")
    dbg_pkg = os.path.join(root, "Build", "Packages", "Stage12DebugSmoke")
    rel_pkg = os.path.join(root, "Build", "Packages", "Stage12ReleaseSmoke")

    results.append(run_case("DebugPackageStandalone",
                            [os.path.join(dbg_pkg, "AetherRuntime.exe"), "--width=640", "--height=480"], outside))
    results.append(run_case("ReleasePackageStandalone",
                            [os.path.join(rel_pkg, "AetherRuntime.exe"), "--width=640", "--height=480"], outside))
    results.append(run_case("ExplicitProjectOverride",
                            [dbg_rt, "--project=GameProject.json", "--width=640", "--height=480"], root))
    results.append(run_case("NoScripts",
                            [dbg_rt, "--no-scripts", "--width=640", "--height=480"], root))
    results.append(run_case("InvalidProjectFails",
                            [dbg_rt, "--project=DoesNotExist.json", "--width=640", "--height=480"],
                            root, expect_success=False, wait_seconds=1.0))
    results.append(run_case("LuaScriptHotReloadPath",
                            [rel_rt, "--script=Content/Scripts/NpcBehavior.lua", "--width=640", "--height=480"], root))

    print(f"\nSMOKE SUMMARY: {sum(results)}/{len(results)} PASS")
    return 0 if all(results) else 1

if __name__ == "__main__":
    sys.exit(main())

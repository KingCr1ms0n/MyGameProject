#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""AetherEngine Demo001 end-to-end smoke test (Agent 08 / D030).

Reuses the find_window_for_pid / WM_CLOSE / run_case paradigm of
Build/smoke_ow026.py. Checks exit codes, [ERROR]/[FATAL] log lines and
D3D12 Debug Layer errors across Debug/Release AetherDemo001.exe launches,
command-line overrides, save/continue time preservation and an
AetherGamePackager standalone package.

Only touches the dedicated QA save slots ``Demo001/Saves/qa_smoke_<cfg>.json``;
an existing file at those exact paths is restored after the run.
Standard library only, UTF-8, Windows.

Usage:
    python Build/smoke_demo001.py
    python Build/smoke_demo001.py --config=Debug --case=Save
    python Build/smoke_demo001.py --config=Release --exe=<AetherDemo001.exe>
"""

import argparse
import ctypes
import datetime
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

ROOT_DEFAULT = Path(__file__).resolve().parent.parent
DEFAULT_PROJECT = "Demo001/GameProject.json"
DEFAULT_SCENE = "Demo001/Scenes/Demo001Manor.scene.json"
QA_SLOT_PREFIX = "qa_smoke_"
WINDOW_WAIT_SECONDS = 4.0
COMMUNICATE_TIMEOUT = 30.0

WM_CLOSE = 0x0010
ERROR_TAGS = ("[ERROR]", "[FATAL]")
DEBUG_LAYER_MARKERS = ("D3D12-Debug", "D3D12 DEBUG", "Debug Layer", "DebugLayerErrors=")

user32 = ctypes.windll.user32 if os.name == "nt" else None


def find_window_for_pid(pid):
    """Return the first visible top-level HWND owned by pid, or None."""
    if user32 is None:
        return None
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


def classify_output(output):
    """Split captured output into engine errors and Debug Layer errors."""
    errors = []
    debug_layer = []
    for line in output.splitlines():
        stripped = line.strip()
        is_error = any(tag in stripped for tag in ERROR_TAGS)
        is_debug_text = any(marker in stripped for marker in DEBUG_LAYER_MARKERS)
        nonzero_debug_count = False
        if "DebugLayerErrors=" in stripped:
            match = re.search(r"DebugLayerErrors=(\d+)", stripped)
            nonzero_debug_count = bool(match and int(match.group(1)) > 0)
        if is_error:
            errors.append(stripped)
            if is_debug_text or nonzero_debug_count:
                debug_layer.append(stripped)
        elif nonzero_debug_count:
            debug_layer.append(stripped)
    return errors, debug_layer


def run_case(name, cmd, cwd, expect_success=True, wait_seconds=WINDOW_WAIT_SECONDS,
             must_contain=None, extra_check=None, verbose=False):
    """Run one smoke case; return a result dict with captured output.

    wait_seconds=None runs a short-lived CLI tool to completion (no WM_CLOSE).
    """
    if verbose:
        print(f"CMD {name}: {' '.join(str(part) for part in cmd)}")
    started_at = datetime.datetime.now()
    try:
        proc = subprocess.Popen(
            [str(part) for part in cmd],
            cwd=str(cwd),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
    except Exception as exc:
        print(f"FAIL {name}: cannot launch: {exc}")
        return {"name": name, "ok": False, "exit": None, "errors": 1,
                "debug_layer": 0, "detail": str(exc), "output": ""}

    detail = ""
    try:
        if wait_seconds is not None:
            time.sleep(wait_seconds)
            if proc.poll() is None:
                hwnd = find_window_for_pid(proc.pid)
                if hwnd:
                    user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
                else:
                    proc.terminate()
        try:
            output, _ = proc.communicate(timeout=COMMUNICATE_TIMEOUT)
        except subprocess.TimeoutExpired:
            proc.kill()
            output, _ = proc.communicate()
            print(f"FAIL {name}: timeout after WM_CLOSE")
            return {"name": name, "ok": False, "exit": proc.returncode,
                    "errors": 1, "debug_layer": 0,
                    "detail": "timeout after WM_CLOSE", "output": output}
    except Exception as exc:
        print(f"FAIL {name}: {exc}")
        try:
            proc.kill()
        except Exception:
            pass
        return {"name": name, "ok": False, "exit": None, "errors": 1,
                "debug_layer": 0, "detail": str(exc), "output": ""}

    code = proc.returncode
    errors, debug_layer = classify_output(output)
    ok = (code == 0 if expect_success else code != 0)
    if expect_success and errors:
        ok = False
    if debug_layer:
        ok = False
    if must_contain and must_contain not in output:
        ok = False
        detail = f"missing expected text '{must_contain}'"
    if extra_check is not None and ok:
        try:
            extra_ok, extra_detail = extra_check(output, started_at)
        except Exception as exc:
            extra_ok, extra_detail = False, f"check exception: {exc}"
        if not extra_ok:
            ok = False
        detail = (detail + "; " if detail else "") + extra_detail

    tag = "PASS" if ok else "FAIL"
    suffix = f" {detail}" if detail else ""
    print(f"{tag} {name}: exit={code} errors={len(errors)} "
          f"debugLayer={len(debug_layer)}{suffix}")
    if not ok:
        for line in (errors + debug_layer)[:5]:
            print("   ", line)
    return {"name": name, "ok": ok, "exit": code, "errors": len(errors),
            "debug_layer": len(debug_layer), "detail": detail, "output": output}


class SlotGuard:
    """Back up and restore a single dedicated QA save slot."""

    def __init__(self, path):
        self.path = Path(path)
        self.existed = self.path.is_file()
        self.original = self.path.read_bytes() if self.existed else None

    def clear(self):
        if self.path.is_file():
            self.path.unlink()

    def restore(self):
        try:
            if self.existed:
                self.path.parent.mkdir(parents=True, exist_ok=True)
                self.path.write_bytes(self.original)
            elif self.path.is_file():
                self.path.unlink()
        except OSError as exc:
            print(f"WARN could not restore QA save slot {self.path}: {exc}")


def days_since_year_zero(year, month, day):
    """Proleptic Gregorian days since 0000-01-01 (mirrors GameTimeSystem.cpp)."""
    y = year - (1 if month <= 2 else 0)
    era = y // 400
    yoe = y - era * 400
    mp = month - 3 if month > 2 else month + 9
    doy = (153 * mp + 2) // 5 + day - 1
    doe = yoe * 365 + yoe // 4 - yoe // 100 + doy
    return era * 146097 + doe - 719468 + 719528


def seconds_since_year_zero(when):
    return (float(days_since_year_zero(when.year, when.month, when.day)) * 86400.0
            + when.hour * 3600.0 + when.minute * 60.0 + when.second)


def read_save_time(slot_path):
    data = json.loads(slot_path.read_text(encoding="utf-8"))
    t = data["time"]
    when = datetime.datetime(int(t["year"]), int(t["month"]), int(t["day"]),
                             int(t["hour"]), int(t["minute"]), int(t["second"]))
    return data, t, when


def make_new_save_check(slot_path):
    def check(output, started_at):
        if "Starting new game" not in output:
            return False, "missing 'Starting new game' log"
        if not slot_path.is_file():
            return False, f"save file not created: {slot_path}"
        try:
            data, t, when = read_save_time(slot_path)
        except Exception as exc:
            return False, f"invalid save JSON: {exc}"
        drift = abs((when - started_at).total_seconds())
        if drift > 180.0:
            return False, f"new game time drift {drift:.1f}s from system local time"
        if t.get("initializedFromSave") is not False:
            return False, "initializedFromSave should be false for a new game"
        slots = data.get("inventory", {}).get("slots", [])
        if len(slots) != 20:
            return False, f"expected 20 inventory slots, got {len(slots)}"
        return True, f"newGameTime={when:%Y-%m-%d %H:%M:%S} drift={drift:.1f}s slots=20"
    return check


def make_continue_check(slot_path, slot_name, seed_time):
    def check(output, _started_at):
        if f"Continuing game from save slot '{slot_name}'" not in output:
            return False, "missing 'Continuing game from save slot' log"
        if f"Loaded slot '{slot_name}'" not in output:
            return False, "missing 'Loaded slot' log"
        if not slot_path.is_file():
            return False, f"save file missing: {slot_path}"
        try:
            data, t, when = read_save_time(slot_path)
        except Exception as exc:
            return False, f"invalid save JSON: {exc}"
        advanced = (when - seed_time).total_seconds()
        now = datetime.datetime.now()
        if when.date() != seed_time.date() or not (0.0 <= advanced < 180.0):
            return False, (f"time was reset or corrupted: {when:%Y-%m-%d %H:%M:%S} "
                           f"(seed {seed_time:%Y-%m-%d %H:%M:%S}, delta {advanced:.1f}s)")
        if abs((when - now).total_seconds()) < 86400.0:
            return False, "restored time matches current system time (reset suspected)"
        if t.get("initializedFromSave") is not True:
            return False, "initializedFromSave should be true after loading a save"
        if len(data.get("inventory", {}).get("slots", [])) != 20:
            return False, "inventory slot count changed across save/load"
        return True, f"restoredTime={when:%Y-%m-%d %H:%M:%S} delta={advanced:.1f}s (not system time)"
    return check


def seed_past_time(slot_path, seed_time):
    """Rewrite only the time section of a freshly created QA save to a past date."""
    data = json.loads(slot_path.read_text(encoding="utf-8"))
    data["time"].update({
        "year": seed_time.year,
        "month": seed_time.month,
        "day": seed_time.day,
        "hour": seed_time.hour,
        "minute": seed_time.minute,
        "second": seed_time.second,
        "gameSeconds": seconds_since_year_zero(seed_time),
        "timeScale": 1.0,
        "paused": False,
        "initializedFromSave": False,
    })
    slot_path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")


def default_exe_for_config(root, config):
    return (root / "Build" / f"vs2026-{config.lower()}" / config / "AetherDemo001.exe")


def default_packager_for_config(root, config):
    return (root / "Build" / f"vs2026-{config.lower()}" / config / "AetherGamePackager.exe")


def parse_args(argv):
    parser = argparse.ArgumentParser(description="AetherEngine Demo001 smoke suite")
    parser.add_argument("--config", default="Both",
                        help="Debug, Release or Both (default: Both)")
    parser.add_argument("--exe=", dest="exe", default=None,
                        help="Override AetherDemo001.exe path (single target)")
    parser.add_argument("--case=", dest="case", default=None,
                        help="Comma-separated substring filter, e.g. Debug/Save,Package")
    parser.add_argument("--root=", dest="root", default=str(ROOT_DEFAULT),
                        help="Repository root (default: parent of Build/)")
    parser.add_argument("--packager=", dest="packager", default=None,
                        help="Override AetherGamePackager.exe path")
    parser.add_argument("--package-dir=", dest="package_dir", default=None,
                        help="Override standalone package output directory")
    parser.add_argument("--package-project=", dest="package_project", default=None,
                        help="Override GameProject.json used by AetherGamePackager")
    parser.add_argument("--wait=", dest="wait", type=float, default=WINDOW_WAIT_SECONDS,
                        help="Seconds before WM_CLOSE for interactive cases")
    parser.add_argument("--timeout=", dest="timeout", type=float,
                        default=COMMUNICATE_TIMEOUT,
                        help="Seconds to wait for process exit after WM_CLOSE")
    parser.add_argument("-v", "--verbose", action="store_true", help="Print case commands")
    args = parser.parse_args(argv)
    config = args.config.strip().lower()
    if config not in ("debug", "release", "both"):
        parser.error("--config must be Debug, Release or Both")
    return args


def build_cases(args, root):
    """Build ordered (spec, slot_guard_or_None) list of smoke cases."""
    global COMMUNICATE_TIMEOUT
    COMMUNICATE_TIMEOUT = args.timeout

    if args.exe:
        cfg_label = args.config if args.config.lower() in ("debug", "release") else "Custom"
        targets = [(cfg_label, Path(args.exe))]
    elif args.config.lower() == "both":
        targets = [("Debug", default_exe_for_config(root, "Debug")),
                   ("Release", default_exe_for_config(root, "Release"))]
    else:
        cfg = args.config.capitalize()
        targets = [(cfg, default_exe_for_config(root, cfg))]

    saves_dir = root / "Demo001" / "Saves"
    cases = []
    guards = []
    base_args = ["--width=640", "--height=480"]

    for cfg_label, exe in targets:
        slot_name = f"{QA_SLOT_PREFIX}{cfg_label.lower()}"
        slot_path = saves_dir / f"{slot_name}.json"
        guard = SlotGuard(slot_path)
        guards.append(guard)
        prefix = f"{cfg_label}/"

        cases.append({
            "name": prefix + "DefaultLaunch",
            "cmd": [exe] + base_args,
            "cwd": root,
            "expect_success": True,
        })
        cases.append({
            "name": prefix + "ExplicitProject",
            "cmd": [exe, f"--project={DEFAULT_PROJECT}"] + base_args,
            "cwd": root,
            "expect_success": True,
        })
        cases.append({
            "name": prefix + "ExplicitScene",
            "cmd": [exe, f"--scene={DEFAULT_SCENE}"] + base_args,
            "cwd": root,
            "expect_success": True,
        })
        cases.append({
            "name": prefix + "SpawnOverride",
            "cmd": [exe, "--spawn=10.0,0.5,12.0", "--no-save"] + base_args,
            "cwd": root,
            "expect_success": True,
        })
        no_save_slot = f"{QA_SLOT_PREFIX}nosave_{cfg_label.lower()}_{os.getpid()}"
        no_save_path = saves_dir / f"{no_save_slot}.json"

        def no_save_check(_output, _started_at, path=no_save_path):
            if path.is_file():
                return False, f"--no-save still wrote {path}"
            return True, "no save file written"

        cases.append({
            "name": prefix + "NoSave",
            "cmd": [exe, "--no-save", f"--save-slot={no_save_slot}"] + base_args,
            "cwd": root,
            "expect_success": True,
            "extra_check": no_save_check,
        })
        cases.append({
            "name": prefix + "InvalidSceneFails",
            "cmd": [exe, "--scene=Demo001/Scenes/DoesNotExist.scene.json",
                    "--no-save"] + base_args,
            "cwd": root,
            "expect_success": False,
            "must_contain": "Failed to load scene",
            "wait_seconds": 1.0,
        })
        cases.append({
            "name": prefix + "SaveNewGame",
            "cmd": [exe, f"--save-slot={slot_name}"] + base_args,
            "cwd": root,
            "expect_success": True,
            "wait_seconds": max(args.wait, 6.0),  # > 5s autosave interval
            "prepare": guard.clear,
            "extra_check": make_new_save_check(slot_path),
        })
        seed_time = datetime.datetime(2001, 2, 3, 4, 5, 6)

        def seed_prepare(path=slot_path, seed=seed_time):
            if not path.is_file():
                raise RuntimeError(f"missing new-game save {path}; run SaveNewGame first")
            seed_past_time(path, seed)

        cases.append({
            "name": prefix + "SaveContinueTimePreserved",
            "cmd": [exe, f"--save-slot={slot_name}"] + base_args,
            "cwd": root,
            "expect_success": True,
            "prepare": seed_prepare,
            "extra_check": make_continue_check(slot_path, slot_name, seed_time),
        })

    # Standalone packaging cases (one set for the selected target).
    pack_label = "Debug" if args.config.lower() in ("debug", "both") else args.config.capitalize()
    packager = Path(args.packager) if args.packager else default_packager_for_config(root, pack_label)
    package_exe = args.exe and Path(args.exe) or targets[-1][1]
    pkg_dir = Path(args.package_dir) if args.package_dir else (
        root / "Build" / "Packages" / f"Demo001Smoke-{pack_label}")
    package_project = (Path(args.package_project) if args.package_project
                       else root / DEFAULT_PROJECT)
    package_cmd = [packager, f"--project={package_project}",
                   f"--out={pkg_dir}", f"--exe={package_exe}"]

    cases.append({
        "name": "PackagerBuildStandalone",
        "cmd": package_cmd,
        "cwd": root,
        "expect_success": True,
        "wait_seconds": None,
    })
    cases.append({
        "name": "PackagerVerifyOnly",
        "cmd": [packager, f"--project={package_project}",
                f"--out={pkg_dir}", "--verify-only"],
        "cwd": root,
        "expect_success": True,
        "must_contain": "VERIFIED",
        "wait_seconds": None,
    })

    # Tools/GamePackager/main.cpp currently renames the payload to AetherRuntime.exe;
    # pick whichever packaged exe is present (newest if both exist from prior runs).
    packaged_candidates = [p for p in (pkg_dir / "AetherDemo001.exe",
                                       pkg_dir / "AetherRuntime.exe") if p.is_file()]
    packaged_exe = (max(packaged_candidates, key=lambda p: p.stat().st_mtime)
                    if packaged_candidates else pkg_dir / "AetherRuntime.exe")

    cases.append({
        "name": "PackagedRun",
        "cmd": [packaged_exe, "--no-save"] + base_args,
        "cwd": pkg_dir,
        "expect_success": True,
    })
    external_cwd = tempfile.mkdtemp(prefix="demo001_smoke_")
    cases.append({
        "name": "PackagedRunExternalCwd",
        "cmd": [packaged_exe, "--no-save"] + base_args,
        "cwd": external_cwd,
        "expect_success": True,
    })
    return cases, guards, external_cwd


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    root = Path(args.root).resolve()
    if not root.is_dir():
        print(f"ERROR repository root not found: {root}")
        return 2

    cases, guards, external_cwd = build_cases(args, root)
    filters = ([part.strip().lower() for part in args.case.split(",") if part.strip()]
               if args.case else [])
    selected = [case for case in cases
                if not filters or any(f in case["name"].lower() for f in filters)]
    if not selected:
        print(f"ERROR no cases matched --case={args.case}")
        return 2

    print(f"Demo001 smoke: {len(selected)}/{len(cases)} cases selected "
          f"(config={args.config}, root={root})")
    results = []
    try:
        for case in selected:
            prepare = case.get("prepare")
            if prepare:
                try:
                    prepare()
                except Exception as exc:
                    print(f"FAIL {case['name']}: prepare failed: {exc}")
                    results.append({"name": case["name"], "ok": False})
                    continue
            results.append(run_case(
                case["name"], case["cmd"], case["cwd"],
                expect_success=case.get("expect_success", True),
                wait_seconds=case.get("wait_seconds", args.wait),
                must_contain=case.get("must_contain"),
                extra_check=case.get("extra_check"),
                verbose=args.verbose,
            ))
    finally:
        for guard in guards:
            guard.restore()
        if external_cwd and os.path.isdir(external_cwd):
            try:
                for entry in Path(external_cwd).iterdir():
                    if entry.is_file():
                        entry.unlink()
                os.rmdir(external_cwd)
            except OSError:
                pass

    passed = sum(1 for item in results if item["ok"])
    failed = [item["name"] for item in results if not item["ok"]]
    print(f"\nDEMO001 SMOKE SUMMARY: {passed}/{len(results)} PASS "
          f"({len(failed)} FAIL, {len(cases) - len(selected)} FILTERED)")
    if failed:
        print("Failed cases: " + ", ".join(failed))
        if any(name.startswith("Packager") for name in failed):
            print("Packaging hint: verify Demo001/GameProject.json contentDirectory/scene "
                  "and Tools/GamePackager/main.cpp runtime naming (see TestReport.md §5).")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

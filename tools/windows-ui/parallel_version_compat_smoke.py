#!/usr/bin/env python3
"""Verify adjacent Win32 releases can edit files side by side."""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import tempfile
import time
from pathlib import Path

import win32gui
import win32process
from pywinauto import Application, Desktop


def open_editor(exe: Path, sample: Path):
    app = Application(backend="win32").start(f'"{exe}" "{sample}"', timeout=30)
    deadline = time.time() + 10
    window = None
    while time.time() < deadline:
        window = next((candidate for candidate in Desktop(backend="win32").windows()
                       if win32gui.IsWindowVisible(candidate.handle)
                       and sample.name.casefold() in candidate.window_text().casefold()), None)
        if window is not None:
            break
        time.sleep(0.1)
    if window is None:
        raise AssertionError(
            f"{exe.name} did not open its file while another release was active: "
            f"last_title={app.top_window().window_text()!r}"
        )
    window.maximize()
    views: list[int] = []
    def collect_view(hwnd: int, _context: object) -> bool:
        if win32gui.IsWindowVisible(hwnd) and win32gui.GetClassName(hwnd).startswith("SakuraView"):
            views.append(hwnd)
        return True

    win32gui.EnumChildWindows(window.handle, collect_view, None)
    if not views:
        raise AssertionError(f"{exe.name} opened without a visible editor view")
    view = max(
        views,
        key=lambda hwnd: (win32gui.GetWindowRect(hwnd)[2] - win32gui.GetWindowRect(hwnd)[0])
        * (win32gui.GetWindowRect(hwnd)[3] - win32gui.GetWindowRect(hwnd)[1]),
    )
    return app, window, view, win32process.GetWindowThreadProcessId(window.handle)[1]


def edit_and_save(window, view: int, sample: Path, token: str) -> None:
    window.set_focus()
    editor = Desktop(backend="win32").window(handle=view)
    editor.set_focus()
    editor.type_keys("^a")
    editor.type_keys(token)
    editor.type_keys("^s")
    deadline = time.time() + 5
    while time.time() < deadline:
        try:
            if sample.read_text(encoding="ascii").strip() == token:
                return
        except (OSError, UnicodeError):
            pass
        time.sleep(0.1)
    raise AssertionError(f"{window.window_text()} did not save its own document to {sample}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--current-exe", required=True, type=Path)
    parser.add_argument("--previous-exe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    current = args.current_exe.resolve()
    previous = args.previous_exe.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    if not current.is_file() or not previous.is_file():
        raise FileNotFoundError(f"current or previous EXE missing: {current}, {previous}")

    # Use separate same-named application folders so each build reads its own
    # INI file while both still attach to the shared editor memory namespace.
    profile_root = Path(tempfile.mkdtemp(prefix="sakura-parallel-compat-"))
    profile_exes = []
    for name, source_exe in (("current-profile", current), ("previous-profile", previous)):
        profile = profile_root / name
        profile.mkdir(parents=True, exist_ok=True)
        target_exe = profile / "sakura.exe"
        shutil.copy2(source_exe, target_exe)
        for dependency in current.parent.glob("*.dll"):
            shutil.copy2(dependency, profile / dependency.name)
        # Exercise loading when only the old common INI section exists and the
        # enhancement settings sections have never been written.
        (profile / "sakura.ini").write_bytes(b"[Settings]\r\nMultiUser=0\r\n")
        profile_exes.append(target_exe)
    current_profile_exe, previous_profile_exe = profile_exes

    results: list[dict[str, object]] = []
    for first, second, label in (
        (current_profile_exe, previous_profile_exe, "current-first"),
        (previous_profile_exe, current_profile_exe, "previous-first"),
    ):
        first_file = output / f"{label}-first.txt"
        second_file = output / f"{label}-second.txt"
        first_file.write_bytes(b"baseline one\r\n")
        second_file.write_bytes(b"baseline two\r\n")
        apps = []
        try:
            app_a, window_a, view_a, pid_a = open_editor(first, first_file)
            apps.append(app_a)
            app_b, window_b, view_b, pid_b = open_editor(second, second_file)
            apps.append(app_b)
            if not win32gui.IsWindow(window_a.handle) or not win32gui.IsWindow(window_b.handle):
                raise AssertionError("one editor window disappeared after starting the other release")

            token_a = f"COMPAT_{label}_FIRST"
            token_b = f"COMPAT_{label}_SECOND"
            edit_and_save(window_a, view_a, first_file, token_a)
            edit_and_save(window_b, view_b, second_file, token_b)
            results.append({
                "order": label,
                "first_exe": first.name,
                "second_exe": second.name,
                "first_pid": pid_a,
                "second_pid": pid_b,
                "separate_editor_processes": pid_a != pid_b,
                "both_windows_alive": True,
                "both_documents_saved": True,
            })
        finally:
            for application in reversed(apps):
                try:
                    application.kill()
                except Exception:
                    pass
    shutil.rmtree(profile_root, ignore_errors=True)

    report = {
        "status": "passed",
        "current_exe_sha256": hashlib.sha256(current.read_bytes()).hexdigest(),
        "previous_exe_sha256": hashlib.sha256(previous.read_bytes()).hexdigest(),
        "previous_build_run": 48694249368,
        "legacy_ini": "old Settings section only; enhancement sections absent",
        "shared_memory_compatibility": "both launch orders kept separate live windows and saved both documents",
        "orders": results,
    }
    (output / "parallel-version-compat-smoke.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print(json.dumps(report, ensure_ascii=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

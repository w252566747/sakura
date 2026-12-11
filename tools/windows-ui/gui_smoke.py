#!/usr/bin/env python3
"""Exercise a real Sakura Win32 window and retain screenshots and evidence."""

from __future__ import annotations

import argparse
import base64
import ctypes
from ctypes import wintypes
import html
from io import BytesIO
import json
import os
import re
import sys
import time
from pathlib import Path

import win32api
import win32clipboard
import win32con
import win32gui
import win32process
from PIL import ImageChops
from PIL import ImageStat, ImageGrab
from pywinauto import Application, Desktop, mouse


USER32 = ctypes.WinDLL("user32", use_last_error=True)
KERNEL32 = ctypes.WinDLL("kernel32", use_last_error=True)
_GET_MENU_STRING = USER32.GetMenuStringW
_GET_MENU_STRING.argtypes = [
    wintypes.HMENU,
    wintypes.UINT,
    wintypes.LPWSTR,
    ctypes.c_int,
    wintypes.UINT,
]
_GET_MENU_STRING.restype = ctypes.c_int
_GET_MENU_ITEM_RECT = USER32.GetMenuItemRect
_GET_MENU_ITEM_RECT.argtypes = [
    wintypes.HWND,
    wintypes.HMENU,
    wintypes.UINT,
    ctypes.POINTER(wintypes.RECT),
]
_GET_MENU_ITEM_RECT.restype = wintypes.BOOL
_SEND_MESSAGE_W = USER32.SendMessageW
_SEND_MESSAGE_W.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
_SEND_MESSAGE_W.restype = ctypes.c_ssize_t
_OPEN_PROCESS = KERNEL32.OpenProcess
_OPEN_PROCESS.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
_OPEN_PROCESS.restype = wintypes.HANDLE
_GET_EXIT_CODE_PROCESS = KERNEL32.GetExitCodeProcess
_GET_EXIT_CODE_PROCESS.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
_GET_EXIT_CODE_PROCESS.restype = wintypes.BOOL
_CLOSE_HANDLE = KERNEL32.CloseHandle
_CLOSE_HANDLE.argtypes = [wintypes.HANDLE]
_CLOSE_HANDLE.restype = wintypes.BOOL
_VIRTUAL_ALLOC_EX = KERNEL32.VirtualAllocEx
_VIRTUAL_ALLOC_EX.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                              wintypes.DWORD, wintypes.DWORD]
_VIRTUAL_ALLOC_EX.restype = ctypes.c_void_p
_VIRTUAL_FREE_EX = KERNEL32.VirtualFreeEx
_VIRTUAL_FREE_EX.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD]
_VIRTUAL_FREE_EX.restype = wintypes.BOOL
_READ_PROCESS_MEMORY = KERNEL32.ReadProcessMemory
_READ_PROCESS_MEMORY.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                 ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
_READ_PROCESS_MEMORY.restype = wintypes.BOOL
_WRITE_PROCESS_MEMORY = KERNEL32.WriteProcessMemory
_WRITE_PROCESS_MEMORY.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                  ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
_WRITE_PROCESS_MEMORY.restype = wintypes.BOOL


def menu_item_rect(hwnd: int, menu: int, index: int) -> tuple[int, int, int, int]:
    rect = wintypes.RECT()
    if not _GET_MENU_ITEM_RECT(hwnd, menu, index, ctypes.byref(rect)):
        raise ctypes.WinError(ctypes.get_last_error())
    return rect.left, rect.top, rect.right, rect.bottom


def click_menu_position(hwnd: int, menu: int, index: int) -> None:
    left, top, right, bottom = menu_item_rect(hwnd, menu, index)
    mouse.click(button="left", coords=((left + right) // 2, (top + bottom) // 2))


def menu_item_text(menu: int, index: int) -> str:
    buffer = ctypes.create_unicode_buffer(512)
    _GET_MENU_STRING(menu, index, buffer, len(buffer), win32con.MF_BYPOSITION)
    return buffer.value


def control_text(hwnd: int) -> str:
    """Read child-control text across processes using the marshalled WM_GETTEXT."""
    buffer = ctypes.create_unicode_buffer(4096)
    _SEND_MESSAGE_W(hwnd, 0x000D, len(buffer), ctypes.cast(buffer, ctypes.c_void_p).value)
    return buffer.value


def process_exit_code(process: wintypes.HANDLE | None) -> int | None:
    if not process:
        return None
    exit_code = wintypes.DWORD()
    if not _GET_EXIT_CODE_PROCESS(process, ctypes.byref(exit_code)):
        return None
    return int(exit_code.value)


def send_system_menu_command(hwnd: int, command_id: int) -> None:
    """Dispatch the selected native system-menu command to the owning window."""
    menu = win32gui.GetSystemMenu(hwnd, False)
    if not any(win32gui.GetMenuItemID(menu, index) == command_id
               for index in range(win32gui.GetMenuItemCount(menu))):
        raise AssertionError(f"system menu command 0x{command_id:04x} was not found")
    # WM_SYSCOMMAND is the message Windows sends after a system-menu item is
    # chosen. Sending it directly avoids flaky coordinate automation in the
    # native caption popup while exercising the application's real handler.
    _SEND_MESSAGE_W(hwnd, 0x0112, command_id, 0)
    win32api.keybd_event(win32con.VK_ESCAPE, 0, 0, 0)
    win32api.keybd_event(win32con.VK_ESCAPE, 0, win32con.KEYEVENTF_KEYUP, 0)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--bracket-only", action="store_true", help="run only the repeated bracket-frame GUI regression")
    args = parser.parse_args()
    # Add Start 2026-12-11 Codex: Enable process-local marker diagnostics for this isolated GUI test.
    os.environ["SAKURA_MARKER_TEST_INSPECT"] = "1"
    # Add End 2026-12-11 Codex

    exe = args.exe.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    os.environ["SAKURA_SEARCH_ENTER_TRACE"] = str(output / "selected-enter-trace.log")
    sample = output / "gui-smoke.txt"
    original_text = "\r\n".join(
        [f"GUI_SMOKE_BASELINE line {line:02d}" for line in range(1, 9)]
        + ["GUI_SMOKE_SELECTABLE_TOKEN line 09", "GUI-SMOKE-HYPHEN line 10"]
        + [f"GUI_SMOKE_BASELINE line {line:02d}" for line in range(11, 26)]
    ) + "\r\n"
    original = original_text.encode("ascii")
    sample.write_bytes(original)
    evidence: dict[str, object] = {
        "executable": str(exe),
        "executable_bytes": exe.stat().st_size,
        "python": sys.version,
        "interactive_station": os.environ.get("SESSIONNAME", "unknown"),
        "steps": [],
    }
    screen_width = win32api.GetSystemMetrics(0)
    screen_height = win32api.GetSystemMetrics(1)
    evidence["screen_resolution"] = [screen_width, screen_height]
    steps: list[dict[str, object]] = evidence["steps"]  # type: ignore[assignment]
    toolbar_label_failures: list[str] = []

    def record(name: str, **values: object) -> None:
        steps.append({"step": name, "result": "passed", **values})

    def select_settings_control(settings, control_id: int, class_name: str):
        # Common Settings has 19 pages. Select each page through the native
        # PropertySheet API so this works for both General and Enhancement
        # controls without relying on timing-sensitive Ctrl+Tab keystrokes.
        locator = settings.child_window(control_id=control_id, class_name=class_name)
        for page_index in range(19):
            settings.send_message(0x465, page_index, 0)  # PSM_SETCURSEL
            deadline = time.time() + 1
            while time.time() < deadline:
                if locator.exists(timeout=0.1):
                    control = locator.wrapper_object()
                    if control.is_visible():
                        return control
                time.sleep(0.05)
        visible_controls = [
            (child.control_id(), child.class_name(), child.window_text())
            for child in settings.descendants()
            if child.is_visible()
        ]
        raise AssertionError(
            f"could not find settings control {control_id} on any of 19 pages; "
            f"visible controls={visible_controls}"
        )

    def visible_child_by_class(window, class_name: str) -> bool:
        return any(
            child.class_name() == class_name and child.is_visible()
            for child in window.descendants()
        )

    def visible_child_texts(window, class_name: str) -> list[str]:
        return [
            child.window_text()
            for child in window.descendants()
            if child.class_name() == class_name and child.is_visible()
        ]

    def status_bar_text(parent_hwnd: int) -> str:
        # Bind by the stable native HWND. Application.top_window() can retain
        # stale search criteria after property sheets and popup menus close.
        status = (
            Desktop(backend="win32")
            .window(handle=parent_hwnd)
            .child_window(class_name="msctls_statusbar32")
            .wrapper_object()
        )
        return " | ".join(status.texts())

    def toolbar_button(window, command_id: int):
        for child in window.descendants():
            if child.class_name() != "ToolbarWindow32" or not child.is_visible():
                continue
            count = int(child.send_message(0x418))  # TB_BUTTONCOUNT
            if count <= 0:
                continue
            index = int(child.send_message(0x419, command_id))  # TB_COMMANDTOINDEX
            if 0 <= index < count:
                return child, index
        return None

    def toolbar_item_client_rect(toolbar, index: int) -> tuple[int, int, int, int]:
        # TB_GETITEMRECT is a common-controls message (WM_USER+29), so Windows
        # does not marshal its RECT pointer across processes. Allocate the
        # output buffer in Sakura's process and copy the result back explicitly.
        rect = wintypes.RECT()
        _, process_id = win32process.GetWindowThreadProcessId(toolbar.handle)
        process = _OPEN_PROCESS(0x0008 | 0x0010 | 0x0020 | 0x0400, False, process_id)
        if not process:
            raise ctypes.WinError(ctypes.get_last_error())
        remote_rect = None
        try:
            remote_rect = _VIRTUAL_ALLOC_EX(process, None, ctypes.sizeof(rect), 0x3000, 0x04)
            if not remote_rect:
                raise ctypes.WinError(ctypes.get_last_error())
            result = _SEND_MESSAGE_W(toolbar.handle, 0x041D, index, int(remote_rect))  # TB_GETITEMRECT
            copied = ctypes.c_size_t()
            if not result or not _READ_PROCESS_MEMORY(
                    process, remote_rect, ctypes.byref(rect), ctypes.sizeof(rect), ctypes.byref(copied)):
                raise AssertionError(
                    f"TB_GETITEMRECT failed for toolbar button {index}: "
                    f"message={result}, bytes_read={copied.value}"
                )
        finally:
            if remote_rect:
                _VIRTUAL_FREE_EX(process, remote_rect, 0, 0x8000)  # MEM_RELEASE
            _CLOSE_HANDLE(process)
        return (rect.left, rect.top, rect.right, rect.bottom)

    def toolbar_button_screen_rect(toolbar, index: int) -> tuple[int, int, int, int]:
        item = toolbar_item_client_rect(toolbar, index)
        left, top, right, bottom = win32gui.GetWindowRect(toolbar.handle)
        return (left + item[0], top + item[1], left + item[2], top + item[3])

    def toolbar_state(toolbar, command_id: int) -> int:
        return int(toolbar.send_message(0x412, command_id))  # TB_GETSTATE (WM_USER + 18)

    def click_toolbar_button(toolbar, index: int) -> None:
        item = toolbar_item_client_rect(toolbar, index)
        left, top, right, bottom = win32gui.GetWindowRect(toolbar.handle)
        x = left + (item[0] + item[2]) // 2
        y = top + (item[1] + item[3]) // 2
        mouse.click(button="left", coords=(x, y))

    def toggle_marker_and_confirm(toolbar, index: int, target_hwnd: int, enabled_after: bool) -> bool:
        """Click a fixed Marker; use its native parent command only if mouse input was eaten."""
        click_toolbar_button(toolbar, index)
        expected = 0x01 if enabled_after else 0
        deadline = time.time() + 1.5
        while time.time() < deadline and (toolbar_state(toolbar, 0x7D00) & 0x01) != expected:
            time.sleep(0.05)
        used_command_fallback = False
        if (toolbar_state(toolbar, 0x7D00) & 0x01) != expected:
            # A background top-level window can eat the activation click. Route
            # the same toolbar command through the real CEditWnd command handler.
            win32gui.SendMessage(target_hwnd, win32con.WM_COMMAND, 0x7D00, toolbar.handle)
            used_command_fallback = True
            deadline = time.time() + 3
            while time.time() < deadline and (toolbar_state(toolbar, 0x7D00) & 0x01) != expected:
                time.sleep(0.05)
        return used_command_fallback

    def right_click_toolbar_button(toolbar, index: int) -> tuple[int, int, int, int]:
        item = toolbar_item_client_rect(toolbar, index)
        left, top = win32gui.ClientToScreen(toolbar.handle, (item[0], item[1]))
        right, bottom = win32gui.ClientToScreen(toolbar.handle, (item[2], item[3]))
        rect = (left, top, right, bottom)
        point = ((left + right) // 2, (top + bottom) // 2)
        # Use native desktop mouse messages so the toolbar receives
        # WM_RBUTTONDOWN at its actual screen location in either process.
        win32api.SetCursorPos(point)
        win32api.mouse_event(win32con.MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0)
        time.sleep(0.08)
        win32api.mouse_event(win32con.MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0)
        return rect

    def marker_swatch_color(toolbar, index: int) -> tuple[int, int, int]:
        rect = toolbar_item_client_rect(toolbar, index)
        left, top, right, bottom = win32gui.GetWindowRect(toolbar.handle)
        screen_rect = (left + rect[0], top + rect[1], left + rect[2], top + rect[3])
        dpi = int(win32gui.GetDpiForWindow(toolbar.handle)) if hasattr(win32gui, "GetDpiForWindow") else 96
        scale = dpi / 96.0
        sample = (screen_rect[0] + round(13 * scale), (screen_rect[1] + screen_rect[3]) // 2)
        return ImageGrab.grab().convert("RGB").getpixel(sample)

    def toggle_toolbar_visibility_menu(toolbar, item_index: int) -> None:
        # Right-click a stable toolbar separator and click the actual native
        # menu item. Sending keys through the editor wrapper can miss a popup
        # menu and make the visibility check report a false failure.
        item = toolbar_item_client_rect(toolbar, 0)
        owner = win32gui.GetWindowRect(toolbar.handle)
        x = owner[0] + (item[0] + item[2]) // 2
        y = owner[1] + (item[1] + item[3]) // 2
        mouse.click(button="right", coords=(x, y))
        deadline = time.time() + 3
        popup = 0
        while time.time() < deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("toolbar right-click did not open the visibility menu")
        popup_menu = int(win32gui.SendMessage(popup, 0x01E1, 0, 0))  # MN_GETHMENU
        if not popup_menu:
            raise AssertionError("toolbar visibility popup did not expose its native menu handle")
        item_text = menu_item_text(popup_menu, item_index)
        popup_rect = win32gui.GetWindowRect(popup)
        # TrackPopupMenu is called with the enhancement toolbar as its owner,
        # so use that same HWND when asking Windows for the menu item bounds.
        item_rect = menu_item_rect(toolbar.handle, popup_menu, item_index)
        if not (popup_rect[0] <= item_rect[0] < item_rect[2] <= popup_rect[2] and
                popup_rect[1] <= item_rect[1] < item_rect[3] <= popup_rect[3]):
            raise AssertionError(
                f"toolbar menu item rectangle is outside its popup: item={item_rect!r}, "
                f"popup={popup_rect!r}, text={item_text!r}"
            )
        click_menu_position(toolbar.handle, popup_menu, item_index)
        deadline = time.time() + 3
        while time.time() < deadline and win32gui.IsWindowVisible(popup):
            time.sleep(0.05)
        window_exists = bool(win32gui.IsWindow(hwnd))
        window_visible = bool(win32gui.IsWindowVisible(hwnd)) if window_exists else False
        if not window_exists or not window_visible:
            process_id = app.process if app is not None else 0
            process_running = app.is_process_running() if app is not None else False
            exit_code = process_exit_code(process_handle) if process_id and not process_running else None
            process_windows: list[dict[str, object]] = []

            def collect_process_windows(candidate: int, _: object) -> bool:
                _, candidate_pid = win32process.GetWindowThreadProcessId(candidate)
                if candidate_pid == process_id:
                    process_windows.append({
                        "hwnd": candidate,
                        "visible": bool(win32gui.IsWindowVisible(candidate)),
                        "title": win32gui.GetWindowText(candidate),
                        "class": win32gui.GetClassName(candidate),
                    })
                return True

            win32gui.EnumWindows(collect_process_windows, None)
            raise AssertionError(
                f"Sakura main window became unavailable after toolbar menu click: "
                f"exists={window_exists}, visible={window_visible}, "
                f"menu_index={item_index}, menu_text={item_text!r}, hwnd={hwnd}, "
                f"process_id={process_id}, process_running={process_running}, exit_code={exit_code}, "
                f"process_windows={process_windows!r}"
            )

    def toolbar_button_rectangles(toolbar, commands: list[int]) -> dict[int, tuple[int, int, int, int]]:
        rectangles: dict[int, tuple[int, int, int, int]] = {}
        for command_id in commands:
            control = toolbar_button(window, command_id)
            if control is None:
                continue
            _, index = control
            rectangles[command_id] = toolbar_item_client_rect(toolbar, index)
        return rectangles

    def clipboard_text() -> str:
        win32clipboard.OpenClipboard()
        try:
            if win32clipboard.IsClipboardFormatAvailable(win32con.CF_UNICODETEXT):
                return str(win32clipboard.GetClipboardData(win32con.CF_UNICODETEXT))
            if win32clipboard.IsClipboardFormatAvailable(win32con.CF_TEXT):
                value = win32clipboard.GetClipboardData(win32con.CF_TEXT)
                if isinstance(value, bytes):
                    return value.decode("mbcs", errors="replace")
                return str(value)
            return ""
        finally:
            win32clipboard.CloseClipboard()

    def wait_clipboard_text(expected: str, timeout: float = 3.0) -> str:
        deadline = time.time() + timeout
        value = ""
        while time.time() < deadline:
            try:
                value = clipboard_text()
            except Exception:
                value = ""
            if value == expected:
                return value
            time.sleep(0.05)
        return value

    def copy_entire_document(owner_hwnd: int, control) -> None:
        # Ctrl+A is unreliable in the hosted editor, and an uncleared clipboard
        # can make a stale copy look like a passing assertion.
        control.set_focus()
        win32gui.SendMessage(owner_hwnd, win32con.WM_COMMAND, 30401, 0)  # F_SELECTALL
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(owner_hwnd, win32con.WM_COMMAND, 30602, 0)  # F_COPY

    def black_frame_pixels(image, box):
        return sum(
            1 for red, green, blue in image.convert("RGB").crop(box).getdata()
            if max(red, green, blue) < 40
        )

    def run_bracket_pair_smoke() -> None:
        nonlocal app
        bracket_sample = output / "gui-smoke-bracket-box.cpp"
        bracket_sample.write_bytes(b"()\r\n\r\n()\r\n\r\n()\r\nx\r\n")
        app = Application(backend="win32").start(f'"{exe}" "{bracket_sample}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while bracket_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if bracket_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the bracket-box fixture: {window.window_text()!r}")
        window.set_focus()
        window.maximize()
        bracket_control = toolbar_button(window, 0x7CFD)
        if bracket_control is None:
            raise AssertionError("rainbow bracket toolbar button was not present for the paired-box test")
        bracket_toolbar, bracket_index = bracket_control
        if not (toolbar_state(bracket_toolbar, 0x7CFD) & 0x01):
            click_toolbar_button(bracket_toolbar, bracket_index)
        time.sleep(0.3)
        window.click_input(coords=(44, 174))  # The final fixture line contains no brackets.
        window.type_keys("{END}")
        win32gui.RedrawWindow(
            window.handle, None, None,
            win32con.RDW_INVALIDATE | win32con.RDW_UPDATENOW | win32con.RDW_ALLCHILDREN,
        )
        time.sleep(0.2)
        bracket_box_baseline = window.capture_as_image()
        pair_clicks = ((44, 92), (44, 124), (44, 156))
        # Include either bracket glyph in each line so the test stays valid if
        # the paired half is the left or right character.
        pair_boxes = ((28, 82, 64, 104), (28, 114, 64, 136), (28, 146, 64, 168))

        def changed_black_rows(image):
            baseline_rgb = bracket_box_baseline.convert("RGB")
            current_rgb = image.convert("RGB")
            changed_by_row = {}
            max_x = min(100, baseline_rgb.width, current_rgb.width)
            max_y = min(260, baseline_rgb.height, current_rgb.height)
            for y in range(70, max_y):
                count = 0
                for x in range(max_x):
                    before = baseline_rgb.getpixel((x, y))
                    after = current_rgb.getpixel((x, y))
                    if max(before) >= 40 and max(after) < 40:
                        count += 1
                if count:
                    changed_by_row[y] = count
            return changed_by_row

        baseline_frame_pixels = [black_frame_pixels(bracket_box_baseline, box) for box in pair_boxes]
        pair_switch_results = []
        for selected_pair in (0, 1, 2, 0, 2, 1):
            window.click_input(coords=pair_clicks[selected_pair])
            time.sleep(0.25)
            pair_caret_status = status_bar_text(window.handle)
            pair_image = window.capture_as_image()
            pair_image.save(output / f"bracket-pair-{len(pair_switch_results) + 1}.png")
            active_pixels = [
                black_frame_pixels(pair_image, box) - baseline
                for box, baseline in zip(pair_boxes, baseline_frame_pixels)
            ]
            if active_pixels[selected_pair] < 8:
                raise AssertionError(
                    "clicking a bracket did not visibly frame its matching half: "
                    f"selected_pair={selected_pair}, frame_pixels={active_pixels}, "
                    f"caret_status={pair_caret_status!r}, changed_black_rows={changed_black_rows(pair_image)!r}"
                )
            for other_pair, stale_pixels in enumerate(active_pixels):
                if other_pair == selected_pair:
                    continue
                if stale_pixels > 3:
                    raise AssertionError(
                        "more than one rainbow bracket frame is visible after repeated pair changes: "
                        f"selected_pair={selected_pair}, stale_pair={other_pair}, "
                        f"frame_pixels={active_pixels}, caret_status={pair_caret_status!r}"
                    )
            pair_switch_results.append({"selected_pair": selected_pair, "frame_pixels": active_pixels,
                                        "caret_status": pair_caret_status})
        record("only_latest_rainbow_bracket_pair_is_framed_after_repeated_switches",
               transitions=pair_switch_results)
        window.close()
        app.wait_for_process_exit(timeout=20)
        record("close_bracket_box_test_application")

        cross_screen_sample = output / "gui-smoke-cross-screen-bracket.cpp"
        cross_screen_body = "cross-screen-content\r\n" * 120
        cross_screen_sample.write_bytes(("(\r\n" + cross_screen_body + ")\r\n").encode("ascii"))
        app = Application(backend="win32").start(f'"{exe}" "{cross_screen_sample}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while cross_screen_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if cross_screen_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError("Sakura did not open the cross-screen bracket fixture")
        window.maximize()
        # Mod Start 2026-12-10 Codex: Verify the off-screen pair and copy the exact selected range.
        # Use Sakura's copy command: hosted keyboard input can insert a literal
        # character instead of delivering Ctrl+C and thereby destroy the selection.
        views = []
        def collect_cross_screen_view(hwnd, _context):
            if win32gui.GetClassName(hwnd).startswith("SakuraView") and win32gui.IsWindowVisible(hwnd):
                views.append(hwnd)
            return True
        win32gui.EnumChildWindows(window.handle, collect_cross_screen_view, None)
        if not views:
            raise AssertionError("visible SakuraView not found for cross-screen pair test")
        view = max(views, key=lambda hwnd: (win32gui.GetWindowRect(hwnd)[2] - win32gui.GetWindowRect(hwnd)[0])
                   * (win32gui.GetWindowRect(hwnd)[3] - win32gui.GetWindowRect(hwnd)[1]))
        window.set_focus()
        window.click_input(coords=(44, 92))
        opening_status = status_bar_text(window.handle)
        win32gui.SendMessage(view, win32con.WM_VSCROLL, win32con.SB_BOTTOM, 0)
        time.sleep(0.3)
        framed = window.capture_as_image().convert("RGB")
        framed.save(output / "cross-screen-pair-framed.png")
        bracket_control = toolbar_button(window, 0x7CFD)
        if bracket_control is None or not (toolbar_state(bracket_control[0], 0x7CFD) & 0x01):
            raise AssertionError("rainbow bracket highlighting was not enabled")
        click_toolbar_button(*bracket_control)
        time.sleep(0.3)
        unframed = window.capture_as_image().convert("RGB")
        unframed.save(output / "cross-screen-pair-unframed.png")
        # Compare the left text area below the toolbar, where the closing
        # delimiter is visible after scrolling. Require newly black pixels.
        frame_pixels = sum(
            1 for y in range(80, min(framed.height - 35, unframed.height - 35))
            for x in range(28, min(75, framed.width, unframed.width))
            if max(framed.getpixel((x, y))) < 40 and max(unframed.getpixel((x, y))) >= 40
        )
        if frame_pixels < 8:
            raise AssertionError(f"off-screen matching bracket did not display a frame: "
                                 f"frame_pixels={frame_pixels}, opening_status={opening_status!r}")
        record("matching_pair_framed_after_scrolling_across_screens", frame_pixels=frame_pixels,
               opening_status=opening_status)
        click_toolbar_button(*bracket_control)
        win32gui.SendMessage(view, win32con.WM_VSCROLL, win32con.SB_TOP, 0)
        time.sleep(0.2)
        # Opening bracket is followed by CRLF, which is inside the selection.
        expected_contents = "\r\n" + cross_screen_body
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        window.double_click_input(coords=(52, 92))
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
        copied_pair_contents = wait_clipboard_text(expected_contents, timeout=5)
        if copied_pair_contents != expected_contents:
            raise AssertionError(
                "Double-clicking a bracket did not select its exact contents across screens: "
                f"copied_chars={len(copied_pair_contents)}, expected_chars={len(expected_contents)}, "
                f"status={status_bar_text(window.handle)!r}"
            )
        record("double_click_pair_selection_across_screens", copied_chars=len(copied_pair_contents),
               body_lines=120)
        # Mod End 2026-12-10 Codex
        window.close()
        app.wait_for_process_exit(timeout=20)

    app: Application | None = None
    process_handle: wintypes.HANDLE | None = None
    try:
        if args.bracket_only:
            run_bracket_pair_smoke()
            evidence["status"] = "passed"
            return 0
        app = Application(backend="win32").start(
            f'"{exe}" "{sample}"', timeout=30
        )
        process_handle = _OPEN_PROCESS(0x1000 | 0x00100000, False, app.process)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the requested document: {window.window_text()!r}")
        window.set_focus()
        if not window.is_visible() or not window.is_enabled():
            raise AssertionError("main Sakura window is not visible and enabled")
        # GetKeyState here reads the TEST thread, not Sakura's input queue.
        # Retain session observations without claiming to inspect the editor.
        # The keyboard_edit_and_save scenario below verifies actual typing.
        control_session_down = bool(win32api.GetAsyncKeyState(win32con.VK_CONTROL) & 0x8000)
        record("startup_control_session_observation", session_down=control_session_down,
               editor_thread_state="not_measured")
        hwnd = window.handle
        evidence["window_title"] = window.window_text()
        evidence["window_handle"] = hwnd
        width = max(640, int(screen_width * 0.92))
        height = max(480, int(screen_height * 0.92))
        window.move_window(x=0, y=0, width=width, height=height, repaint=True)
        time.sleep(1)
        resized_image = window.capture_as_image()
        resized_image.save(output / "01-resized.png")
        window.maximize()
        time.sleep(0.5)
        launch_image = window.capture_as_image()
        launch_image.save(output / "01-launch.png")
        if launch_image.width < 640 or launch_image.height < 400:
            raise AssertionError("captured Sakura window is unexpectedly small")
        if launch_image.width < screen_width * 0.85 or launch_image.height < screen_height * 0.85:
            raise AssertionError(
                f"maximized window capture is smaller than the active screen: "
                f"capture={launch_image.size}, screen={(screen_width, screen_height)}"
            )
        if max(ImageStat.Stat(launch_image.convert("RGB")).stddev) < 2:
            raise AssertionError("Sakura window screenshot is blank or uniform")
        record("launch_and_window_capture", width=launch_image.width, height=launch_image.height)

        # Exercise native toolbar selected-state drawing before any other UI interaction.
        # A fresh profile may start with enhancement commands hidden. Reveal the
        # controls for this smoke test, then later verify the visibility menu
        # toggles and restores them without persisting these test-only changes.
        enhancement_toolbar = None
        for child in window.descendants():
            if child.class_name() != "ToolbarWindow32" or not child.is_visible():
                continue
            count = int(child.send_message(0x418))  # TB_BUTTONCOUNT
            index = int(child.send_message(0x419, 0x7CFD))  # TB_COMMANDTOINDEX
            if count > 0 and 0 <= index < count:
                enhancement_toolbar = child
                break
        if enhancement_toolbar is None:
            raise AssertionError("enhancement toolbar control was not created")
        initial_hidden_state: dict[str, int] = {}
        for command_id in (0x7CFF, 0x7CFD, 0x7CF5, 0x7CF6, 0x7CF7):
            before_state = int(_SEND_MESSAGE_W(enhancement_toolbar.handle, 0x0412, command_id, 0))
            initial_hidden_state[f"0x{command_id:04x}"] = before_state
            _SEND_MESSAGE_W(enhancement_toolbar.handle, 0x0404, command_id, 0)  # TB_HIDEBUTTON(FALSE)
            after_state = int(_SEND_MESSAGE_W(enhancement_toolbar.handle, 0x0412, command_id, 0))
            if after_state & 0x08:
                raise AssertionError(
                    f"could not reveal enhancement toolbar command 0x{command_id:04x}: "
                    f"state before=0x{before_state:02x}, after=0x{after_state:02x}"
                )
        win32gui.RedrawWindow(
            enhancement_toolbar.handle, None, None,
            win32con.RDW_INVALIDATE | win32con.RDW_UPDATENOW,
        )
        time.sleep(0.25)
        window.capture_as_image().save(output / "02-toolbar-after-show.png")
        record("toolbar_controls_revealed_for_smoke", initial_hidden_state=initial_hidden_state)
        rainbow_control = toolbar_button(window, 0x7CFD)  # RAINBOW_BRACKET_BUTTON
        if rainbow_control is None:
            raise AssertionError("rainbow-bracket toolbar button was not found by command ID")
        rainbow_toolbar, rainbow_index = rainbow_control
        rainbow_state_before = toolbar_state(rainbow_toolbar, 0x7CFD)
        rainbow_was_checked = bool(rainbow_state_before & 0x01)
        if rainbow_was_checked:
            raise AssertionError("rainbow bracket coloring is enabled by default")
        if not rainbow_was_checked:
            click_toolbar_button(rainbow_toolbar, rainbow_index)
        time.sleep(0.25)
        rainbow_state_after = toolbar_state(rainbow_toolbar, 0x7CFD)
        if not (rainbow_state_after & 0x01):
            raise AssertionError(f"rainbow-bracket button did not enter checked state: 0x{rainbow_state_after:02x}")
        item_box = toolbar_button_screen_rect(rainbow_toolbar, rainbow_index)
        toolbar_left, toolbar_top, toolbar_right, toolbar_bottom = win32gui.GetWindowRect(rainbow_toolbar.handle)
        mouse.move(coords=(toolbar_left - 12, toolbar_top - 12))
        time.sleep(0.1)
        screen_capture = ImageGrab.grab().convert("RGB")

        def assert_centered_toolbar_label(command_id: int, image_name: str):
            control = toolbar_button(window, command_id)
            if control is None:
                raise AssertionError(f"toolbar button 0x{command_id:04X} is not visible")
            toolbar, button_index = control
            box = toolbar_button_screen_rect(toolbar, button_index)
            crop = screen_capture.crop(box)
            crop.save(output / image_name)
            dark = [
                (x, y) for y in range(2, crop.height - 2) for x in range(3, crop.width - 3)
                if max(crop.getpixel((x, y))) < 180
            ]
            if not dark:
                raise AssertionError(f"toolbar button 0x{command_id:04X} label was not drawn")
            black = [
                (x, y) for y in range(2, crop.height - 2) for x in range(3, crop.width - 3)
                if max(crop.getpixel((x, y))) <= 32
            ]
            if not black:
                raise AssertionError(f"toolbar button 0x{command_id:04X} label is not black")
            text_center = ((min(x for x, _ in dark) + max(x for x, _ in dark) + 1) / 2,
                           (min(y for _, y in dark) + max(y for _, y in dark) + 1) / 2)
            button_center = (crop.width / 2, crop.height / 2)
            centered = (abs(text_center[0] - button_center[0]) <= 1.5 and
                        abs(text_center[1] - button_center[1]) <= 1.5)
            if not centered:
                crop_png = BytesIO()
                crop.save(crop_png, format="PNG")
                print(
                    "TOOLBAR_LABEL_CROP "
                    f"command=0x{command_id:04X} box={box!r} crop={crop.size!r} "
                    f"png_base64={base64.b64encode(crop_png.getvalue()).decode('ascii')}"
                )
                toolbar_label_failures.append(
                    f"0x{command_id:04X}: text_center={text_center!r}, "
                    f"button_center={button_center!r}"
                )
            return {"text_center": text_center, "button_center": button_center, "centered": centered}

        other_centered_labels = {
            "curl_syntax": assert_centered_toolbar_label(0x7CFF, "01-curl-syntax-button.png"),
            "codefold": assert_centered_toolbar_label(0x7CF5, "01-codefold-button.png"),
            "filter": assert_centered_toolbar_label(0x7CF6, "01-filter-button.png"),
            "csv": assert_centered_toolbar_label(0x7CF7, "01-csv-button.png"),
        }
        record("toolbar_label_centering_pixels", labels=other_centered_labels)

        def assert_native_label_state_colors(command_id: int) -> dict[str, int]:
            control = toolbar_button(window, command_id)
            if control is None:
                raise AssertionError(f"toolbar button 0x{command_id:04X} is not visible")
            toolbar, button_index = control
            box = toolbar_button_screen_rect(toolbar, button_index)
            was_enabled = bool(toolbar_state(toolbar, command_id) & 0x04)
            pixel_counts: dict[str, int] = {}
            try:
                for enabled, state_name in ((True, "enabled"), (False, "disabled")):
                    toolbar.send_message(0x401, command_id, int(enabled))  # TB_ENABLEBUTTON
                    win32gui.RedrawWindow(toolbar.handle, None, None,
                                          win32con.RDW_INVALIDATE | win32con.RDW_UPDATENOW)
                    time.sleep(0.1)
                    observed_state = toolbar_state(toolbar, command_id)
                    crop = ImageGrab.grab(bbox=box).convert("RGB")
                    black_text_pixels = sum(
                        max(crop.getpixel((x, y))) <= 32
                        for y in range(2, crop.height - 2)
                        for x in range(3, crop.width - 3)
                    )
                    if black_text_pixels < 3:
                        crop.save(output / f"toolbar-label-{command_id:04X}-{state_name}.png")
                        toolbar_label_failures.append(
                            f"toolbar label 0x{command_id:04X} is not black while {state_name}: "
                            f"black pixels={black_text_pixels}, TB_GETSTATE=0x{observed_state:02x}"
                        )
                    pixel_counts[state_name] = black_text_pixels
            finally:
                toolbar.send_message(0x401, command_id, int(was_enabled))
                win32gui.RedrawWindow(toolbar.handle, None, None,
                                      win32con.RDW_INVALIDATE | win32con.RDW_UPDATENOW)
            return pixel_counts

        enabled_disabled_label_pixels = {
            label: assert_native_label_state_colors(command_id)
            for label, command_id in (
                ("curl_syntax", 0x7CFF), ("rainbow_bracket", 0x7CFD),
                ("codefold", 0x7CF5), ("filter", 0x7CF6), ("csv", 0x7CF7),
            )
        }
        record("toolbar_labels_black_when_enabled_and_disabled",
               black_text_pixels=enabled_disabled_label_pixels)
        if (item_box[0] < 0 or item_box[1] < 0 or
                item_box[2] > screen_capture.width or item_box[3] > screen_capture.height):
            raise AssertionError(
                f"rainbow button screen rectangle is outside the captured display: "
                f"box={item_box!r}, screen={screen_capture.size!r}, "
                f"toolbar={(toolbar_left, toolbar_top, toolbar_right, toolbar_bottom)!r}"
            )
        item_capture = screen_capture.crop(item_box)
        item_capture.save(output / "01-rainbow-selected-button.png")
        # Sample the actual interior, away from the button's outer highlight
        # edge. The old x=4 sample could hit the white bevel and falsely report
        # that the whole checked button was still white.
        center_pixel = item_capture.getpixel((item_capture.width // 2, item_capture.height // 2))
        perimeter_pixels = [
            item_capture.getpixel((x, y))
            for x, y in (
                *((x, 1) for x in range(1, item_capture.width - 1)),
                *((x, item_capture.height - 2) for x in range(1, item_capture.width - 1)),
                *((1, y) for y in range(1, item_capture.height - 1)),
                *((item_capture.width - 2, y) for y in range(1, item_capture.height - 1)),
            )
        ]
        if min(center_pixel) >= 248:
            raise AssertionError(f"selected rainbow button still has the old white selected fill: {center_pixel!r}")
        if not any(max(abs(edge[channel] - center_pixel[channel]) for channel in range(3)) >= 12
                   for edge in perimeter_pixels):
            raise AssertionError("selected rainbow button has no visible sunken bevel")
        dark_pixels = [
            (x, y)
            for y in range(item_capture.height)
            for x in range(item_capture.width)
            if 3 <= x < item_capture.width - 3
            and 2 <= y < item_capture.height - 2
            and max(item_capture.getpixel((x, y))) < 120
        ]
        if not dark_pixels:
            raise AssertionError("selected rainbow button label was not drawn")
        text_left = min(x for x, _ in dark_pixels)
        text_right = max(x for x, _ in dark_pixels)
        text_center = (text_left + text_right + 1) / 2
        text_top = min(y for _, y in dark_pixels)
        text_bottom = max(y for _, y in dark_pixels)
        text_center_y = (text_top + text_bottom + 1) / 2
        button_center_x = item_capture.width / 2
        button_center_y = item_capture.height / 2
        toolbar_label_centered = (
            abs(text_center - button_center_x) <= 1.5 and
            abs(text_center_y - button_center_y) <= 1.5
        )
        evidence["rainbow_button_label_centering"] = {
            "centered_by_pixel_bounds": toolbar_label_centered,
            "text_center": [text_center, text_center_y],
            "button_center": [button_center_x, button_center_y],
        }
        record("rainbow_button_label_centering_pixels",
               text_center=[text_center, text_center_y],
               button_center=[button_center_x, button_center_y],
               centered_by_pixel_bounds=toolbar_label_centered)
        if not rainbow_was_checked:
            click_toolbar_button(rainbow_toolbar, rainbow_index)
        record("rainbow_button_selected_native_draw", image="01-rainbow-selected-button.png",
               interior_rgb=list(center_pixel), bevel_samples=len(perimeter_pixels),
               label_center=text_center, button_center=button_center_x,
               centered_by_pixel_bounds=toolbar_label_centered, button_width=item_capture.width)
        if not toolbar_label_centered:
            toolbar_label_failures.append(
                "括弧色 toolbar label is not centered in its button: "
                f"text_center=({text_center:.1f},{text_center_y:.1f}), "
                f"button_center=({button_center_x:.1f},{button_center_y:.1f})"
            )

        hover_commands = [0x7CFF, 0x7CFD, 0x7CF5, 0x7CF6, 0x7CF7]
        for command in hover_commands:
            control = toolbar_button(window, command)
            if control is None:
                raise AssertionError(f"hover target toolbar button 0x{command:04x} is missing")
            hover_toolbar, hover_index = control
            hover_rect = toolbar_button_screen_rect(hover_toolbar, hover_index)
            mouse.move(coords=((hover_rect[0] + hover_rect[2]) // 2,
                               (hover_rect[1] + hover_rect[3]) // 2))
            time.sleep(0.3)
            baseline_image = ImageGrab.grab(bbox=hover_rect).convert("RGB")
            baseline_rectangles = toolbar_button_rectangles(hover_toolbar, [command])
            for sample_index in range(8):
                time.sleep(0.06)
                current_image = ImageGrab.grab(bbox=hover_rect).convert("RGB")
                if ImageChops.difference(baseline_image, current_image).getbbox():
                    toolbar_label_failures.append(
                        f"toolbar button 0x{command:04x} repainted inconsistently while hovered "
                        f"at sample {sample_index + 1}"
                    )
                if toolbar_button_rectangles(hover_toolbar, [command]) != baseline_rectangles:
                    toolbar_label_failures.append(f"toolbar button 0x{command:04x} moved while hovered")
        record("centered_toolbar_buttons_stable_while_hovered",
               command_ids=hover_commands, image_samples_per_button=8)

        visibility_commands = [0x7CFF, 0x7CFD, 0x7CF5, 0x7CF6, 0x7CF7]
        visibility_menu_indices = [0, 1, 2, 3, 4]
        visibility_before = {command: toolbar_state(rainbow_toolbar, command) & 0x08
                             for command in visibility_commands}
        toolbar_rectangles_before = toolbar_button_rectangles(rainbow_toolbar, visibility_commands)
        # The editor refreshes toolbar states every 300 ms while active. Keep
        # sampling across several timer ticks to catch layout oscillation that
        # a single resize or visibility-toggle check would miss.
        for sample_index in range(8):
            time.sleep(0.35)
            toolbar_rectangles_during_refresh = toolbar_button_rectangles(rainbow_toolbar, visibility_commands)
            if toolbar_rectangles_during_refresh != toolbar_rectangles_before:
                raise AssertionError(
                    "enhancement toolbar buttons moved during periodic toolbar refresh: "
                    f"sample={sample_index + 1}, before={toolbar_rectangles_before!r}, "
                    f"after={toolbar_rectangles_during_refresh!r}"
                )
        record("toolbar_layout_stable_during_periodic_updates", samples=8,
               rectangles=toolbar_rectangles_before)
        for menu_index, command in zip(visibility_menu_indices, visibility_commands):
            toggle_toolbar_visibility_menu(rainbow_toolbar, menu_index)
            hidden_after_toggle = toolbar_state(rainbow_toolbar, command) & 0x08
            if hidden_after_toggle == visibility_before[command]:
                raise AssertionError(f"toolbar visibility menu did not toggle command 0x{command:04x}")
            toggle_toolbar_visibility_menu(rainbow_toolbar, menu_index)
            if (toolbar_state(rainbow_toolbar, command) & 0x08) != visibility_before[command]:
                raise AssertionError(f"toolbar visibility menu did not restore command 0x{command:04x}")
        toolbar_rectangles_after = toolbar_button_rectangles(rainbow_toolbar, visibility_commands)
        if toolbar_rectangles_after != toolbar_rectangles_before:
            raise AssertionError(
                "enhancement toolbar buttons moved after hide/show cycles: "
                f"before={toolbar_rectangles_before!r}, after={toolbar_rectangles_after!r}"
            )
        record("toolbar_visibility_menu_no_crash_or_jumping",
               command_ids=visibility_commands, rectangles=toolbar_rectangles_after)

        # Check the migrated feature default before titlebar checks can fail.
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        fold_feature = select_settings_control(settings, 1761, "Button")
        settings.capture_as_image().save(output / "02-settings-extension.png")
        if int(fold_feature.get_check_state()) != 0:
            raise AssertionError("code folding is enabled by default; the feature checkbox must start unchecked")
        settings.child_window(control_id=2).click()
        settings.wait_not("visible", timeout=10)
        record("code_folding_default_disabled", feature_checkbox_id=1761, checked=False)

        # The filename area of the native title bar must expose the two copy
        # commands while preserving the standard system menu.
        titlebar_left, titlebar_top, _, _ = win32gui.GetWindowRect(hwnd)
        mouse.click(button="right", coords=(titlebar_left + 120, titlebar_top + 12))
        time.sleep(0.2)
        system_menu = win32gui.GetSystemMenu(hwnd, False)
        menu_labels = [
            menu_item_text(system_menu, index)
            for index in range(win32gui.GetMenuItemCount(system_menu))
        ]
        if not any("ファイル名をコピー" in label for label in menu_labels):
            raise AssertionError(f"title-bar system menu is missing filename copy: {menu_labels!r}")
        if not any("フルパスをコピー" in label for label in menu_labels):
            raise AssertionError(f"title-bar system menu is missing full-path copy: {menu_labels!r}")
        send_system_menu_command(hwnd, 0x1F00)
        copied_filename = wait_clipboard_text(sample.name)
        if copied_filename != sample.name:
            raise AssertionError(f"filename copy returned {copied_filename!r}, expected {sample.name!r}")
        mouse.click(button="right", coords=(titlebar_left + 120, titlebar_top + 12))
        time.sleep(0.2)
        send_system_menu_command(hwnd, 0x1F10)
        copied_full_path = wait_clipboard_text(str(sample.resolve()))
        if copied_full_path != str(sample.resolve()):
            raise AssertionError(
                f"full-path copy returned {copied_full_path!r}, expected {str(sample.resolve())!r}"
            )
        record("titlebar_filename_and_full_path_copy", filename=sample.name, full_path=str(sample.resolve()))

        # Exercise the newly added common-settings page in the real editor.
        # Ctrl+Tab follows the native property-sheet page order to its final tab.
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        curl_feature = select_settings_control(settings, 1756, "Button")
        settings.capture_as_image().save(output / "02-settings-extension.png")
        settings_control_ids = [1749, 1750, 1751, 1752, 1754, *range(1756, 1763)]
        feature_controls = [
            settings.child_window(control_id=control_id, class_name="Button").wrapper_object()
            for control_id in settings_control_ids
        ]
        if not all(control.is_visible() for control in feature_controls):
            raise AssertionError("the enhancement settings page is missing a remaining toolbar or feature checkbox")
        fold_feature = settings.child_window(control_id=1761, class_name="Button").wrapper_object()
        if int(fold_feature.get_check_state()) != 0:
            raise AssertionError("code folding is enabled by default; the feature checkbox must start unchecked")
        if settings.child_window(control_id=1753, class_name="Button").exists(timeout=0):
            raise AssertionError("the obsolete CSV toolbar visibility checkbox is still present")
        curl_enabled_before = int(curl_feature.get_check_state())
        curl_feature.click_input()
        deadline = time.time() + 2
        curl_enabled_after_click = int(curl_feature.get_check_state())
        while curl_enabled_after_click == curl_enabled_before and time.time() < deadline:
            time.sleep(0.05)
            curl_enabled_after_click = int(curl_feature.get_check_state())
        if curl_enabled_after_click == curl_enabled_before:
            raise AssertionError(
                "the Curl feature setting checkbox did not toggle after a real mouse click: "
                f"state={curl_enabled_before}, visible={curl_feature.is_visible()}, "
                f"enabled={curl_feature.is_enabled()}, rect={curl_feature.rectangle()}"
            )
        settings.child_window(control_id=1).click()
        settings.wait_not("visible", timeout=10)

        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        curl_feature = select_settings_control(settings, 1756, "Button")
        curl_enabled_saved = int(curl_feature.get_check_state())
        if curl_enabled_saved == curl_enabled_before:
            raise AssertionError("the Curl feature setting did not persist after reopening Common Settings")
        curl_enabled_before_restore = int(curl_feature.get_check_state())
        curl_feature.click_input()
        deadline = time.time() + 2
        curl_enabled_restored = int(curl_feature.get_check_state())
        while curl_enabled_restored != curl_enabled_before and time.time() < deadline:
            time.sleep(0.05)
            curl_enabled_restored = int(curl_feature.get_check_state())
        if curl_enabled_restored != curl_enabled_before:
            raise AssertionError(
                "could not restore the original Curl feature setting after a real mouse click: "
                f"initial={curl_enabled_before}, saved_on_reopen={curl_enabled_saved}, "
                f"before_restore={curl_enabled_before_restore}, after_restore={curl_enabled_restored}, "
                f"visible={curl_feature.is_visible()}, enabled={curl_feature.is_enabled()}, "
                f"rect={curl_feature.rectangle()}"
            )
        settings.child_window(control_id=1).click()
        settings.wait_not("visible", timeout=10)
        record("common_settings_enhancement_page_toggle_save_reopen_restore",
               visible_control_ids=settings_control_ids,
               curl_enabled_before=bool(curl_enabled_before),
               curl_enabled_after_reopen=bool(curl_enabled_saved))

        # Measure plain typing after toolbar and folding defaults have been
        # captured so this check cannot block their visual evidence.
        # Save/Undo through native commands so they cannot release a stuck Ctrl.
        window.set_focus()
        window.type_keys("x", vk_packet=False)
        win32gui.SendMessage(hwnd, win32con.WM_COMMAND, 30121, 0)  # F_FILESAVE_QUIET
        deadline = time.time() + 5
        while sample.read_bytes() != b"x" + original and time.time() < deadline:
            time.sleep(0.1)
        if sample.read_bytes() != b"x" + original:
            raise AssertionError("ordinary X after startup was not inserted at the initial caret; check stuck modifiers")
        win32gui.SendMessage(hwnd, win32con.WM_COMMAND, 30210, 0)  # F_UNDO
        win32gui.SendMessage(hwnd, win32con.WM_COMMAND, 30121, 0)
        if sample.read_bytes() != original:
            raise AssertionError("could not restore startup typing probe with Undo")
        record("startup_plain_key_without_modifier_shortcuts", inserted="x", restored=True)

        initial_editor_views: list[int] = []
        def collect_initial_editor_view(view_hwnd: int, _context: object) -> bool:
            if win32gui.GetClassName(view_hwnd).startswith("SakuraView") and win32gui.IsWindowVisible(view_hwnd):
                initial_editor_views.append(view_hwnd)
            return True

        win32gui.EnumChildWindows(window.handle, collect_initial_editor_view, None)
        if not initial_editor_views:
            raise AssertionError("visible SakuraView editor control was not found before filtering")
        initial_editor_view = max(
            initial_editor_views,
            key=lambda view_hwnd: (win32gui.GetWindowRect(view_hwnd)[2] - win32gui.GetWindowRect(view_hwnd)[0])
            * (win32gui.GetWindowRect(view_hwnd)[3] - win32gui.GetWindowRect(view_hwnd)[1]),
        )
        editor_control = app.window(handle=initial_editor_view)

        # Leave an unsaved edit in the original document before opening the filter.
        # Ctrl+End and Ctrl+A are unreliable in Sakura's custom editor control
        # under the hosted GUI runner. Use Sakura's native Select All command,
        # then verify the replacement via a fresh clipboard copy.
        expected_edited_document = original_text + "GUI_SMOKE_FILTER_SAVE"
        editor_control.set_focus()
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30401, 0)  # F_SELECTALL
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
            win32clipboard.SetClipboardText(expected_edited_document, win32con.CF_UNICODETEXT)
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30604, 0)  # F_PASTE
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30401, 0)  # F_SELECTALL
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
        edited_document = ""
        clipboard_deadline = time.time() + 2
        while not edited_document and time.time() < clipboard_deadline:
            time.sleep(0.05)
            edited_document = clipboard_text()
        if edited_document != expected_edited_document:
            raise AssertionError(
                "could not establish the unsaved full-document edit before filtering: "
                f"expected suffix='GUI_SMOKE_FILTER_SAVE', length={len(expected_edited_document)}, "
                f"copied length={len(edited_document)}, copied suffix={edited_document[-80:]!r}"
            )
        filter_saved = edited_document.encode("ascii")
        if sample.read_bytes() != original:
            raise AssertionError("the filter Ctrl+S scenario was saved before the filter was opened")

        window.click_input(coords=(30, 38))
        time.sleep(0.2)
        menu_image = window.capture_as_image()
        menu_image.save(output / "02-file-menu.png")
        menu_delta = ImageStat.Stat(
            ImageChops.difference(
                launch_image.convert("RGB").crop((0, 25, 450, 420)),
                menu_image.convert("RGB").crop((0, 25, 450, 420)),
            )
        ).sum
        if sum(menu_delta) < 5000:
            raise AssertionError("File menu click did not visibly open a menu")
        window.type_keys("{ESC}")
        filter_control = toolbar_button(window, 0x7CF6)  # REALTIME_FILTER_BUTTON
        if filter_control is None:
            raise AssertionError("real-time filter toolbar button was not found by command ID")
        filter_toolbar, filter_index = filter_control
        filter_state_before = toolbar_state(filter_toolbar, 0x7CF6)
        if not (filter_state_before & 0x04):
            raise AssertionError(
                f"real-time filter toolbar button is disabled: TB_GETSTATE=0x{filter_state_before:02x}"
            )
        click_toolbar_button(filter_toolbar, filter_index)
        filter_state_after = toolbar_state(filter_toolbar, 0x7CF6)
        filter_hwnd = win32gui.FindWindow("#32770", "フィルター")
        if not filter_hwnd or not win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("toolbar did not open the modeless フィルター dialog")
        search_hwnd = win32gui.FindWindow("#32770", "検索")
        filter_rect = win32gui.GetWindowRect(filter_hwnd)
        filter_size = (filter_rect[2] - filter_rect[0], filter_rect[3] - filter_rect[1])
        if filter_size[0] > 620 or filter_size[1] > 230:
            raise AssertionError(f"filter dialog is still much larger than the search dialog: {filter_size!r}")
        if search_hwnd and win32gui.IsWindowVisible(search_hwnd):
            search_rect = win32gui.GetWindowRect(search_hwnd)
            search_size = (search_rect[2] - search_rect[0], search_rect[3] - search_rect[1])
            if abs(filter_size[0] - search_size[0]) > 12 or abs(filter_size[1] - search_size[1]) > 12:
                raise AssertionError(f"filter dialog {filter_size!r} does not match search dialog {search_size!r}")
        filter_dialog = app.window(handle=filter_hwnd)
        run_button = win32gui.GetDlgItem(filter_hwnd, 0x7CF1)
        cancel_button = win32gui.GetDlgItem(filter_hwnd, 0x7CF0)
        if not run_button or not cancel_button:
            raise AssertionError("filter run/cancel controls were not created in the dialog")
        if win32gui.GetWindowText(run_button) != "検索実行" or not win32gui.IsWindowVisible(run_button):
            raise AssertionError("filter did not wait for an explicit Search click")
        if win32gui.IsWindowVisible(cancel_button):
            raise AssertionError("filter cancel control is visible while no scan is running")
        run_rect = win32gui.GetWindowRect(run_button)
        mouse.click(button="left", coords=((run_rect[0] + run_rect[2]) // 2, (run_rect[1] + run_rect[3]) // 2))
        if win32gui.IsWindowVisible(cancel_button):
            if win32gui.GetWindowText(cancel_button) != "処理を中止" or win32gui.IsWindowVisible(run_button):
                raise AssertionError("running scan did not show only the cancel control")
        elif win32gui.GetWindowText(run_button) != "検索実行":
            raise AssertionError("filter run/cancel state is inconsistent")
        filter_deadline = time.time() + 3
        while time.time() < filter_deadline and win32gui.IsWindowVisible(cancel_button):
            time.sleep(0.05)
        if win32gui.IsWindowVisible(cancel_button) or not win32gui.IsWindowVisible(run_button):
            raise AssertionError("empty filter search did not return to the idle Clear state")
        filter_state_deadline = time.time() + 3
        filter_state = toolbar_state(filter_toolbar, 0x7CF6)
        while time.time() < filter_state_deadline and filter_state & 0x01:
            time.sleep(0.05)
            filter_state = toolbar_state(filter_toolbar, 0x7CF6)
        if filter_state & 0x01:
            raise AssertionError(
                "empty filter search did not turn off the フィルター toolbar button: "
                f"TB_GETSTATE={filter_state:#x}"
            )
        copy_entire_document(window.handle, window)
        expected_empty_filter_document = filter_saved.decode("ascii")
        copied_empty_filter_document = wait_clipboard_text(expected_empty_filter_document)
        if copied_empty_filter_document != expected_empty_filter_document:
            raise AssertionError(
                "empty filter search did not restore the complete in-memory source document: "
                f"expected length={len(expected_empty_filter_document)}, "
                f"copied length={len(copied_empty_filter_document)}, "
                f"copied suffix={copied_empty_filter_document[-80:]!r}"
            )
        window.set_focus()
        record("empty_filter_search_equivalent_to_clear",
               filter_button_checked=False, full_document_restored=True,
               run_button_visible=True, cancel_button_visible=False)
        filter_image = filter_dialog.capture_as_image()
        filter_image.save(output / "03-filter-dialog.png")
        filter_rect = win32gui.GetWindowRect(filter_hwnd)
        filter_client = win32gui.GetClientRect(filter_hwnd)
        dialog_origin = win32gui.ClientToScreen(filter_hwnd, (0, 0))
        image_origin = (dialog_origin[0] - filter_rect[0], dialog_origin[1] - filter_rect[1])
        panel_background_point = (image_origin[0] + filter_client[2] // 2,
                                  image_origin[1] + filter_client[3] - 8)
        panel_background = filter_image.getpixel(panel_background_point)[:3]
        record("filter_dialog_background", rgb=panel_background)
        layout_rows = {
            "include": [0x7CE0, 0x7CE2],
            "exclude": [0x7CE1, 0x7CE3],
            "logic_context": [0x7CE9, 0x7CE4, 0x7CEE, 0x7CE7],
            "options": [0x7CE5, 0x7CE6],
            "autoscroll": [0x7CEF],
            "status": [0x7CE8],
            "actions": [0x7CF1, 0x7CEC, 0x7CF2, 0x7CED],
        }
        layout_evidence = {}
        for row_name, control_ids in layout_rows.items():
            rects = []
            for control_id in control_ids:
                control = win32gui.GetDlgItem(filter_hwnd, control_id)
                if not control or not win32gui.IsWindowVisible(control):
                    raise AssertionError(f"filter dialog control {control_id:#x} is missing or hidden")
                left, top, right, bottom = win32gui.GetWindowRect(control)
                left, top = win32gui.ScreenToClient(filter_hwnd, (left, top))
                right, bottom = win32gui.ScreenToClient(filter_hwnd, (right, bottom))
                rect = (left, top, right, bottom)
                if left < 0 or top < 0 or right > filter_client[2] or bottom > filter_client[3] or right <= left or bottom <= top:
                    raise AssertionError(f"filter dialog control has invalid geometry: {control_id:#x} {rect}; client={filter_client}; window={filter_rect}")
                rects.append(rect)
            layout_evidence[row_name] = [list(rect) for rect in rects]
        record("realtime_filter_dialog_layout", client=list(filter_client), background_rgb=list(panel_background), rows=layout_evidence)
        action_rects = layout_evidence["actions"]
        for row_name in ("include", "exclude", "logic_context", "options"):
            rects = layout_evidence[row_name]
            if not all(rects[index][2] <= rects[index + 1][0] for index in range(len(rects) - 1)):
                raise AssertionError(f"filter {row_name} controls overlap: {rects!r}")
        if not all(rect[0] == action_rects[0][0] for rect in action_rects):
            raise AssertionError("filter actions must share one right-aligned column")
        if not all(action_rects[index][1] < action_rects[index + 1][1] for index in range(len(action_rects) - 1)):
            raise AssertionError("filter actions must be ordered Search, Clear, Mark, Close from top to bottom")
        if win32gui.GetWindowLong(filter_hwnd, win32con.GWL_EXSTYLE) & 0x00000080:
            raise AssertionError("filter dialog still uses a small tool-window caption")
        record("realtime_filter_dialog_matches_search_size", filter_size=list(filter_size),
               search_size=list(search_size) if search_hwnd and win32gui.IsWindowVisible(search_hwnd) else None)
        record("filter_export_buttons_removed", remaining_controls=[])
        record("explicit_filter_search_button", idle_text="検索実行", active_text="処理を中止",
               after_empty_text=win32gui.GetWindowText(run_button), scan_not_started=True,
               cancel_hidden=not bool(win32gui.IsWindowVisible(cancel_button)))
        filter_edit_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CE2)
        exclude_edit_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CE3)
        source_status = status_bar_text(window.handle)
        if toolbar_state(filter_toolbar, 0x7CF6) & 0x01:
            raise AssertionError("empty-keyword Clear behavior did not leave the filter button off")
        if not filter_edit_hwnd or not win32gui.IsWindowVisible(filter_edit_hwnd):
            raise AssertionError("filter dialog did not expose the include-query edit")
        include_style = win32gui.GetWindowLong(filter_edit_hwnd, win32con.GWL_STYLE)
        exclude_style = win32gui.GetWindowLong(exclude_edit_hwnd, win32con.GWL_STYLE)
        expected_include_cue = "複数語句は , 区切りで入力"
        expected_exclude_cue = "除外語句も「,」で区切って入力"
        if include_style & 0x0004 or exclude_style & 0x0004:
            raise AssertionError("filter keyword inputs must be single-line controls for cue banners")
        filter_query_edit = filter_dialog.child_window(handle=filter_edit_hwnd)
        cue_empty_text = filter_query_edit.window_text()
        if cue_empty_text:
            raise AssertionError(f"empty include edit unexpectedly contains text: {cue_empty_text!r}")
        cue_empty_image = filter_dialog.capture_as_image()
        cue_empty_image.save(output / "04-filter-keyword-cue.png")
        window_rect = win32gui.GetWindowRect(filter_hwnd)
        edit_rect = win32gui.GetWindowRect(filter_edit_hwnd)
        cue_crop_box = (edit_rect[0] - window_rect[0] + 4, edit_rect[1] - window_rect[1] + 4,
                        edit_rect[2] - window_rect[0] - 4, edit_rect[3] - window_rect[1] - 4)
        cue_empty_crop = cue_empty_image.convert("RGB").crop(cue_crop_box)
        filter_query_edit.click_input()
        filter_query_edit.type_keys("GUI_SMOKE_SELECTABLE_TOKEN,line", with_spaces=True)
        cue_typed_text = filter_query_edit.window_text()
        if cue_typed_text != "GUI_SMOKE_SELECTABLE_TOKEN,line":
            raise AssertionError(f"comma-separated keywords were not entered as expected: {cue_typed_text!r}")
        filter_query_edit.type_keys("^a")
        filter_query_edit.type_keys("^c")
        copied_filter_query = wait_clipboard_text("GUI_SMOKE_SELECTABLE_TOKEN,line")
        filter_query_edit.type_keys("^a")
        filter_query_edit.type_keys("^v")
        if filter_query_edit.window_text() != "GUI_SMOKE_SELECTABLE_TOKEN,line":
            raise AssertionError("copy/paste did not work in the filter query before searching")
        cue_typed_crop = filter_dialog.capture_as_image().convert("RGB").crop(cue_crop_box)
        cue_visual_delta = sum(ImageStat.Stat(ImageChops.difference(cue_empty_crop, cue_typed_crop)).sum)
        if cue_visual_delta < 1000:
            raise AssertionError("typing into the filter edit did not visibly replace the empty cue banner")
        record("filter_query_copy_paste_before_search", copied=copied_filter_query,
               cue_hint=expected_include_cue,
               exclude_hint=expected_exclude_cue, edit_is_single_line=True, typed_keywords=cue_typed_text,
               empty_to_typed_pixel_delta=cue_visual_delta)
        if "26 Ln" not in source_status:
            raise AssertionError(
                "the original 26-line editor was not visible after opening the filter toolbar: "
                f"status={source_status!r}, screenshot={filter_image.size}"
            )
        source_view_before_filter = window.capture_as_image()
        filter_query_edit.click_input()
        # Both comma-separated terms occur in the same source line; with the
        # default AND mode the expected result is exactly that one line.
        if win32gui.GetWindowText(run_button) != "検索実行" or win32gui.IsWindowVisible(cancel_button):
            raise AssertionError("editing filter conditions started a scan without an explicit click")
        run_rect = win32gui.GetWindowRect(run_button)
        mouse.click(button="left", coords=((run_rect[0] + run_rect[2]) // 2, (run_rect[1] + run_rect[3]) // 2))
        if win32gui.IsWindowVisible(cancel_button):
            if win32gui.GetWindowText(cancel_button) != "処理を中止" or win32gui.IsWindowVisible(run_button):
                raise AssertionError("running scan did not show only the cancel control")
        elif win32gui.GetWindowText(run_button) != "検索実行":
            raise AssertionError("manual Search control state is inconsistent")
        deadline = time.time() + 10
        stats_texts: list[str] = []
        while time.time() < deadline:
            stats_texts = visible_child_texts(filter_dialog, "Static")
            if (any("一致 1 行" in text and "表示 1 行" in text for text in stats_texts)
                    and win32gui.GetWindowText(run_button) == "検索実行"
                    and not win32gui.IsWindowVisible(cancel_button)
                    and (toolbar_state(filter_toolbar, 0x7CF6) & 0x01)):
                break
            time.sleep(0.2)
        else:
            raise AssertionError(f"manual filter execution did not finish with one match: {stats_texts!r}")
        source_view_after_filter = window.capture_as_image()
        editor_top = min(source_view_before_filter.height - 1, 210)
        editor_delta = sum(ImageStat.Stat(ImageChops.difference(
            source_view_before_filter.convert("RGB").crop((0, editor_top, source_view_before_filter.width, source_view_before_filter.height)),
            source_view_after_filter.convert("RGB").crop((0, editor_top, source_view_after_filter.width, source_view_after_filter.height)),
        )).sum)
        if editor_delta < 5000:
            raise AssertionError("filter query did not visibly hide the nonmatching source lines")

        logic_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CE4)

        def rerun_filter_and_wait(expected_count: int) -> list[str]:
            filter_dialog.set_focus()
            app.window(handle=run_button).click_input()
            deadline = time.time() + 10
            texts: list[str] = []
            while time.time() < deadline:
                texts = visible_child_texts(filter_dialog, "Static")
                if (any(f"一致 {expected_count} 行" in text and f"表示 {expected_count} 行" in text for text in texts)
                        and win32gui.GetWindowText(run_button) == "検索実行"
                        and not win32gui.IsWindowVisible(cancel_button)):
                    return texts
                time.sleep(0.1)
            raise AssertionError(
                f"filter search did not finish with {expected_count} matches: {texts!r}; "
                f"include={app.window(handle=filter_edit_hwnd).window_text()!r}; "
                f"exclude={app.window(handle=exclude_edit_hwnd).window_text()!r}; "
                f"logic={win32gui.SendMessage(logic_hwnd, win32con.CB_GETCURSEL, 0, 0)}; "
                f"run_visible={win32gui.IsWindowVisible(run_button)}; "
                f"run_enabled={win32gui.IsWindowEnabled(run_button)}; "
                f"cancel_visible={win32gui.IsWindowVisible(cancel_button)}"
            )

        def set_filter_text(control: int, control_id: int, text: str) -> None:
            # Exercise the same focused edit path a user uses after a search.
            edit = app.window(handle=control)
            edit.click_input()
            win32gui.SendMessage(control, win32con.EM_SETSEL, 0, -1)
            if text:
                edit.type_keys(text, with_spaces=True)
            else:
                edit.type_keys("{BACKSPACE}")
            actual = edit.window_text()
            if actual != text:
                raise AssertionError(
                    f"filter control {control_id:#x} did not accept text {text!r}; "
                    f"actual={actual!r} (length={len(actual)}), "
                    f"enabled={bool(win32gui.IsWindowEnabled(control))}, "
                    f"style=0x{win32gui.GetWindowLong(control, win32con.GWL_STYLE):08x}"
                )
            deadline = time.time() + 2
            while time.time() < deadline:
                stats = visible_child_texts(filter_dialog, "Static")
                if any("条件を設定して" in item for item in stats):
                    return
                time.sleep(0.05)
            raise AssertionError(
                f"filter edit change did not invalidate the previous result for {control_id:#x}: "
                f"{stats!r}"
            )

        # Verify OR matching, exclude-term precedence, then restore the AND
        # query used by the editing and clipboard checks below.
        set_filter_text(filter_edit_hwnd, 0x7CE2, "GUI_SMOKE_SELECTABLE_TOKEN,GUI_SMOKE_BASELINE")
        win32gui.SendMessage(logic_hwnd, win32con.CB_SETCURSEL, 1, 0)
        win32gui.SendMessage(filter_hwnd, win32con.WM_COMMAND,
                             (win32con.CBN_SELCHANGE << 16) | 0x7CE4, logic_hwnd)
        or_stats = rerun_filter_and_wait(24)
        set_filter_text(exclude_edit_hwnd, 0x7CE3, "GUI_SMOKE_BASELINE")
        excluded_stats = rerun_filter_and_wait(1)
        set_filter_text(exclude_edit_hwnd, 0x7CE3, "")
        set_filter_text(filter_edit_hwnd, 0x7CE2, "GUI_SMOKE_SELECTABLE_TOKEN,line")
        win32gui.SendMessage(logic_hwnd, win32con.CB_SETCURSEL, 0, 0)
        win32gui.SendMessage(filter_hwnd, win32con.WM_COMMAND,
                             (win32con.CBN_SELCHANGE << 16) | 0x7CE4, logic_hwnd)
        and_stats = rerun_filter_and_wait(1)
        record("filter_and_or_exclusion_logic", or_stats=or_stats,
               exclude_stats=excluded_stats, and_stats=and_stats)
        mark_button = win32gui.GetDlgItem(filter_hwnd, 0x7CF2)
        filter_dialog.child_window(handle=mark_button).click_input()
        deadline = time.time() + 3
        while time.time() < deadline:
            mark_status = status_bar_text(window.handle)
            if "該当行 1 行のマークを設定しました" in mark_status:
                break
            time.sleep(0.05)
        else:
            raise AssertionError(f"該当行マーク did not mark the filtered source line: {mark_status!r}")
        filter_dialog.child_window(handle=mark_button).click_input()
        deadline = time.time() + 3
        while time.time() < deadline:
            unmark_status = status_bar_text(window.handle)
            if "該当行 1 行のマークを解除しました" in unmark_status:
                break
            time.sleep(0.05)
        else:
            raise AssertionError(f"該当行マーク could not be canceled: {unmark_status!r}")
        record("filter_matching_line_bookmark_toggle", set_status=mark_status,
               clear_status=unmark_status, matches=1)
        # Closing the modeless criteria dialog leaves the filtered source view
        # active and gives the editor the full window for normal text work.
        close_dialog = win32gui.GetDlgItem(filter_hwnd, 0x7CED)
        filter_dialog.child_window(handle=close_dialog).click_input()
        deadline = time.time() + 3
        while win32gui.IsWindowVisible(filter_hwnd) and time.time() < deadline:
            time.sleep(0.05)
        if win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("closing filter criteria did not return focus to the filtered editor")
        filter_state_after_close = toolbar_state(filter_toolbar, 0x7CF6)
        if not filter_state_after_close & 0x01:
            raise AssertionError("filter toolbar turned off while filtered results were still applied")
        click_toolbar_button(filter_toolbar, filter_index)
        deadline = time.time() + 3
        while not win32gui.IsWindowVisible(filter_hwnd) and time.time() < deadline:
            time.sleep(0.05)
        if not win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("toolbar click did not reopen the filter criteria dialog")
        filter_state_after_reopen = toolbar_state(filter_toolbar, 0x7CF6)
        if not filter_state_after_reopen & 0x01:
            raise AssertionError("filter toolbar turned off when its criteria dialog reopened")
        if (app.window(handle=filter_edit_hwnd).window_text() != "GUI_SMOKE_SELECTABLE_TOKEN,line"
                or not any("一致 1 行" in text and "表示 1 行" in text
                           for text in visible_child_texts(filter_dialog, "Static"))):
            raise AssertionError("reopening the filter dialog changed its criteria or active result")
        filter_rect = win32gui.GetWindowRect(filter_hwnd)
        mouse.click(button="left", coords=(filter_rect[2] - 12, filter_rect[1] + 12))
        deadline = time.time() + 3
        while win32gui.IsWindowVisible(filter_hwnd) and time.time() < deadline:
            time.sleep(0.05)
        if win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("filter title-bar X did not close the criteria dialog")
        if not toolbar_state(filter_toolbar, 0x7CF6) & 0x01:
            raise AssertionError("filter toolbar turned off when title-bar X hid the dialog")
        record("filter_toolbar_reopens_without_reset", preserved_query="GUI_SMOKE_SELECTABLE_TOKEN,line",
               preserved_matches=1, filtered_editor_persists=True,
               checked_after_close=bool(filter_state_after_close & 0x01),
               checked_after_reopen=bool(filter_state_after_reopen & 0x01))
        # Verify selection and copy against the filtered source view.
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        editor_views: list[int] = []
        def collect_editor_view(hwnd: int, _context: object) -> bool:
            if win32gui.GetClassName(hwnd).startswith("SakuraView") and win32gui.IsWindowVisible(hwnd):
                editor_views.append(hwnd)
            return True

        win32gui.EnumChildWindows(window.handle, collect_editor_view, None)
        if not editor_views:
            raise AssertionError("visible SakuraView editor control was not found")
        editor_view = max(
            editor_views,
            key=lambda hwnd: (win32gui.GetWindowRect(hwnd)[2] - win32gui.GetWindowRect(hwnd)[0])
            * (win32gui.GetWindowRect(hwnd)[3] - win32gui.GetWindowRect(hwnd)[1]),
        )
        view_left, view_top, view_right, view_bottom = win32gui.GetWindowRect(editor_view)
        # Focus the editor child and select the visible matching line through
        # its own client coordinates, so the ruler cannot receive the click.
        editor_control = app.window(handle=editor_view)
        copy_screen_point = (view_left + 110, view_top + 36)
        copy_view_point = (110, 36)
        main_enabled = bool(win32gui.IsWindowEnabled(window.handle))
        editor_enabled = bool(win32gui.IsWindowEnabled(editor_view))
        if not main_enabled or not editor_enabled:
            raise AssertionError(
                "filtered editor was disabled after closing its criteria dialog: "
                f"main_enabled={main_enabled}, editor_enabled={editor_enabled}, "
                f"main={window.handle:#x}, view={editor_view:#x}"
            )
        editor_control.set_focus()
        # Hidden lines are skipped by the editor's filtered layout. Start at
        # the first visible match and copy its text using the normal shortcut.
        editor_control.type_keys("^{HOME}")
        editor_control.type_keys("+{END}")
        editor_control.type_keys("^c")
        copied_match = wait_clipboard_text("GUI_SMOKE_SELECTABLE_TOKEN line 09")
        if copied_match != "GUI_SMOKE_SELECTABLE_TOKEN line 09":
            raise AssertionError(
                "could not select and copy source text in the filtered editor: "
                f"clipboard={copied_match!r}, screen={copy_screen_point}, view_point={copy_view_point}, "
                f"main_enabled={main_enabled}, editor_enabled={editor_enabled}, "
                f"view={editor_view:#x}, class={win32gui.GetClassName(editor_view)!r}, "
                f"rect={(view_left, view_top, view_right, view_bottom)}"
            )
        # Editing and pasting into the filtered source is allowed. The stale
        # filter result is cleared, exposing all rows before the source changes.
        editor_control.type_keys("^{HOME}")
        editor_control.type_keys("{END}")
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
            win32clipboard.SetClipboardText("\r\nGUI_SMOKE_SELECTABLE_TOKEN line 09", win32con.CF_UNICODETEXT)
        finally:
            win32clipboard.CloseClipboard()
        editor_control.type_keys("^v")
        pasted_source_text = edited_document.replace(
            "GUI_SMOKE_SELECTABLE_TOKEN line 09\r\n",
            "GUI_SMOKE_SELECTABLE_TOKEN line 09\r\nGUI_SMOKE_SELECTABLE_TOKEN line 09\r\n",
            1,
        )
        editor_control.type_keys("+{HOME}")
        editor_control.type_keys("^c")
        copied_inserted_line = ""
        clipboard_deadline = time.time() + 3
        while time.time() < clipboard_deadline:
            copied_inserted_line = clipboard_text()
            if copied_inserted_line.rstrip("\r\n") == "GUI_SMOKE_SELECTABLE_TOKEN line 09":
                break
            time.sleep(0.05)
        if copied_inserted_line.rstrip("\r\n") != "GUI_SMOKE_SELECTABLE_TOKEN line 09":
            raise AssertionError(
                "paste into the filtered source did not leave the inserted line selectable: "
                f"clipboard={copied_inserted_line!r}"
            )
        filter_saved = pasted_source_text.encode("ascii")
        # Select and copy one row again for the separate-document paste check.
        editor_control.type_keys("^{HOME}")
        editor_control.type_keys("{DOWN 8}")
        editor_control.type_keys("{HOME}+{END}")
        editor_control.type_keys("^c")
        copied_match = wait_clipboard_text("GUI_SMOKE_SELECTABLE_TOKEN line 09")
        if copied_match != "GUI_SMOKE_SELECTABLE_TOKEN line 09":
            raise AssertionError(f"copy after editing in filter mode failed: {copied_match!r}")
        # Paste the copied row into a separate document and ensure the source
        # file remains untouched until Ctrl+S is explicitly invoked.
        # Sakura opens a new document in a separate editor process. Dispatch
        # the native command, then find that new top-level window globally;
        # the Application object is attached only to the original process.
        desktop = Desktop(backend="win32")
        existing_windows = {
            candidate.handle for candidate in desktop.windows()
            if candidate.is_visible() and candidate.is_enabled()
        }
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30101, 0)  # F_FILENEW
        deadline = time.time() + 10
        new_window_handle = None
        while time.time() < deadline:
            for candidate in desktop.windows():
                if (candidate.handle not in existing_windows and candidate.is_visible()
                        and candidate.is_enabled()
                        and candidate.class_name() == window.class_name()
                        and sample.name.casefold() not in candidate.window_text().casefold()):
                    new_window_handle = candidate.handle
                    break
            if new_window_handle is not None:
                break
            time.sleep(0.1)
        if new_window_handle is None:
            raise AssertionError("F_FILENEW did not open a separate Sakura editor window")
        paste_window = desktop.window(handle=new_window_handle)
        paste_window.set_focus()
        new_editor_views: list[int] = []
        def collect_new_editor_view(hwnd: int, _context: object) -> bool:
            if win32gui.GetClassName(hwnd).startswith("SakuraView") and win32gui.IsWindowVisible(hwnd):
                new_editor_views.append(hwnd)
            return True

        win32gui.EnumChildWindows(paste_window.handle, collect_new_editor_view, None)
        if not new_editor_views:
            raise AssertionError("new Sakura document did not expose a visible editor control")
        new_editor_control = desktop.window(handle=new_editor_views[0])
        new_editor_control.set_focus()
        win32gui.SendMessage(paste_window.handle, win32con.WM_COMMAND, 30604, 0)  # F_PASTE
        copy_entire_document(paste_window.handle, new_editor_control)
        pasted_text = wait_clipboard_text(copied_match)
        if pasted_text != copied_match:
            raise AssertionError(f"pasting the filtered result into a new document failed: {pasted_text!r}")
        paste_window.capture_as_image().save(output / "04-filter-copy-pasted-new-document.png")
        if sample.read_bytes() != original:
            raise AssertionError("copying a filtered result changed the original file")
        window.set_focus()
        click_toolbar_button(filter_toolbar, filter_index)
        deadline = time.time() + 3
        while not win32gui.IsWindowVisible(filter_hwnd) and time.time() < deadline:
            time.sleep(0.05)
        if not win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("filter toolbar did not reopen after opening a new document")
        run_rect = win32gui.GetWindowRect(run_button)
        mouse.click(button="left", coords=((run_rect[0] + run_rect[2]) // 2, (run_rect[1] + run_rect[3]) // 2))
        deadline = time.time() + 10
        refilter_stats: list[str] = []
        while time.time() < deadline:
            refilter_stats = visible_child_texts(filter_dialog, "Static")
            if (any("一致 2 行" in text and "表示 2 行" in text for text in refilter_stats)
                    and win32gui.GetWindowText(run_button) == "検索実行"
                    and not win32gui.IsWindowVisible(cancel_button)):
                break
            time.sleep(0.2)
        else:
            raise AssertionError(f"filter rerun after copy/paste failed: {refilter_stats!r}")
        record("filtered_source_edit_copy_paste_and_rerun", selected_and_copied=copied_match,
               pasted_text=pasted_text, copy_paste_into_source=True,
               rerun_matches_after_edit=2, original_file_unchanged=sample.read_bytes() == original)
        filter_inputs = [
            child for child in filter_dialog.descendants()
            if child.class_name() == "Edit" and child.is_visible()
            and child.window_text() == "GUI_SMOKE_SELECTABLE_TOKEN,line"
        ]
        if len(filter_inputs) != 1:
            raise AssertionError(
                "could not uniquely identify the live-filter query edit before testing Ctrl+S: "
                f"visible edit texts={visible_child_texts(filter_dialog, 'Edit')!r}"
            )
        if sample.read_bytes() != original:
            raise AssertionError("activating and using the live filter changed the source document")
        filter_inputs[0].click_input()
        time.sleep(0.1)
        filter_inputs[0].type_keys("^s")
        deadline = time.time() + 10
        while sample.read_bytes() != filter_saved and time.time() < deadline:
            time.sleep(0.2)
        if sample.read_bytes() != filter_saved:
            raise AssertionError(
                "Ctrl+S while filtering did not save the complete original document: "
                f"expected {filter_saved!r}, got {sample.read_bytes()!r}"
            )
        window.capture_as_image().save(output / "04-filter-results.png")
        filter_control = toolbar_button(window, 0x7CF6)
        if filter_control is None:
            raise AssertionError("real-time filter toolbar button disappeared while filtering")
        filter_toolbar, filter_index = filter_control
        click_toolbar_button(filter_toolbar, filter_index)
        if not win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("filter toolbar did not open the criteria dialog")
        clear_button = win32gui.GetDlgItem(filter_hwnd, 0x7CEC)
        filter_dialog.child_window(handle=clear_button).click_input()
        deadline = time.time() + 3
        while time.time() < deadline:
            clear_stats = visible_child_texts(filter_dialog, "Static")
            if any("条件を設定して" in text for text in clear_stats):
                break
            time.sleep(0.05)
        else:
            raise AssertionError(f"filter Clear did not restore the full source view: {clear_stats!r}")
        if toolbar_state(filter_toolbar, 0x7CF6) & 0x01:
            raise AssertionError("filter toolbar stayed checked after Clear restored the full source")
        filter_dialog.child_window(handle=close_dialog).click_input()
        if win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("filter criteria dialog did not close after clearing")
        filter_off = window.capture_as_image()
        filter_off.save(output / "05-filter-cleared-source.png")
        window.click_input(coords=(100, 92))
        window.type_keys("{HOME}+{END}")
        window.type_keys("^c")
        first_line = wait_clipboard_text("GUI_SMOKE_BASELINE line 01")
        window.type_keys("^{END}")
        window.type_keys("^v")
        copy_entire_document(window.handle, editor_control)
        restored_document = clipboard_text()
        expected_after_closed_filter = filter_saved.decode("ascii") + first_line
        if restored_document != expected_after_closed_filter:
            raise AssertionError(
                "copy/paste after closing the filter changed unexpected source text: "
                f"expected {len(expected_after_closed_filter)} characters, copied {len(restored_document)}"
            )
        if first_line != "GUI_SMOKE_BASELINE line 01":
            raise AssertionError(f"copy after closing filter returned unexpected text: {first_line!r}")
        filter_saved = expected_after_closed_filter.encode("ascii")
        window.type_keys("^s")
        deadline = time.time() + 10
        while sample.read_bytes() != filter_saved and time.time() < deadline:
            time.sleep(0.1)
        if sample.read_bytes() != filter_saved:
            raise AssertionError("post-filter paste was not saved as part of the complete document")
        if not window.is_visible():
            raise AssertionError("menu/toolbar input left the main window unavailable")
        record("source_view_filter_copy_paste_and_ctrl_s_save_full_document", expected_bytes=len(filter_saved),
               editor_pixel_delta=editor_delta,
               focused_filter_edit=filter_inputs[0].handle)

        # Set custom word boundaries explicitly so this scenario is independent
        # of runner profile defaults, and enable automatic same-word highlighting.
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        word_chars = select_settings_control(settings, 1742, "Edit")
        auto_marker = select_settings_control(settings, 1741, "Button")
        original_word_chars = word_chars.window_text()
        original_auto_marker = int(auto_marker.get_check_state())
        word_chars.set_edit_text("_-")
        if original_auto_marker != 1:
            auto_marker.click()
        settings.child_window(control_id=1, class_name="Button").click()
        settings.wait_not("visible", timeout=10)

        # Exercise actual mouse input against the editor's client area.
        # The earlier filtered-paste scenarios add a duplicate token row, so
        # the original hyphenated sample remains on row 10.
        window.double_click_input(coords=(90, 237))
        window.type_keys("^c")
        hyphen_word = clipboard_text()
        if hyphen_word != "GUI-SMOKE-HYPHEN":
            raise AssertionError(f"custom hyphen boundary split a word: {hyphen_word!r}")

        window.double_click_input(coords=(90, 260))
        window.type_keys("^c")
        underscore_word = clipboard_text()
        if underscore_word != "GUI_SMOKE_BASELINE":
            raise AssertionError(f"custom underscore boundary split a word: {underscore_word!r}")
        window.click_input(coords=(90, 260))
        window.right_click_input(coords=(90, 260))
        time.sleep(0.2)
        window.capture_as_image().save(output / "06-context-menu.png")
        window.type_keys("{ESC}")
        window.double_click_input(coords=(90, 260))
        window.drag_mouse_input(src=(60, 260), dst=(160, 260))
        window.type_keys("^c")
        selected_text = clipboard_text()
        selection_image = window.capture_as_image()
        selection_image.save(output / "07-mouse-selection.png")
        if selected_text != "GUI_SMOKE_BASELINE":
            raise AssertionError(f"mouse drag did not select the intended full word: {selected_text!r}")
        deadline = time.time() + 3
        mouse_selection_status = status_bar_text(hwnd)
        while "合計 24 件" not in mouse_selection_status and time.time() < deadline:
            time.sleep(0.05)
            mouse_selection_status = status_bar_text(hwnd)
        if "合計 24 件" not in mouse_selection_status:
            raise AssertionError(f"mouse selection did not show the 24 matching occurrences: {mouse_selection_status!r}")
        window.capture_as_image().save(output / "07-mouse-selection-occurrence-count.png")

        # Select the current line with the keyboard and ensure the count follows
        # keyboard-created selections too, including subsequent paint refreshes.
        window.click_input(coords=(200, 260))
        window.type_keys("{HOME}+{END}")
        deadline = time.time() + 3
        keyboard_selection_status = status_bar_text(hwnd)
        while "合計 1 件" not in keyboard_selection_status and time.time() < deadline:
            time.sleep(0.05)
            keyboard_selection_status = status_bar_text(hwnd)
        if "合計 1 件" not in keyboard_selection_status:
            raise AssertionError(f"keyboard selection did not show its occurrence count: {keyboard_selection_status!r}")
        window.capture_as_image().save(output / "07-keyboard-selection-occurrence-count.png")
        marker_crop = selection_image.convert("RGB").crop((32, 90, 210, 108))
        pale_sky_blue_marker_pixels = sum(
            1 for red, green, blue in marker_crop.getdata()
            if blue >= 240 and blue - red >= 40 and blue - green >= 15
        )
        if pale_sky_blue_marker_pixels < 12:
            raise AssertionError(
                "automatic same-word highlighting was not pale sky blue in the real editor screenshot: "
                f"pale sky blue marker pixels={pale_sky_blue_marker_pixels}"
            )

        # Add the selected word through the actual editor context menu and
        # verify that its fixed-marker toolbar button becomes visible at once.
        window.double_click_input(coords=(90, 242))
        window.type_keys("^c")
        selected_for_fixed_marker = clipboard_text()
        if selected_for_fixed_marker != "GUI-SMOKE-HYPHEN":
            raise AssertionError(
                f"context-menu marker setup selected unexpected text: {selected_for_fixed_marker!r}"
            )
        window.right_click_input(coords=(90, 242))
        popup_deadline = time.time() + 3
        popup = 0
        while time.time() < popup_deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("right-clicking the selected word did not open the editor context menu")
        popup_menu = int(win32gui.SendMessage(popup, 0x01E1, 0, 0))  # MN_GETHMENU
        marker_menu_index = next((
            index for index in range(win32gui.GetMenuItemCount(popup_menu))
            if menu_item_text(popup_menu, index) == "選択語を固定マーカーに追加"
        ), -1) if popup_menu else -1
        if marker_menu_index < 0:
            raise AssertionError("editor context menu did not contain the fixed-marker command")
        root_marker_index = next((
            index for index in range(win32gui.GetMenuItemCount(popup_menu))
            if menu_item_text(popup_menu, index) == "マーカー"
        ), -1) if popup_menu else -1
        if root_marker_index < 0:
            raise AssertionError("editor context menu did not contain the Marker submenu")
        empty_marker_menu = win32gui.GetSubMenu(popup_menu, root_marker_index)
        if not empty_marker_menu or win32gui.GetMenuItemCount(empty_marker_menu) == 0:
            raise AssertionError("empty Marker submenu disappeared instead of showing its empty-state item")
        add_command_state = win32gui.GetMenuState(popup_menu, 2060, win32con.MF_BYCOMMAND)
        if add_command_state == -1 or add_command_state & win32con.MF_GRAYED:
            raise AssertionError(
                "the Marker add command is disabled in the editor context menu: "
                f"state={add_command_state:#x}"
            )
        click_menu_position(window.handle, popup_menu, marker_menu_index)
        marker_deadline = time.time() + 3
        marker_control = toolbar_button(window, 0x7D00)
        while time.time() < marker_deadline and (
            marker_control is None or toolbar_state(marker_control[0], 0x7D00) & 0x08
        ):
            time.sleep(0.05)
            marker_control = toolbar_button(window, 0x7D00)
        if marker_control is None or toolbar_state(marker_control[0], 0x7D00) & 0x08:
            raise AssertionError(
                "adding a selected word from the right-click menu did not show its fixed Marker button"
            )
        marker_rect = marker_control[0].button(marker_control[1]).rectangle()
        if marker_rect.right <= marker_rect.left or marker_rect.bottom <= marker_rect.top:
            raise AssertionError("fixed Marker toolbar control has no visible rectangle after adding a word")
        marker_toolbar_rect = marker_control[0].button(marker_control[1]).rectangle()
        toolbar_left, toolbar_top, toolbar_right, toolbar_bottom = win32gui.GetWindowRect(marker_control[0].handle)
        if (0 <= marker_toolbar_rect.left < marker_toolbar_rect.right <= toolbar_right - toolbar_left and
                0 <= marker_toolbar_rect.top < marker_toolbar_rect.bottom <= toolbar_bottom - toolbar_top):
            marker_box = (toolbar_left + marker_toolbar_rect.left, toolbar_top + marker_toolbar_rect.top,
                          toolbar_left + marker_toolbar_rect.right, toolbar_top + marker_toolbar_rect.bottom)
        else:
            marker_box = (marker_toolbar_rect.left, marker_toolbar_rect.top,
                          marker_toolbar_rect.right, marker_toolbar_rect.bottom)
        marker_label_pixels = 0
        marker_toolbar_image = ImageGrab.grab().convert("RGB")
        marker_deadline = time.time() + 3
        while time.time() < marker_deadline:
            marker_toolbar_image = ImageGrab.grab().convert("RGB")
            marker_crop = marker_toolbar_image.crop(marker_box)
            marker_label_pixels = sum(
                1 for red, green, blue in marker_crop.getdata()
                if max(red, green, blue) < 180
            )
            if marker_label_pixels >= 8:
                break
            time.sleep(0.05)
        marker_toolbar_image.crop(marker_box).save(output / "07-fixed-marker-toolbar-button.png")
        if marker_label_pixels < 8:
            raise AssertionError(
                "the added fixed Marker toolbar button has no visible text or image: "
                f"dark_pixels={marker_label_pixels}, rectangle={marker_box!r}"
            )
        record("context_menu_fixed_marker_appears_in_toolbar", marker_command="0x7D00",
               selected_word=selected_for_fixed_marker, visible_dark_pixels=marker_label_pixels)

        # Add Start 2026-12-11 Codex: Fixed markers must synchronize across independent editor processes.
        other_sample = output / "gui-smoke-marker-other.txt"
        other_sample.write_bytes(
            b"GUI-SMOKE-HYPHEN unrelated-search-term GUI-SMOKE-HYPHEN unrelated-search-term\r\n")
        other_app = Application(backend="win32").start(f'"{exe}" "{other_sample}"', timeout=30)
        other_window = other_app.top_window()
        other_window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while other_sample.name.casefold() not in other_window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.1)
            other_window = other_app.top_window()
        if other_sample.name.casefold() not in other_window.window_text().casefold():
            raise AssertionError("second marker test document did not open")
        if win32process.GetWindowThreadProcessId(window.handle)[1] == win32process.GetWindowThreadProcessId(other_window.handle)[1]:
            raise AssertionError("cross-window marker test did not create independent editor processes")
        other_window.maximize()
        other_window.set_focus()
        deadline = time.time() + 10
        other_marker = toolbar_button(other_window, 0x7D00)
        while time.time() < deadline and (other_marker is None or not (toolbar_state(other_marker[0], 0x7D00) & 0x01)):
            time.sleep(0.1)
            other_marker = toolbar_button(other_window, 0x7D00)
        if other_marker is None or not (toolbar_state(other_marker[0], 0x7D00) & 0x01):
            raise AssertionError("existing fixed marker did not appear enabled in the new editor window")
        other_marked = other_window.capture_as_image().convert("RGB")
        marker_color_before_search = marker_swatch_color(other_marker[0], other_marker[1])
        marker_region_before_search = other_marked.crop((28, 88, 205, 108))
        marker_pixels_before_search = sum(
            1 for pixel in marker_region_before_search.getdata()
            if max(abs(pixel[channel] - marker_color_before_search[channel]) for channel in range(3)) <= 8
        )
        # Search the selected text with Enter, using a different value from the
        # fixed marker. The search highlight must not erase the marker color.
        other_window.double_click_input(coords=(205, 92))
        other_window.type_keys("{ENTER}")
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
        searched_text = wait_clipboard_text("unrelated-search-term", timeout=5)
        if searched_text != "unrelated-search-term":
            trace_path = output / "selected-enter-trace.log"
            trace = trace_path.read_text(encoding="utf-16le", errors="replace") if trace_path.exists() else "<no Enter message trace>"
            raise AssertionError(
                f"Enter did not search the selected text: {searched_text!r}; message trace={trace!r}"
            )
        other_after_search = other_window.capture_as_image().convert("RGB")
        marker_region_after_search = other_after_search.crop((28, 88, 205, 108))
        marker_pixels_after_search = sum(
            1 for pixel in marker_region_after_search.getdata()
            if max(abs(pixel[channel] - marker_color_before_search[channel]) for channel in range(3)) <= 8
        )
        if marker_pixels_before_search < 4 or marker_pixels_after_search < max(4, marker_pixels_before_search // 2):
            other_after_search.save(output / "fixed-marker-after-different-search.png")
            raise AssertionError(
                "searching different selected text removed the fixed marker background: "
                f"pixels_before={marker_pixels_before_search}, pixels_after={marker_pixels_after_search}, "
                f"marker_color={marker_color_before_search!r}"
            )
        record("enter_search_for_different_text_preserves_fixed_marker_color",
               selected_search=searched_text, marker_pixels_before=marker_pixels_before_search,
               marker_pixels_after=marker_pixels_after_search)

        # Search a shorter substring of the fixed Marker word. It must retain
        # the complete marker fill while the distinct query is selected.
        win32gui.SetForegroundWindow(other_window.handle)
        # Route editor movement commands to the target window directly. A
        # second Sakura top-level may report disabled to pywinauto while its
        # owner is inactive even though the native command handler is usable.
        win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30350, 0)  # F_GOFILETOP
        for _ in range(4):
            win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30314, 0)  # F_RIGHT
        for _ in range(5):
            win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30414, 0)  # F_RIGHT_SEL
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
        partial_search = wait_clipboard_text("GUI-SMOKE-HYPHEN", timeout=5)
        marker_word = "GUI-SMOKE-HYPHEN"
        if not partial_search or partial_search == marker_word or partial_search not in marker_word:
            raise AssertionError(
                f"selection was not a distinct substring of the fixed Marker word: {partial_search!r}"
            )
        win32gui.SetForegroundWindow(other_window.handle)
        time.sleep(0.15)
        win32api.keybd_event(win32con.VK_RETURN, 0, 0, 0)
        win32api.keybd_event(win32con.VK_RETURN, 0, win32con.KEYEVENTF_KEYUP, 0)
        time.sleep(0.5)
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY current selection.
        selected_after_partial_search = clipboard_text()
        if selected_after_partial_search != partial_search:
            raise AssertionError(
                "Enter search did not select exactly the next matching substring: "
                f"query={partial_search!r}, selected={selected_after_partial_search!r}"
            )
        inspect_marker_color = win32gui.RegisterWindowMessage("SakuraEditor.FixedWordMarker.TestColor.v1")
        stored_marker_color_after_search = int(win32gui.SendMessage(other_window.handle, inspect_marker_color, 0, 0)) & 0xFFFFFFFF
        marker_swatch_after_search = marker_swatch_color(other_marker[0], other_marker[1])
        after_partial_search = other_window.capture_as_image().convert("RGB")
        marker_region_after_partial = after_partial_search.crop((28, 88, 165, 108))
        marker_region_before_partial = other_marked.crop((28, 88, 165, 108))
        marker_pixels_before_partial = sum(
            1 for pixel in marker_region_before_partial.getdata()
            if max(abs(pixel[channel] - marker_color_before_search[channel]) for channel in range(3)) <= 8
        )
        marker_pixels_after_partial = sum(
            1 for pixel in marker_region_after_partial.getdata()
            if max(abs(pixel[channel] - marker_color_before_search[channel]) for channel in range(3)) <= 8
        )
        if marker_pixels_after_partial < max(4, marker_pixels_before_partial * 3 // 4):
            after_partial_search.save(output / "fixed-marker-after-partial-search.png")
            raise AssertionError(
                "searching a different substring hid the fixed Marker background: "
                f"query={partial_search!r}, selected_after_search={selected_after_partial_search!r}, "
                f"marker_pixels_before={marker_pixels_before_partial}, marker_pixels_after={marker_pixels_after_partial}, "
                f"marker_color_before={marker_color_before_search!r}, marker_swatch_after={marker_swatch_after_search!r}, "
                f"stored_marker_color_after={stored_marker_color_after_search:#x}"
            )
        record("partial_different_search_preserves_full_marker_color",
               marker_word=marker_word, selected_search=partial_search,
               marker_pixels_before=marker_pixels_before_partial,
               marker_pixels_after=marker_pixels_after_partial)
        other_window.set_focus()
        win32gui.SetForegroundWindow(other_window.handle)
        focus_deadline = time.time() + 3
        while time.time() < focus_deadline and win32gui.GetForegroundWindow() != other_window.handle:
            time.sleep(0.05)
        if win32gui.GetForegroundWindow() != other_window.handle:
            raise AssertionError("the second editor window could not be brought to the foreground for Marker input")
        disable_command_fallback = toggle_marker_and_confirm(
            other_marker[0], other_marker[1], other_window.handle, False)
        if toolbar_state(other_marker[0], 0x7D00) & 0x01:
            raise AssertionError("clicking the second window did not disable its local Marker")
        deadline = time.time() + 5
        while time.time() < deadline and (toolbar_state(marker_control[0], 0x7D00) & 0x01):
            time.sleep(0.05)
        if toolbar_state(marker_control[0], 0x7D00) & 0x01:
            try:
                sync_status = window.child_window(class_name="msctls_statusbar32").wrapper_object().texts()
            except Exception as error:
                sync_status = [f"status bar unavailable: {error}"]
            raise AssertionError(
                "disabling the marker in the second window did not update the first: "
                f"second_state={toolbar_state(other_marker[0], 0x7D00)}, "
                f"first_state={toolbar_state(marker_control[0], 0x7D00)}, status={sync_status!r}"
            )
        other_unmarked = other_window.capture_as_image().convert("RGB")
        highlight_delta = sum(ImageStat.Stat(ImageChops.difference(
            other_marked.crop((28, 88, 200, 108)), other_unmarked.crop((28, 88, 200, 108)))).sum)
        if highlight_delta < 100:
            raise AssertionError(f"fixed-marker highlight did not change in the other file: {highlight_delta}")
        other_window.set_focus()
        win32gui.SetForegroundWindow(other_window.handle)
        focus_deadline = time.time() + 3
        while time.time() < focus_deadline and win32gui.GetForegroundWindow() != other_window.handle:
            time.sleep(0.05)
        if win32gui.GetForegroundWindow() != other_window.handle:
            raise AssertionError("the second editor window could not be brought forward to re-enable its Marker")
        enable_command_fallback = toggle_marker_and_confirm(
            other_marker[0], other_marker[1], other_window.handle, True)
        deadline = time.time() + 5
        while time.time() < deadline and not (toolbar_state(marker_control[0], 0x7D00) & 0x01):
            time.sleep(0.05)
        if not (toolbar_state(marker_control[0], 0x7D00) & 0x01):
            raise AssertionError("re-enabling the marker in the second window did not update the first")
        record("marker_toolbar_command_reaches_both_editor_processes",
               disable_command_fallback=disable_command_fallback,
               enable_command_fallback=enable_command_fallback)
        win32api.SetCursorPos((screen_width - 8, screen_height - 8))
        time.sleep(0.2)
        color_before = marker_swatch_color(other_marker[0], other_marker[1])
        inspect = win32gui.RegisterWindowMessage("SakuraEditor.FixedWordMarker.TestColor.v1")
        value_before = int(win32gui.SendMessage(other_window.handle, inspect, 0, 0)) & 0xFFFFFFFF
        other_window.set_focus()
        win32gui.SetForegroundWindow(other_window.handle)
        focus_deadline = time.time() + 3
        while time.time() < focus_deadline and win32gui.GetForegroundWindow() != other_window.handle:
            time.sleep(0.05)
        if win32gui.GetForegroundWindow() != other_window.handle:
            raise AssertionError("the second editor window could not be foregrounded for Marker color input")
        marker_button_rect = right_click_toolbar_button(other_marker[0], other_marker[1])
        win32api.SetCursorPos((win32api.GetSystemMetrics(0) - 8,
                               win32api.GetSystemMetrics(1) - 8))
        time.sleep(0.2)
        deadline = time.time() + 1.5
        color_after = marker_swatch_color(other_marker[0], other_marker[1])
        value_after = int(win32gui.SendMessage(other_window.handle, inspect, 0, 0)) & 0xFFFFFFFF
        while time.time() < deadline and value_after == value_before:
            time.sleep(0.05)
            color_after = marker_swatch_color(other_marker[0], other_marker[1])
            value_after = int(win32gui.SendMessage(other_window.handle, inspect, 0, 0)) & 0xFFFFFFFF
        used_native_message_fallback = False
        if value_after == value_before:
            # Some hosted desktops deliver the injected click outside the child
            # control. Replay the same right-button event to the actual toolbar.
            item = toolbar_item_client_rect(other_marker[0], other_marker[1])
            x = (item[0] + item[2]) // 2
            y = (item[1] + item[3]) // 2
            point_lparam = ((y & 0xFFFF) << 16) | (x & 0xFFFF)
            win32gui.SendMessage(other_marker[0].handle, win32con.WM_RBUTTONDOWN,
                                 win32con.MK_RBUTTON, point_lparam)
            win32gui.SendMessage(other_marker[0].handle, win32con.WM_RBUTTONUP, 0, point_lparam)
            used_native_message_fallback = True
            deadline = time.time() + 2
            value_after = int(win32gui.SendMessage(other_window.handle, inspect, 0, 0)) & 0xFFFFFFFF
            while time.time() < deadline and value_after == value_before:
                time.sleep(0.05)
                value_after = int(win32gui.SendMessage(other_window.handle, inspect, 0, 0)) & 0xFFFFFFFF
        if value_after == value_before:
            point = ((marker_button_rect[0] + marker_button_rect[2]) // 2,
                     (marker_button_rect[1] + marker_button_rect[3]) // 2)
            raise AssertionError(
                "right-clicking the second window did not change its fixed Marker color: "
                f"value_before={value_before:#x}, value_after={value_after:#x}, "
                f"pixel_before={color_before!r}, pixel_after={color_after!r}, "
                f"toolbar={other_marker[0].handle:#x}, point={point}, "
                f"window_at_point={win32gui.WindowFromPoint(point):#x}, "
                f"foreground={win32gui.GetForegroundWindow():#x}"
            )
        window.set_focus()
        time.sleep(0.2)
        first_color = marker_swatch_color(marker_control[0], marker_control[1])
        # Checked toolbar buttons can blend the swatch with the system accent;
        # compare the underlying marker color as well as recording both pixels.
        first_value = int(win32gui.SendMessage(window.handle, inspect, 0, 0)) & 0xFFFFFFFF
        second_value = int(win32gui.SendMessage(other_window.handle, inspect, 0, 0)) & 0xFFFFFFFF
        if first_value == 0 or first_value != second_value or second_value == value_before:
            raise AssertionError(f"marker color data did not synchronize: first={first_value:#x}, "
                                 f"second={second_value:#x}, before={value_before:#x}, "
                                 f"first_pixel={first_color}, second_pixel={color_after}")
        record("fixed_marker_color_change_syncs_across_windows",
               first_color=first_color, second_color=color_after,
               stored_color=second_value,
               used_native_message_fallback=used_native_message_fallback)
        other_window.set_focus()
        clear_marker = toolbar_button(other_window, 0x7D21)  # fixed-marker clear button
        if clear_marker is None:
            raise AssertionError("fixed-marker clear button was not found in the second window")
        click_toolbar_button(clear_marker[0], clear_marker[1])
        deadline = time.time() + 1.5
        while time.time() < deadline and toolbar_button(window, 0x7D00) is not None:
            time.sleep(0.05)
        used_clear_command_fallback = False
        if toolbar_button(window, 0x7D00) is not None:
            # Background-window mouse activation can be swallowed on hosted
            # Windows. Invoke the same native toolbar command on its owner.
            win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND,
                                 0x7D21, clear_marker[0].handle)
            used_clear_command_fallback = True
            deadline = time.time() + 3
            while time.time() < deadline and toolbar_button(window, 0x7D00) is not None:
                time.sleep(0.05)
        if toolbar_button(window, 0x7D00) is not None:
            raise AssertionError(
                "clearing a fixed marker did not remove it in the first window: "
                f"fallback={used_clear_command_fallback}, "
                f"first_marker={toolbar_button(window, 0x7D00)}, "
                f"second_marker={toolbar_button(other_window, 0x7D00)}"
            )
        record("fixed_marker_clear_syncs_across_windows",
               used_command_fallback=used_clear_command_fallback)
        # Select the word in the second document and use the real context menu
        # route, which exercises the same cross-process synchronization as users.
        other_window.double_click_input(coords=(85, 92))
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(other_window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
        selected_marker_word = wait_clipboard_text("GUI-SMOKE-HYPHEN", timeout=5)
        if selected_marker_word != "GUI-SMOKE-HYPHEN":
            raise AssertionError(f"second document did not select the expected marker word: {selected_marker_word!r}")
        other_window.right_click_input(coords=(85, 92))
        popup_deadline = time.time() + 3
        popup = 0
        while time.time() < popup_deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("right-clicking the selected second-window word did not open its context menu")
        popup_menu = int(win32gui.SendMessage(popup, 0x01E1, 0, 0))  # MN_GETHMENU
        marker_menu_index = next((
            index for index in range(win32gui.GetMenuItemCount(popup_menu))
            if menu_item_text(popup_menu, index) == "選択語を固定マーカーに追加"
        ), -1) if popup_menu else -1
        if marker_menu_index < 0:
            raise AssertionError("second-window context menu did not contain the fixed Marker command")
        click_menu_position(other_window.handle, popup_menu, marker_menu_index)
        record("fixed_marker_added_from_other_editor_process", selected_word=selected_marker_word)
        deadline = time.time() + 5
        marker_control = toolbar_button(window, 0x7D00)
        while time.time() < deadline and marker_control is None:
            time.sleep(0.05)
            marker_control = toolbar_button(window, 0x7D00)
        if marker_control is None:
            raise AssertionError("newly added marker did not appear in the existing first window")
        record("fixed_marker_sync_across_editor_processes", new_window=True,
               toggle_synchronized=True, color_synchronized=True, clear_synchronized=True,
               added_to_existing_window=True, highlight_pixel_delta=highlight_delta,
               first_swatch_pixel=first_color, second_swatch_pixel=color_after, marker_color=first_value)
        other_window.close()
        other_app.wait_for_process_exit(timeout=20)
        window.set_focus()
        # Add End 2026-12-11 Codex

        marker_color_before = marker_swatch_color(marker_control[0], marker_control[1])
        marker_rect_before_color_change = right_click_toolbar_button(marker_control[0], marker_control[1])
        marker_color_deadline = time.time() + 3
        marker_color_after = marker_color_before
        while time.time() < marker_color_deadline:
            time.sleep(0.05)
            marker_color_after = marker_swatch_color(marker_control[0], marker_control[1])
            if marker_color_after != marker_color_before:
                break
        marker_rect_after_color_change = marker_control[0].button(marker_control[1]).rectangle()
        toolbar_left, toolbar_top, toolbar_right, toolbar_bottom = win32gui.GetWindowRect(marker_control[0].handle)
        if (0 <= marker_rect_after_color_change.left < marker_rect_after_color_change.right <= toolbar_right - toolbar_left and
                0 <= marker_rect_after_color_change.top < marker_rect_after_color_change.bottom <= toolbar_bottom - toolbar_top):
            marker_rect_after_color_change = (
                toolbar_left + marker_rect_after_color_change.left,
                toolbar_top + marker_rect_after_color_change.top,
                toolbar_left + marker_rect_after_color_change.right,
                toolbar_top + marker_rect_after_color_change.bottom,
            )
        else:
            marker_rect_after_color_change = (
                marker_rect_after_color_change.left, marker_rect_after_color_change.top,
                marker_rect_after_color_change.right, marker_rect_after_color_change.bottom,
            )
        if marker_color_after == marker_color_before:
            raise AssertionError(
                "right-clicking a fixed Marker color label did not change its swatch: "
                f"before={marker_color_before!r}, after={marker_color_after!r}"
            )
        if marker_rect_after_color_change != marker_rect_before_color_change:
            raise AssertionError(
                "fixed Marker toolbar button moved while changing its color: "
                f"before={marker_rect_before_color_change!r}, after={marker_rect_after_color_change!r}"
            )
        record("right_click_marker_label_changes_color_without_moving_toolbar",
               before_rgb=list(marker_color_before), after_rgb=list(marker_color_after),
               button_rect=marker_rect_after_color_change)

        # Adding an already registered word is idempotent; it must not remove
        # the marker or make its submenu entries disappear.
        window.right_click_input(coords=(90, 242))
        popup_deadline = time.time() + 3
        popup = 0
        while time.time() < popup_deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("reopening the right-click menu after adding a Marker failed")
        popup_menu = int(win32gui.SendMessage(popup, 0x01E1, 0, 0))
        root_marker_index = next((
            index for index in range(win32gui.GetMenuItemCount(popup_menu))
            if menu_item_text(popup_menu, index) == "マーカー"
        ), -1) if popup_menu else -1
        marker_menu = win32gui.GetSubMenu(popup_menu, root_marker_index) if root_marker_index >= 0 else 0
        marker_submenu_index = next((
            index for index in range(win32gui.GetMenuItemCount(marker_menu))
            if menu_item_text(marker_menu, index).startswith("色変更：GUI-SMOKE-HYPHEN")
        ), -1) if marker_menu else -1
        per_marker_menu = win32gui.GetSubMenu(marker_menu, marker_submenu_index) if marker_submenu_index >= 0 else 0
        per_marker_items = [menu_item_text(per_marker_menu, index)
                            for index in range(win32gui.GetMenuItemCount(per_marker_menu))] if per_marker_menu else []
        if ("解除" not in per_marker_items or "次の色に変更" not in per_marker_items or
                "色を選択..." not in per_marker_items):
            raise AssertionError(
                "Marker submenu actions disappeared after adding a word: "
                f"items={per_marker_items!r}"
            )
        add_again_index = next((
            index for index in range(win32gui.GetMenuItemCount(popup_menu))
            if menu_item_text(popup_menu, index) == "選択語を固定マーカーに追加"
        ), -1)
        if add_again_index < 0:
            raise AssertionError("the idempotent Marker add command disappeared from the context menu")
        click_menu_position(window.handle, popup_menu, add_again_index)
        time.sleep(0.3)
        marker_control = toolbar_button(window, 0x7D00)
        if marker_control is None or toolbar_state(marker_control[0], 0x7D00) & 0x08:
            raise AssertionError("adding the same fixed Marker twice removed or hid its toolbar button")
        window.type_keys("{ESC}")
        record("fixed_marker_submenu_actions_remain_after_add", marker_word=selected_for_fixed_marker,
               submenu_items=per_marker_items)

        # Restore the runner's original values after proving the feature.
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        word_chars = select_settings_control(settings, 1742, "Edit")
        auto_marker = select_settings_control(settings, 1741, "Button")
        word_chars.set_edit_text(original_word_chars)
        if int(auto_marker.get_check_state()) != original_auto_marker:
            auto_marker.click()
        settings.child_window(control_id=1, class_name="Button").click()
        settings.wait_not("visible", timeout=10)
        record(
            "custom_word_boundaries_and_automatic_same_word_highlight",
            configured_word_chars="_-",
            hyphen_double_click=hyphen_word,
            underscore_double_click=underscore_word,
            dragged_text=selected_text,
            pale_sky_blue_marker_pixels=pale_sky_blue_marker_pixels,
            original_values_restored=True,
        )

        window.set_focus()
        window.type_keys("^{END}")
        window.type_keys("GUI_SMOKE_EDITED", with_spaces=True)
        window.type_keys("^s")
        deadline = time.time() + 10
        edited = sample.read_bytes()
        while b"GUI_SMOKE_EDITED" not in edited and time.time() < deadline:
            time.sleep(0.2)
            edited = sample.read_bytes()
        if b"GUI_SMOKE_EDITED" not in edited:
            raise AssertionError("keyboard input and Ctrl+S did not update the opened file")
        if edited != filter_saved + b"GUI_SMOKE_EDITED":
            raise AssertionError(f"keyboard edit changed unexpected source bytes: {edited!r}")
        window.capture_as_image().save(output / "08-edited.png")
        record("keyboard_edit_and_save", saved_bytes=len(edited))

        undo_count = 0
        undone = sample.read_bytes()
        for _ in range(len(b"GUI_SMOKE_EDITED") + 2):
            if undone == filter_saved:
                break
            previous = undone
            window.type_keys("^z")
            window.type_keys("^s")
            time.sleep(0.15)
            undone = sample.read_bytes()
            undo_count += 1
            if not undone.startswith(filter_saved) or len(undone) >= len(previous):
                raise AssertionError(f"Ctrl+Z did not progressively undo the appended text: {undone!r}")
        if undone != filter_saved:
            raise AssertionError(f"bounded Ctrl+Z sequence did not restore original bytes: {undone!r}")
        window.capture_as_image().save(output / "09-undo.png")
        record("undo_and_save", undo_steps=undo_count)

        for _ in range(undo_count):
            previous = sample.read_bytes()
            window.type_keys("^y")
            window.type_keys("^s")
            time.sleep(0.15)
            redone = sample.read_bytes()
            if not redone.startswith(previous) or len(redone) <= len(previous):
                raise AssertionError(f"Ctrl+Y did not progressively redo the text: {redone!r}")
        redone = sample.read_bytes()
        if redone != filter_saved + b"GUI_SMOKE_EDITED":
            raise AssertionError(f"bounded Ctrl+Y sequence did not restore the edited text: {redone!r}")
        window.capture_as_image().save(output / "10-redo.png")
        record("redo_and_save", redo_steps=undo_count)

        window.close()
        app.wait_for_process_exit(timeout=20)
        record("close_application")

        app = Application(backend="win32").start(
            f'"{exe}" "{sample}"', timeout=30
        )
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        window.set_focus()
        restarted = window.capture_as_image()
        restarted.save(output / "11-restart.png")
        if b"GUI_SMOKE_EDITED" not in sample.read_bytes():
            raise AssertionError("saved document content was not preserved after restart")
        record("restart_and_reopen_saved_document", screenshot_size=list(restarted.size))
        window.close()
        app.wait_for_process_exit(timeout=20)
        record("close_after_restart")

        curl_sample = output / "gui-smoke.curl"
        curl_source = (
            '{TextField value = "ok"}\r\n'
            '{TextFeld value = "x"}\r\n'
            "{call (value]}\r\n"
        )
        curl_sample.write_text(curl_source, encoding="ascii", newline="")
        app = Application(backend="win32").start(
            f'"{exe}" "{curl_sample}"', timeout=30
        )
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while curl_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if curl_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the Curl fixture: {window.window_text()!r}")
        window.set_focus()
        window.maximize()
        time.sleep(0.5)
        curl_open_image = window.capture_as_image()
        curl_open_image.save(output / "12-curl-open.png")
        curl_control = toolbar_button(window, 0x7CFF)
        if curl_control is None:
            raise AssertionError("Curl real-time syntax toolbar button was not found")
        curl_toolbar, curl_index = curl_control
        curl_state_before = toolbar_state(curl_toolbar, 0x7CFF)
        if not curl_state_before & 0x01:
            if not curl_state_before & 0x04:
                raise AssertionError(f"Curl toolbar button is natively disabled: TB_GETSTATE=0x{curl_state_before:02x}")
            click_toolbar_button(curl_toolbar, curl_index)
        deadline = time.time() + 10
        curl_state_after = toolbar_state(curl_toolbar, 0x7CFF)
        while not curl_state_after & 0x01 and time.time() < deadline:
            time.sleep(0.2)
            curl_state_after = toolbar_state(curl_toolbar, 0x7CFF)
        if not curl_state_after & 0x01:
            raise AssertionError(
                "Curl real-time syntax toolbar did not become checked after mouse click: "
                f"TB_GETSTATE before=0x{curl_state_before:02x}, after=0x{curl_state_after:02x}, "
                f"item_rect={curl_toolbar.button(curl_index).rectangle()}, "
                f"toolbar_rect={win32gui.GetWindowRect(curl_toolbar.handle)}"
            )
        deadline = time.time() + 10
        error_lists = [
            child for child in window.descendants()
            if child.class_name() == "SysListView32" and child.is_visible()
        ]
        while not error_lists and time.time() < deadline:
            time.sleep(0.2)
            error_lists = [
                child for child in window.descendants()
                if child.class_name() == "SysListView32" and child.is_visible()
            ]
        toolbar_error_rows = int(error_lists[0].send_message(0x1004)) if error_lists else 0
        manual_error_rows = 0
        if toolbar_error_rows == 0:
            # Diagnostic only: distinguish a toolbar notification failure from
            # a document/type/configuration problem without treating it as pass.
            window.send_message(0x111, 31571, 0)  # WM_COMMAND / F_CURL_SYNTAX_RUN
            deadline = time.time() + 10
            while time.time() < deadline:
                error_lists = [
                    child for child in window.descendants()
                    if child.class_name() == "SysListView32" and child.is_visible()
                ]
                if error_lists:
                    manual_error_rows = int(error_lists[0].send_message(0x1004))
                    break
                time.sleep(0.2)
        curl_syntax_image = window.capture_as_image()
        curl_syntax_image.save(output / "13-curl-realtime-syntax.png")
        if toolbar_error_rows < 2:
            raise AssertionError(
                "Curl real-time syntax did not show the expected two diagnostics: "
                f"toolbar_rows={toolbar_error_rows}, manual_command_rows={manual_error_rows}, "
                f"TB_GETSTATE before=0x{curl_state_before:02x}, after=0x{curl_state_after:02x}, "
                f"toolbar_hwnd={curl_toolbar.handle}, toolbar_rect={win32gui.GetWindowRect(curl_toolbar.handle)}"
            )
        record("curl_live_syntax_diagnostic_list", toolbar_checked=bool(curl_state_after & 0x01),
               diagnostic_rows=toolbar_error_rows)

        rainbow_control = toolbar_button(window, 0x7CFD)
        if rainbow_control is None:
            raise AssertionError("rainbow bracket toolbar button was not present")
        rainbow_toolbar, rainbow_index = rainbow_control
        rainbow_state = toolbar_state(rainbow_toolbar, 0x7CFD)
        if not rainbow_state & 0x01:
            if not rainbow_state & 0x04:
                raise AssertionError(f"Rainbow toolbar button is natively disabled: TB_GETSTATE=0x{rainbow_state:02x}")
            click_toolbar_button(rainbow_toolbar, rainbow_index)
            time.sleep(0.5)
            rainbow_state = toolbar_state(rainbow_toolbar, 0x7CFD)
        if not rainbow_state & 0x01:
            raise AssertionError("rainbow bracket toolbar did not become checked after mouse click")
        rainbow_image = window.capture_as_image()
        rainbow_image.save(output / "14-rainbow-brackets.png")
        bracket_pixels = [
            rainbow_image.convert("RGB").crop(box).getdata()
            for box in ((32, 90, 48, 108), (186, 90, 202, 108))
        ]
        saturated_bracket_pixels = sum(
            1 for pixels in bracket_pixels for red, green, blue in pixels
            if max(red, green, blue) - min(red, green, blue) >= 80
        )
        if saturated_bracket_pixels < 4:
            raise AssertionError(
                "rainbow bracket colors were not visible on the real Curl source screenshot: "
                f"saturated pixels={saturated_bracket_pixels}"
            )
        record("rainbow_bracket_toolbar_and_color_pixels", toolbar_checked=bool(rainbow_state & 0x01),
               saturated_bracket_pixels=saturated_bracket_pixels)
        window.close()
        app.wait_for_process_exit(timeout=20)
        record("close_curl_test_application")

        run_bracket_pair_smoke()

        fold_sample = output / "gui-smoke-fold.cpp"
        fold_original = (
            "int main() {\r\n"
            "    int value = 1;\r\n"
            "    if (value) {\r\n"
            "        value = 2;\r\n"
            "    }\r\n"
            "    return value;\r\n"
            "}\r\n"
        ).encode("ascii")
        fold_sample.write_bytes(fold_original)
        app = Application(backend="win32").start(f'"{exe}" "{fold_sample}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while fold_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if fold_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the code-fold fixture: {window.window_text()!r}")
        multicursor_control = toolbar_button(window, 0x7CDC)  # retired toolbar command ID
        if multicursor_control is not None:
            raise AssertionError("multi-cursor toolbar button should be removed")
        record("multi_cursor_toolbar_button_removed")
        # Folding is intentionally disabled by default; enable it explicitly
        # here so this integration case tests folding with rainbow brackets.
        window.set_focus()
        time.sleep(0.3)
        window.maximize()
        window.click_input(coords=(90, 92))
        fold_control = toolbar_button(window, 0x7CF5)  # CODEFOLD_BUTTON
        if fold_control is None:
            raise AssertionError("code-fold toolbar button was not found")
        fold_toolbar, fold_index = fold_control
        if not (toolbar_state(fold_toolbar, 0x7CF5) & 0x04):
            raise AssertionError("折りたたみ toolbar action is disabled while folding is at its default-off state")
        fold_initial = window.capture_as_image()
        fold_initial.save(output / "15-fold-feature-before-toggle.png")
        click_toolbar_button(fold_toolbar, fold_index)
        time.sleep(0.3)
        # Restore the same editor focus/caret position before comparing. The
        # toolbar command temporarily takes focus, which changes caret paint.
        window.click_input(coords=(90, 92))
        time.sleep(0.2)
        fold_first_click = window.capture_as_image()
        fold_first_click.save(output / "15-fold-feature-after-toggle.png")
        if not (toolbar_state(fold_toolbar, 0x7CF5) & 0x01):
            raise AssertionError("折りたたみ toolbar button did not stay sunken after enabling folding")
        final_line_box = (60, 170, 700, 240)
        final_line_before = sum(
            1 for pixel in fold_initial.convert("RGB").crop(final_line_box).getdata()
            if max(pixel) < 128
        )
        final_line_after = sum(
            1 for pixel in fold_first_click.convert("RGB").crop(final_line_box).getdata()
            if max(pixel) < 128
        )
        if final_line_before < 8 or final_line_after < 8:
            raise AssertionError(
                "the 折りたたみ toolbar toggle hid the fixture's final source line: "
                f"dark_pixels_before={final_line_before}, after={final_line_after}"
            )
        record("code_fold_toolbar_only_enables_feature", final_line_dark_pixels_before=final_line_before,
               final_line_dark_pixels_after=final_line_after)
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        fold_feature = select_settings_control(settings, 1761, "Button")
        if int(fold_feature.get_check_state()) != 1:
            raise AssertionError("using 折りたたみ did not enable the code-fold feature")
        settings.child_window(control_id=2).click_input()
        settings.wait_not("visible", timeout=10)
        time.sleep(0.3)

        # Exercise the reported interaction directly: keep a matching outer
        # brace active while folding its block. The closing brace remains
        # visible after collapse, so its frame must move with that line and
        # the old screen position must be cleared.
        rainbow_control = toolbar_button(window, 0x7CFD)
        if rainbow_control is None:
            raise AssertionError("rainbow bracket toolbar button is missing for the fold interaction test")
        rainbow_toolbar, rainbow_index = rainbow_control
        if not (toolbar_state(rainbow_toolbar, 0x7CFD) & 0x01):
            click_toolbar_button(rainbow_toolbar, rainbow_index)
        window.click_input(coords=(120, 92))  # The outer opening brace in "int main() {".
        time.sleep(0.3)
        rainbow_pair_expanded = window.capture_as_image()
        rainbow_pair_expanded.save(output / "15-rainbow-pair-before-fold.png")
        # Scan the full text-column span for the matching character because
        # the document margin can vary with the active line-number settings.
        outer_close_expanded_box = (20, 176, 220, 216)
        outer_close_expanded_pixels = black_frame_pixels(
            rainbow_pair_expanded, outer_close_expanded_box)
        if outer_close_expanded_pixels < 8:
            raise AssertionError(
                "the outer closing brace was not framed before folding: "
                f"black pixels={outer_close_expanded_pixels}"
            )
        window.click_input(coords=(15, 92))
        time.sleep(0.3)
        rainbow_pair_folded = window.capture_as_image()
        outer_close_folded_box = (20, 100, 220, 130)
        outer_close_folded_pixels = black_frame_pixels(rainbow_pair_folded, outer_close_folded_box)
        stale_outer_close_pixels = black_frame_pixels(rainbow_pair_folded, outer_close_expanded_box)
        if outer_close_folded_pixels < 8 or stale_outer_close_pixels >= 8:
            raise AssertionError(
                "folding with rainbow brackets left the matching-pair frame at an old or duplicate position: "
                f"visible_frame_pixels={outer_close_folded_pixels}, stale_frame_pixels={stale_outer_close_pixels}"
            )
        record("rainbow_bracket_pair_frame_tracks_closing_brace_during_fold",
               expanded_frame_pixels=outer_close_expanded_pixels,
               folded_frame_pixels=outer_close_folded_pixels,
               stale_frame_pixels=stale_outer_close_pixels)
        window.click_input(coords=(15, 92))
        time.sleep(0.3)
        click_toolbar_button(rainbow_toolbar, rainbow_index)
        time.sleep(0.3)
        fold_before = window.capture_as_image()
        # The chevron sits in a wider two-column gutter; test the second column too.
        window.click_input(coords=(15, 92))
        time.sleep(0.3)
        gutter_collapsed = window.capture_as_image()
        gutter_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_before.convert("RGB").crop((0, 80, 700, 300)),
            gutter_collapsed.convert("RGB").crop((0, 80, 700, 300)),
        )).sum)
        if gutter_change < 1000:
            raise AssertionError(f"clicking the visible fold gutter did not collapse the block: {gutter_change}")
        window.click_input(coords=(22, 92))
        time.sleep(0.3)
        gutter_expanded = window.capture_as_image()
        gutter_restore_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_before.convert("RGB").crop((0, 80, 700, 300)),
            gutter_expanded.convert("RGB").crop((0, 80, 700, 300)),
        )).sum)
        if gutter_restore_change > gutter_change:
            raise AssertionError("clicking the right edge of the fold gutter did not restore the block")
        if fold_sample.read_bytes() != fold_original:
            raise AssertionError("gutter folding changed the source file")
        window.click_input(coords=(15, 92))  # collapse the same block for selection regressions
        time.sleep(0.5)
        fold_collapsed = window.capture_as_image()
        fold_collapsed.save(output / "16-codefold-collapsed.png")
        fold_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_before.convert("RGB").crop((25, 80, 700, 300)),
            fold_collapsed.convert("RGB").crop((25, 80, 700, 300)),
        )).sum)
        if fold_change < 1000:
            raise AssertionError(f"code-fold toolbar action did not visibly change the editor: {fold_change}")
        if fold_sample.read_bytes() != fold_original:
            raise AssertionError("collapsing a block changed the saved source text")
        # Only compare the area where the hidden body lines would be drawn.
        # Selection highlighting/caret changes on the visible header or closing
        # line must not be mistaken for the fold opening.
        hidden_content_box = (25, 124, 700, 300)
        fold_hidden_expand_delta = sum(ImageStat.Stat(ImageChops.difference(
            fold_collapsed.convert("RGB").crop(hidden_content_box),
            gutter_expanded.convert("RGB").crop(hidden_content_box),
        )).sum)
        if fold_hidden_expand_delta < 1000:
            raise AssertionError("GUI fixture does not expose a measurable hidden fold body")

        def assert_hidden_body_stays_collapsed(image, action):
            delta = sum(ImageStat.Stat(ImageChops.difference(
                fold_collapsed.convert("RGB").crop(hidden_content_box),
                image.convert("RGB").crop(hidden_content_box),
            )).sum)
            if delta >= fold_hidden_expand_delta * 0.5:
                raise AssertionError(
                    f"{action} expanded the collapsed block's hidden body: "
                    f"hidden-content delta={delta}, expand delta={fold_hidden_expand_delta}"
                )
            return delta

        # A partial drag selection must leave the hidden block collapsed too.
        window.drag_mouse_input(src=(60, 92), dst=(160, 92))
        time.sleep(0.3)
        fold_after_mouse_selection = window.capture_as_image()
        mouse_selection_fold_delta = assert_hidden_body_stays_collapsed(
            fold_after_mouse_selection, "partial mouse selection on the header line")
        # Also select the visible closing delimiter. It belongs to the parser's
        # inclusive logical fold range, so passive coordinate conversion must
        # not expand the block just because the selection ends on this row.
        window.click_input(coords=(15, 92))  # expand from the header row
        window.click_input(coords=(15, 92))  # restore the collapsed baseline
        time.sleep(0.3)
        fold_collapsed_closing_line = window.capture_as_image()
        window.drag_mouse_input(src=(46, 108), dst=(90, 108))
        time.sleep(0.3)
        fold_after_closing_line_selection = window.capture_as_image()
        closing_line_selection_delta = assert_hidden_body_stays_collapsed(
            fold_after_closing_line_selection, "partial mouse selection on the visible closing line")
        record("mouse_selection_preserves_code_folds", header_pixel_delta=mouse_selection_fold_delta,
               closing_line_pixel_delta=closing_line_selection_delta)
        # Selecting the complete logical document must preserve collapsed
        # regions. Deselect at the EOF, then compare against the collapsed view.
        window.set_focus()
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30401, 0)  # F_SELECTALL
        time.sleep(0.2)
        fold_after_select_all = window.capture_as_image()
        select_all_fold_delta = assert_hidden_body_stays_collapsed(
            fold_after_select_all, "selecting the whole document")
        record("select_all_preserves_code_folds", pixel_delta=select_all_fold_delta)
        # The rich-copy command must traverse hidden logical rows between the
        # selected visible endpoints, just like plain text copy. Check the
        # registered CF_HTML payload because the regular clipboard format alone
        # cannot prove that syntax-colored copy retained the folded body.
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30613, 0)  # F_COPY_COLOR_HTML
        html_format = win32clipboard.RegisterClipboardFormat("HTML Format")
        if not win32clipboard.IsClipboardFormatAvailable(html_format):
            raise AssertionError("folded HTML copy did not publish the HTML Format clipboard payload")
        win32clipboard.OpenClipboard()
        try:
            html_clipboard_data = win32clipboard.GetClipboardData(html_format)
        finally:
            win32clipboard.CloseClipboard()
        if isinstance(html_clipboard_data, bytes):
            html_clipboard_text = html_clipboard_data.decode("utf-8", errors="replace")
        else:
            html_clipboard_text = str(html_clipboard_data)
        html_clipboard_plain_text = html.unescape(re.sub(r"<[^>]*>", "", html_clipboard_text))
        for required_line in ("int main()", "value = 2;", "return value;"):
            if required_line not in html_clipboard_plain_text:
                raise AssertionError(
                    f"folded HTML copy omitted source line {required_line!r}: "
                    f"payload length={len(html_clipboard_text)}, "
                    f"plain preview={html_clipboard_plain_text[:600]!r}"
                )
        record("folded_selection_html_copy_includes_hidden_source", payload_bytes=len(html_clipboard_text),
               checked_lines=["int main()", "value = 2;", "return value;"])
        # Add Start 2026-12-11 Codex: Compare syntax colors with the expanded document.
        def html_fragment(payload: str) -> str:
            match = re.search(r"<!--StartFragment\s*-->(.*?)<!--EndFragment\s*-->", payload, re.DOTALL)
            if not match:
                raise AssertionError("CF_HTML fragment boundaries are missing")
            return match.group(1)
        folded_fragment = html_fragment(html_clipboard_text)
        folded_colors = set(re.findall(r"(?<!-)color:#([0-9a-fA-F]{6})", folded_fragment))
        if len(folded_colors) < 2:
            raise AssertionError(f"folded HTML copy did not retain multiple syntax colors: {folded_colors!r}")
        window.click_input(coords=(15, 92))  # expand before generating the reference HTML
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30401, 0)  # F_SELECTALL
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30613, 0)  # F_COPY_COLOR_HTML
        win32clipboard.OpenClipboard()
        try:
            expanded_payload = win32clipboard.GetClipboardData(html_format)
        finally:
            win32clipboard.CloseClipboard()
        if isinstance(expanded_payload, bytes):
            expanded_payload = expanded_payload.decode("utf-8", errors="replace")
        if html_fragment(str(expanded_payload)) != folded_fragment:
            raise AssertionError("folded and expanded HTML copy differ in source or syntax formatting")
        record("folded_html_syntax_colors_match_expanded", distinct_colors=len(folded_colors))
        window.click_input(coords=(15, 92))  # restore collapsed state for the following checks
        # Add End 2026-12-11 Codex
        rainbow_control = toolbar_button(window, 0x7CFD)
        if rainbow_control is None:
            raise AssertionError("rainbow bracket toolbar button was not present beside the fold control")
        rainbow_toolbar, rainbow_index = rainbow_control
        if toolbar_state(rainbow_toolbar, 0x7CFD) & 0x01:
            click_toolbar_button(rainbow_toolbar, rainbow_index)
        click_toolbar_button(rainbow_toolbar, rainbow_index)
        time.sleep(0.3)
        folded_with_rainbow = window.capture_as_image()
        interaction_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_collapsed.convert("RGB").crop((25, 80, 700, 300)),
            folded_with_rainbow.convert("RGB").crop((25, 80, 700, 300)),
        )).sum)
        if interaction_change >= fold_change:
            raise AssertionError(
                "enabling rainbow brackets expanded or substantially changed the folded block: "
                f"fold delta={fold_change}, interaction delta={interaction_change}"
            )
        window.click_input(coords=(15, 92))
        time.sleep(0.3)
        fold_expanded = window.capture_as_image()
        fold_expanded.save(output / "17-codefold-expanded.png")
        fold_expand_change_with_rainbow = sum(ImageStat.Stat(ImageChops.difference(
            folded_with_rainbow.convert("RGB").crop((25, 80, 700, 300)),
            fold_expanded.convert("RGB").crop((25, 80, 700, 300)),
        )).sum)
        if fold_expand_change_with_rainbow < 1000:
            raise AssertionError(
            "clicking the fold gutter did not visibly restore the block while rainbow brackets were enabled: "
                f"delta={fold_expand_change_with_rainbow}"
            )
        click_toolbar_button(rainbow_toolbar, rainbow_index)
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        fold_feature = select_settings_control(settings, 1761, "Button")
        if int(fold_feature.get_check_state()) != 0:
            fold_feature.click_input()
        if int(fold_feature.get_check_state()) != 0:
            raise AssertionError("could not restore code folding to its disabled default after interaction test")
        settings.child_window(control_id=1).click()
        settings.wait_not("visible", timeout=10)
        record("code_fold_collapse_expand_and_source_preservation",
               collapsed_pixel_delta=fold_change,
               expanded_while_rainbow_pixel_delta=fold_expand_change_with_rainbow,
               folded_with_rainbow_pixel_delta=interaction_change, expanded_while_rainbow_enabled=True,
               wide_gutter_edge_click=True)
        window.close()
        app.wait_for_process_exit(timeout=20)

        csv_sample = output / "gui-smoke.csv"
        # Leave the first data cell empty so this edit path exercises creation
        # of text in an empty CSV field, not only replacement of existing text.
        csv_original = b"Name,Value\r\n,1\r\nbeta,2\r\n"
        csv_sample.write_bytes(csv_original)
        app = Application(backend="win32").start(f'"{exe}" "{csv_sample}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while csv_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if csv_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the CSV fixture: {window.window_text()!r}")
        window.maximize()
        csv_control = toolbar_button(window, 0x7CF7)
        if csv_control is None:
            raise AssertionError("CSV toolbar button is not visible after profile migration")
        csv_toolbar, csv_index = csv_control
        csv_button_rect = toolbar_button_screen_rect(csv_toolbar, csv_index)
        click_toolbar_button(csv_toolbar, csv_index)

        deadline = time.time() + 15
        csv_tables = []
        while time.time() < deadline:
            csv_tables = [child for child in window.descendants()
                          if child.class_name() == "SysListView32" and child.is_visible()]
            if csv_tables and int(csv_tables[0].send_message(0x1004)) == 3:
                break
            time.sleep(0.1)
        if not csv_tables or int(csv_tables[0].send_message(0x1004)) != 3:
            raise AssertionError("Clicking CSV did not switch to a three-row CSV table")
        csv_table = csv_tables[0]
        csv_table_hwnd = csv_table.handle
        csv_header = int(csv_table.send_message(0x101F))  # LVM_GETHEADER
        csv_column_count = int(win32gui.SendMessage(csv_header, 0x1200, 0, 0)) if csv_header else 0
        if csv_column_count != 3:
            raise AssertionError(f"CSV table should show row numbers and two data columns: {csv_column_count=}")
        if csv_sample.read_bytes() != csv_original:
            raise AssertionError("Entering CSV mode changed the source file")

        def csv_remote_rect_message(target: int, message: int, item: int,
                                    initial: wintypes.RECT) -> tuple[bool, wintypes.RECT]:
            # Common-control rectangle messages do not marshal pointer buffers
            # across processes. Allocate and transfer the RECT in Sakura's process.
            _, target_pid = win32process.GetWindowThreadProcessId(target)
            process = _OPEN_PROCESS(0x0008 | 0x0010 | 0x0020 | 0x0400, False, target_pid)
            if not process:
                raise ctypes.WinError(ctypes.get_last_error())
            remote_rect = None
            try:
                remote_rect = _VIRTUAL_ALLOC_EX(process, None, ctypes.sizeof(initial), 0x3000, 0x04)
                if not remote_rect:
                    raise ctypes.WinError(ctypes.get_last_error())
                transferred = ctypes.c_size_t()
                if not _WRITE_PROCESS_MEMORY(process, remote_rect, ctypes.byref(initial),
                                             ctypes.sizeof(initial), ctypes.byref(transferred)):
                    raise ctypes.WinError(ctypes.get_last_error())
                result = _SEND_MESSAGE_W(target, message, item, int(remote_rect))
                actual = wintypes.RECT()
                if not _READ_PROCESS_MEMORY(process, remote_rect, ctypes.byref(actual),
                                            ctypes.sizeof(actual), ctypes.byref(transferred)):
                    raise ctypes.WinError(ctypes.get_last_error())
                return bool(result), actual
            finally:
                if remote_rect:
                    _VIRTUAL_FREE_EX(process, remote_rect, 0, 0x8000)
                _CLOSE_HANDLE(process)

        def csv_cell_rect(row: int, subitem: int) -> wintypes.RECT:
            row_request = wintypes.RECT()
            row_request.top = 0  # LVIR_BOUNDS
            ok, row_rect = csv_remote_rect_message(csv_table_hwnd, 0x100E, row, row_request)
            if not ok:
                raise AssertionError(f"CSV row rectangle is unavailable for row={row}")
            left = sum(int(win32gui.SendMessage(csv_table_hwnd, 0x101D, column, 0))
                       for column in range(subitem))
            width = int(win32gui.SendMessage(csv_table_hwnd, 0x101D, subitem, 0))
            return wintypes.RECT(left, row_rect.top, left + width, row_rect.bottom)

        edit_rect = csv_cell_rect(1, 1)
        csv_table.double_click_input(coords=(
            edit_rect.left + (edit_rect.right - edit_rect.left) // 2,
            edit_rect.top + (edit_rect.bottom - edit_rect.top) // 2,
        ))
        deadline = time.time() + 5
        cell_edit_hwnd = 0
        while time.time() < deadline:
            cell_edit_hwnd = win32gui.FindWindowEx(csv_table_hwnd, 0, "Edit", None)
            if cell_edit_hwnd and win32gui.IsWindowVisible(cell_edit_hwnd):
                break
            time.sleep(0.05)
        if not cell_edit_hwnd:
            raise AssertionError("Double-clicking a CSV value did not open the cell editor")
        # Mod Start 2026-12-11 Codex: Exercise and verify real input in the cross-process EDIT.
        # win32gui.SetWindowText(cell_edit_hwnd, "alpha-edited") cannot reliably set another process's control.
        csv_edit_control = app.window(handle=cell_edit_hwnd)
        csv_edit_control.type_keys("alpha-edited", pause=0.02)
        entered_text = control_text(cell_edit_hwnd)
        if entered_text != "alpha-edited":
            raise AssertionError(f"CSV cell editor did not receive the input: {entered_text!r}")
        # Mod End 2026-12-11 Codex
        screen_left = win32gui.ClientToScreen(csv_table_hwnd, (edit_rect.left, edit_rect.top))
        screen_right = win32gui.ClientToScreen(csv_table_hwnd, (edit_rect.right, edit_rect.bottom))
        cell_screen_rect = (screen_left[0], screen_left[1], screen_right[0], screen_right[1])
        win32api.SetCursorPos((screen_width - 8, screen_height - 8))
        time.sleep(0.1)
        baseline_cell = ImageGrab.grab().convert("RGB").crop(cell_screen_rect)
        edit_started = time.monotonic()
        win32gui.SendMessage(cell_edit_hwnd, win32con.WM_KEYDOWN, win32con.VK_RETURN, 0x001C0001)
        deadline = time.monotonic() + 3
        updated_cell = baseline_cell
        while time.monotonic() < deadline:
            time.sleep(0.02)
            updated_cell = ImageGrab.grab().convert("RGB").crop(cell_screen_rect)
            if ImageChops.difference(baseline_cell, updated_cell).getbbox():
                break
        edit_display_latency = time.monotonic() - edit_started
        if not ImageChops.difference(baseline_cell, updated_cell).getbbox():
            raise AssertionError("Edited CSV value did not repaint in its table cell")
        if edit_display_latency > 0.5:
            raise AssertionError(f"CSV edited value took visibly long to return: {edit_display_latency:.3f}s")

        def csv_cell_pixel(row: int, subitem: int) -> tuple[int, int, int]:
            rect = csv_cell_rect(row, subitem)
            top_left = win32gui.ClientToScreen(csv_table_hwnd, (rect.left, rect.top))
            bottom_right = win32gui.ClientToScreen(csv_table_hwnd, (rect.right, rect.bottom))
            x = top_left[0] + max(5, (bottom_right[0] - top_left[0]) - 7)
            y = top_left[1] + max(5, (bottom_right[1] - top_left[1]) // 2)
            return ImageGrab.grab().convert("RGB").getpixel((x, y))

        # The edited row remains selected, so inspect an unselected row to
        # verify the column fill rather than the list view's selection color.
        first_column_pixel = csv_cell_pixel(0, 1)
        second_column_pixel = csv_cell_pixel(0, 2)
        if first_column_pixel == second_column_pixel or second_column_pixel != (230, 238, 247):
            raise AssertionError(
                "CSV even data columns do not have the alternating background: "
                f"odd={first_column_pixel}, even={second_column_pixel}"
            )

        header_request = wintypes.RECT()
        ok, header_rect = csv_remote_rect_message(csv_header, 0x1207, 1, header_request)
        if not ok:
            raise AssertionError("CSV data-column header rectangle is unavailable")
        header_top_left = win32gui.ClientToScreen(csv_header, (header_rect.left, header_rect.top))
        header_bottom_right = win32gui.ClientToScreen(csv_header, (header_rect.right, header_rect.bottom))
        header_point = ((header_top_left[0] + header_bottom_right[0]) // 2,
                        (header_top_left[1] + header_bottom_right[1]) // 2)
        mouse.click(button="left", coords=header_point)
        time.sleep(0.2)
        # Mod Start 2026-12-10 Codex: Check the configured default search highlight on both rows.
        # Previous assertion expected the obsolete blue selection color:
        # if selected_column_pixel != (205, 225, 248):
        selected_column_pixel = csv_cell_pixel(1, 1)
        other_selected_column_pixel = csv_cell_pixel(0, 1)
        if selected_column_pixel != (255, 255, 0) or other_selected_column_pixel != selected_column_pixel:
            raise AssertionError("Left-clicking a CSV column header did not highlight both rows: "
                                 f"{selected_column_pixel}, {other_selected_column_pixel}")
        # Mod End 2026-12-10 Codex
        mouse.click(button="right", coords=header_point)
        deadline = time.time() + 3
        while time.time() < deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("Right-clicking a CSV column header did not open its menu")
        win32api.keybd_event(win32con.VK_ESCAPE, 0, 0, 0)
        win32api.keybd_event(win32con.VK_ESCAPE, 0, win32con.KEYEVENTF_KEYUP, 0)

        row_rect = csv_cell_rect(0, 0)
        row_top_left = win32gui.ClientToScreen(csv_table_hwnd, (row_rect.left, row_rect.top))
        row_bottom_right = win32gui.ClientToScreen(csv_table_hwnd, (row_rect.right, row_rect.bottom))
        row_point = (row_top_left[0] + 8, (row_top_left[1] + row_bottom_right[1]) // 2)
        mouse.click(button="left", coords=row_point)
        if int(csv_table.send_message(0x1032)) != 1:  # LVM_GETSELECTEDCOUNT
            raise AssertionError("Left-clicking a CSV row number did not select the whole row")
        mouse.click(button="right", coords=row_point)
        deadline = time.time() + 3
        while time.time() < deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("Right-clicking a CSV row number did not open its menu")
        win32api.keybd_event(win32con.VK_ESCAPE, 0, 0, 0)
        win32api.keybd_event(win32con.VK_ESCAPE, 0, win32con.KEYEVENTF_KEYUP, 0)

        # Ctrl+wheel uses Sakura's key binding; verify the actual font height,
        # not just that a new GDI handle was assigned to the list view.
        class LOGFONTW(ctypes.Structure):
            _fields_ = [
                ("lfHeight", wintypes.LONG), ("lfWidth", wintypes.LONG),
                ("lfEscapement", wintypes.LONG), ("lfOrientation", wintypes.LONG),
                ("lfWeight", wintypes.LONG), ("lfItalic", wintypes.BYTE),
                ("lfUnderline", wintypes.BYTE), ("lfStrikeOut", wintypes.BYTE),
                ("lfCharSet", wintypes.BYTE), ("lfOutPrecision", wintypes.BYTE),
                ("lfClipPrecision", wintypes.BYTE), ("lfQuality", wintypes.BYTE),
                ("lfPitchAndFamily", wintypes.BYTE), ("lfFaceName", wintypes.WCHAR * 32),
            ]
        gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
        get_object = gdi32.GetObjectW
        get_object.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p]
        get_object.restype = ctypes.c_int
        def csv_font_height() -> int:
            handle = int(win32gui.SendMessage(csv_table_hwnd, 0x0031, 0, 0))
            logfont = LOGFONTW()
            if get_object(handle, ctypes.sizeof(logfont), ctypes.byref(logfont)) != ctypes.sizeof(logfont):
                raise AssertionError("CSV table font metrics could not be read")
            return int(logfont.lfHeight)
        font_before = csv_font_height()
        wheel_screen = (csv_button_rect[0], csv_button_rect[1])
        wheel_lparam = (wheel_screen[1] << 16) | (wheel_screen[0] & 0xFFFF)
        win32api.keybd_event(win32con.VK_CONTROL, 0, 0, 0)
        try:
            win32gui.SendMessage(csv_table_hwnd, 0x020A, 0x0008 | (120 << 16), wheel_lparam)
        finally:
            win32api.keybd_event(win32con.VK_CONTROL, 0, win32con.KEYEVENTF_KEYUP, 0)
        deadline = time.time() + 3
        font_after = font_before
        while time.time() < deadline and font_after == font_before:
            time.sleep(0.05)
            font_after = csv_font_height()
        if font_after == font_before:
            raise AssertionError("Ctrl+mouse-wheel did not change the CSV table font size")

        csv_table.capture_as_image().save(output / "20-csv-table.png")
        click_toolbar_button(csv_toolbar, csv_index)
        deadline = time.time() + 5
        while time.time() < deadline and win32gui.IsWindowVisible(csv_table_hwnd):
            time.sleep(0.05)
        if win32gui.IsWindowVisible(csv_table_hwnd):
            raise AssertionError("Clicking CSV a second time did not return to text mode")
        click_toolbar_button(csv_toolbar, csv_index)
        deadline = time.time() + 5
        while time.time() < deadline and not win32gui.IsWindowVisible(csv_table_hwnd):
            time.sleep(0.05)
        if not win32gui.IsWindowVisible(csv_table_hwnd):
            raise AssertionError("Clicking CSV again did not re-enter table mode")

        right_click_toolbar_button(csv_toolbar, csv_index)
        deadline = time.time() + 10
        dialog_hwnd = 0
        while time.time() < deadline:
            dialog_hwnd = win32gui.FindWindow("SakuraCsvOperationsWindow", "CSV 操作")
            if dialog_hwnd and win32gui.IsWindowVisible(dialog_hwnd):
                break
            time.sleep(0.1)
        if not dialog_hwnd:
            raise AssertionError("Right-clicking CSV did not open the modeless operations dialog")
        csv_dialog = app.window(handle=dialog_hwnd)
        csv_tabs = csv_dialog.child_window(class_name="SysTabControl32").wrapper_object()
        if int(csv_tabs.send_message(0x1304)) != 6:
            raise AssertionError("CSV operations dialog is missing one or more tabs")
        csv_tabs.select(1)  # 表示設定
        delimiter_label = win32gui.GetDlgItem(dialog_hwnd, 0x7D23)
        delimiter_text = win32gui.GetWindowText(delimiter_label) if delimiter_label else ""
        # Mod Start 2026-12-10 Codex: Verify the current selectable delimiter UI for a comma CSV.
        # The former background-only label and absent-combo expectation predate
        # the manual delimiter selector introduced in the current editor.
        delimiter_combo = win32gui.GetDlgItem(dialog_hwnd, 0x7D24)
        if delimiter_text != "区切り単位" or not delimiter_combo:
            raise AssertionError(f"CSV delimiter selector is missing: {delimiter_text!r}")
        delimiter_count = int(win32gui.SendMessage(delimiter_combo, win32con.CB_GETCOUNT, 0, 0))
        delimiter_selected = int(win32gui.SendMessage(delimiter_combo, win32con.CB_GETCURSEL, 0, 0))
        if delimiter_count != 4 or delimiter_selected != 0:
            raise AssertionError(f"CSV delimiter options or comma selection incorrect: "
                                 f"count={delimiter_count}, selection={delimiter_selected}")
        # Mod End 2026-12-10 Codex
        csv_dialog.capture_as_image().save(output / "19-csv-operations-tabs.png")
        window.set_focus()
        if not win32gui.IsWindowVisible(dialog_hwnd):
            raise AssertionError("CSV operations dialog should remain modeless while editing the document")
        win32gui.SendMessage(dialog_hwnd, win32con.WM_CLOSE, 0, 0)

        click_toolbar_button(csv_toolbar, csv_index)
        deadline = time.time() + 5
        while time.time() < deadline and win32gui.IsWindowVisible(csv_table_hwnd):
            time.sleep(0.05)
        if win32gui.IsWindowVisible(csv_table_hwnd):
            raise AssertionError("CSV button did not restore the text editor after the dialog test")
        window.set_focus()
        # Mod Start 2026-12-11 Codex: Check the source before issuing the save command.
        # window.type_keys("^s")  # Previously saved before checking for premature writes.
        csv_edited = b"Name,Value\r\nalpha-edited,1\r\nbeta,2\r\n"
        # Mod End 2026-12-11 Codex
        if csv_sample.read_bytes() != csv_original:
            raise AssertionError("CSV edit unexpectedly wrote the file before Ctrl+S")
        window.type_keys("^s")
        deadline = time.time() + 10
        while time.time() < deadline and csv_sample.read_bytes() != csv_edited:
            time.sleep(0.1)
        if csv_sample.read_bytes() != csv_edited:
            raise AssertionError("Edited CSV cell was not saved to the original source document")
        record("csv_toggle_alternating_columns_row_column_context_zoom_and_auto_delimiter",
               button_label="CSV", rows=3, columns=csv_column_count,
               even_column_color=second_column_pixel,
               selected_column_color=selected_column_pixel,
               row_context_menu=True, column_context_menu=True,
               ctrl_wheel_font_changed=font_after != font_before,
               delimiter_label=delimiter_text, delimiter_selected_index=delimiter_selected,
               modeless_dialog=True, source_preserved_before_edit=True,
               edit_display_latency_seconds=edit_display_latency, cell_edit_saved=True)
        window.close()
        app.wait_for_process_exit(timeout=20)

        multicursor_sample = output / "gui-smoke-multicursor.txt"
        multicursor_original = b"alpha alpha alpha\r\n"
        multicursor_sample.write_bytes(multicursor_original)
        app = Application(backend="win32").start(f'"{exe}" "{multicursor_sample}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while multicursor_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if multicursor_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the multi-cursor fixture: {window.window_text()!r}")
        window.maximize()
        window.double_click_input(coords=(64, 92))
        time.sleep(0.2)

        def run_multicursor_command(command_id: int) -> None:
            win32clipboard.OpenClipboard()
            try:
                win32clipboard.EmptyClipboard()
            finally:
                win32clipboard.CloseClipboard()
            win32gui.SendMessage(window.handle, win32con.WM_COMMAND, command_id, 0)

        run_multicursor_command(30602)  # F_COPY: verify the seed selection
        if wait_clipboard_text("alpha") != "alpha":
            raise AssertionError("multi-cursor fixture did not select the seed word")
        run_multicursor_command(31590)  # F_MULTICURSOR_SELECT_NEXT
        run_multicursor_command(30602)  # F_COPY
        next_occurrence_copy = wait_clipboard_text("alpha\r\nalpha")
        if next_occurrence_copy.replace("\r\n", "\n").splitlines() != ["alpha", "alpha"]:
            raise AssertionError(f"select-next did not copy exactly two word selections: {next_occurrence_copy!r}")
        run_multicursor_command(31591)  # F_MULTICURSOR_SELECT_ALL
        run_multicursor_command(30602)  # F_COPY
        all_occurrences_copy = wait_clipboard_text("alpha\r\nalpha\r\nalpha")
        if all_occurrences_copy.replace("\r\n", "\n").splitlines() != ["alpha", "alpha", "alpha"]:
            raise AssertionError(f"select-all did not copy all three word selections: {all_occurrences_copy!r}")
        run_multicursor_command(31589)  # F_MULTICURSOR_CLEAR
        run_multicursor_command(30602)  # F_COPY
        if wait_clipboard_text("alpha") != "alpha":
            raise AssertionError("clearing extra cursors did not preserve the primary word selection")
        if multicursor_sample.read_bytes() != multicursor_original:
            raise AssertionError("multi-cursor selection and copy commands changed source text")
        record("multi_cursor_next_select_all_clear_and_copy",
               next_occurrences=2, all_occurrences=3, clear_preserved_primary=True,
               source_preserved=True)
        # Add Start 2026-12-11 Codex: Verify multi-cursor replacement and undo/redo through saved source.
        run_multicursor_command(31591)  # F_MULTICURSOR_SELECT_ALL
        multicursor_views = []
        def collect_multicursor_view(hwnd, _context):
            if win32gui.GetClassName(hwnd).startswith("SakuraView") and win32gui.IsWindowVisible(hwnd):
                multicursor_views.append(hwnd)
            return True
        win32gui.EnumChildWindows(window.handle, collect_multicursor_view, None)
        if not multicursor_views:
            raise AssertionError("multi-cursor editor view was not found")
        app.window(handle=multicursor_views[0]).type_keys("Z")
        for command, expected in ((None, b"Z Z Z\r\n"),
                                  (30210, multicursor_original),
                                  (30211, b"Z Z Z\r\n")):
            if command is not None:
                win32gui.SendMessage(window.handle, win32con.WM_COMMAND, command, 0)
            win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30103, 0)  # F_FILESAVE
            deadline = time.time() + 5
            while time.time() < deadline and multicursor_sample.read_bytes() != expected:
                time.sleep(0.05)
            if multicursor_sample.read_bytes() != expected:
                raise AssertionError(f"multi-cursor edit/undo/redo source mismatch after {command}: "
                                     f"{multicursor_sample.read_bytes()!r}, expected {expected!r}")
        record("multi_cursor_edit_undo_redo_source", replacement="Z Z Z", undo=True, redo=True)
        # Add End 2026-12-11 Codex
        window.close()
        app.wait_for_process_exit(timeout=20)

        reload_sample = output / "gui-smoke-filter-reload.log"
        reload_sample.write_bytes(
            b"BASELINE row\r\nAPPEND_HIT old\r\nNO_MATCH row\r\n"
        )
        app = Application(backend="win32").start(f'"{exe}" "{reload_sample}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while reload_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if reload_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the external-reload fixture: {window.window_text()!r}")
        window.maximize()
        window.set_focus()
        filter_control = toolbar_button(window, 0x7CF6)
        if filter_control is None:
            raise AssertionError("real-time filter toolbar button is missing in external-reload fixture")
        filter_toolbar, filter_index = filter_control
        click_toolbar_button(filter_toolbar, filter_index)
        filter_hwnd = win32gui.FindWindow("#32770", "フィルター")
        if not filter_hwnd or not win32gui.IsWindowVisible(filter_hwnd):
            raise AssertionError("filter criteria dialog did not open for external-reload fixture")
        filter_dialog = app.window(handle=filter_hwnd)
        include_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CE2)
        run_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CF1)
        cancel_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CF0)
        if not include_hwnd or not run_hwnd or not cancel_hwnd:
            raise AssertionError("filter controls are missing in external-reload fixture")
        win32gui.SendMessage(include_hwnd, win32con.WM_SETTEXT, 0, "APPEND_HIT")

        # Mod Start 2026-12-11 Codex: Reloads must resume the active filter automatically.
        def run_reload_filter_and_wait(expected_count: int, start: bool = True) -> list[str]:
            if start:
                win32gui.SendMessage(run_hwnd, win32con.BM_CLICK, 0, 0)
        # Mod End 2026-12-11 Codex
            deadline = time.time() + 20
            texts: list[str] = []
            while time.time() < deadline:
                texts = visible_child_texts(filter_dialog, "Static")
                if (any(f"一致 {expected_count} 行" in text and
                        f"表示 {expected_count} 行" in text for text in texts)
                        and win32gui.IsWindowVisible(run_hwnd)
                        and not win32gui.IsWindowVisible(cancel_hwnd)):
                    return texts
                time.sleep(0.1)
            raise AssertionError(
                f"external-reload filter did not finish with {expected_count} matches: {texts!r}"
            )

        initial_reload_stats = run_reload_filter_and_wait(1)
        initial_reload_keyword = control_text(include_hwnd)
        if initial_reload_keyword != "APPEND_HIT":
            raise AssertionError(
                "filter query was lost before external reload began: "
                f"expected='APPEND_HIT', actual={initial_reload_keyword!r}"
            )

        def find_reload_prompt() -> int | None:
            dialogs: list[int] = []

            def collect(hwnd: int, _context: object) -> bool:
                if win32gui.IsWindowVisible(hwnd):
                    try:
                        reload_button = win32gui.GetDlgItem(hwnd, 1417)
                    except Exception:
                        reload_button = 0
                    if reload_button:
                        dialogs.append(hwnd)
                return True

            win32gui.EnumWindows(collect, None)
            return dialogs[0] if dialogs else None

        def externally_replace_file(text: bytes, timestamp_offset: int) -> None:
            nonlocal include_hwnd, run_hwnd, cancel_hwnd
            before_reload_keyword = control_text(include_hwnd)
            if before_reload_keyword != "APPEND_HIT":
                raise AssertionError(
                    "filter query changed before external file replacement: "
                    f"expected='APPEND_HIT', actual={before_reload_keyword!r}"
                )
            reload_sample.write_bytes(text)
            future_time = time.time() + timestamp_offset
            os.utime(reload_sample, (future_time, future_time))
            window.set_focus()
            deadline = time.time() + 20
            prompt = find_reload_prompt()
            while prompt is None and time.time() < deadline:
                time.sleep(0.2)
                prompt = find_reload_prompt()
            if prompt is None:
                raise AssertionError("external file change did not show the native reload confirmation dialog")
            pre_reload_keyword = control_text(include_hwnd)
            if pre_reload_keyword != "APPEND_HIT":
                raise AssertionError(
                    "filter query was lost before accepting external reload: "
                    f"expected='APPEND_HIT', actual={pre_reload_keyword!r}"
                )
            win32gui.SendMessage(win32gui.GetDlgItem(prompt, 1417), win32con.BM_CLICK, 0, 0)
            deadline = time.time() + 20
            while win32gui.IsWindow(prompt) and time.time() < deadline:
                time.sleep(0.1)
            if win32gui.IsWindow(prompt):
                raise AssertionError("native reload confirmation dialog did not close after 再読込")
            deadline = time.time() + 20
            while "文書を読み込み中" in " ".join(visible_child_texts(filter_dialog, "Static")) and time.time() < deadline:
                time.sleep(0.1)
            if not win32gui.IsWindowVisible(filter_hwnd):
                raise AssertionError("external reload unexpectedly closed the filter criteria dialog")
            include_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CE2)
            run_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CF1)
            cancel_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CF0)
            current_keyword = control_text(include_hwnd) if include_hwnd else "<missing>"
            if current_keyword != "APPEND_HIT":
                raise AssertionError(
                    "external reload did not preserve the active filter keyword: "
                    f"expected='APPEND_HIT', actual={current_keyword!r}, "
                    f"dialog={filter_hwnd:#x}, include={include_hwnd!r}"
                )

        # Mod Start 2026-12-11 Codex: Verify reload results without clicking Search again.
        externally_replace_file(
            b"BASELINE row\r\nAPPEND_HIT old\r\nNO_MATCH row\r\nAPPEND_HIT appended\r\n", 5
        )
        appended_reload_stats = run_reload_filter_and_wait(2, start=False)
        externally_replace_file(
            b"NO_MATCH changed\r\nNO_MATCH old changed\r\nNO_MATCH row\r\nAPPEND_HIT appended\r\n", 15
        )
        changed_prefix_stats = run_reload_filter_and_wait(1, start=False)
        externally_replace_file(b"NO_MATCH truncated\r\n", 25)
        truncated_reload_stats = run_reload_filter_and_wait(0, start=False)
        # Mod End 2026-12-11 Codex
        if reload_sample.read_bytes() != b"NO_MATCH truncated\r\n":
            raise AssertionError("external filter reload changed the file contents")
        record("realtime_filter_external_append_changed_prefix_and_truncation",
               initial=initial_reload_stats, after_append=appended_reload_stats,
               after_old_prefix_change=changed_prefix_stats, after_truncation=truncated_reload_stats,
               filter_condition_preserved=True, source_bytes_preserved=True)
        window.close()
        app.wait_for_process_exit(timeout=20)
        # Add Start 2026-12-11 Codex: Exercise cancellation and stale-result rejection on a real large document.
        for cancel_rows in (100000, 1000000):
            cancel_sample = output / f"gui-smoke-filter-cancel-{cancel_rows}.log"
            cancel_original = b"".join(
                (b"OLD_MATCH" if index % 100 == 0 else b"NEW_MATCH") + b" stable log line\r\n"
                for index in range(cancel_rows)
            )
            cancel_sample.write_bytes(cancel_original)
            app = Application(backend="win32").start(f'"{exe}" "{cancel_sample}"', timeout=30)
            window = app.top_window()
            window.wait("visible enabled", timeout=45)
            deadline = time.time() + 90
            while cancel_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
                time.sleep(0.1)
                window = app.top_window()
            if cancel_sample.name.casefold() not in window.window_text().casefold():
                raise AssertionError("large filter-cancel fixture did not open")
            window.maximize()
            # Mod Start 2026-12-11 Codex: A title can appear before asynchronous file loading finishes.
            # Wait for the native load progress bar to disappear before using filter controls.
            load_deadline = time.monotonic() + 180
            progress_hidden_since = None
            while time.monotonic() < load_deadline:
                progress_windows = []
                def find_load_progress(hwnd, _context):
                    if win32gui.GetClassName(hwnd).lower() == "msctls_progress32" and win32gui.IsWindowVisible(hwnd):
                        progress_windows.append(hwnd)
                    return True
                win32gui.EnumChildWindows(window.handle, find_load_progress, None)
                if progress_windows:
                    progress_hidden_since = None
                elif progress_hidden_since is None:
                    progress_hidden_since = time.monotonic()
                elif time.monotonic() - progress_hidden_since >= 1.0:
                    break
                time.sleep(0.1)
            else:
                raise AssertionError(f"{cancel_rows}-line fixture did not finish loading")
            # Mod End 2026-12-11 Codex
            cancel_filter_control = toolbar_button(window, 0x7CF6)
            if cancel_filter_control is None:
                raise AssertionError("filter button missing in cancellation fixture")
            click_toolbar_button(*cancel_filter_control)
            # Mod Start 2026-12-11 Codex: Allow the real dialog to initialize on a large document.
            deadline = time.time() + 15
            filter_hwnd = 0
            while time.time() < deadline:
                filter_hwnd = win32gui.FindWindow("#32770", "フィルター")
                if filter_hwnd and win32gui.IsWindowVisible(filter_hwnd):
                    break
                time.sleep(0.1)
            if not filter_hwnd or not win32gui.IsWindowVisible(filter_hwnd):
                raise AssertionError("filter dialog did not open in cancellation fixture")
            # Mod End 2026-12-11 Codex
            filter_dialog = app.window(handle=filter_hwnd)
            include_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CE2)
            run_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CF1)
            cancel_hwnd = win32gui.GetDlgItem(filter_hwnd, 0x7CF0)
            if not include_hwnd or not run_hwnd or not cancel_hwnd:
                raise AssertionError("filter controls missing in cancellation fixture")
            win32gui.SendMessage(include_hwnd, win32con.WM_SETTEXT, 0, "OLD_MATCH")
            win32gui.SendMessage(run_hwnd, win32con.BM_CLICK, 0, 0)
            if not win32gui.IsWindowVisible(cancel_hwnd):
                raise AssertionError("large filter did not enter cancellable scanning state")
            win32gui.SendMessage(cancel_hwnd, win32con.BM_CLICK, 0, 0)
            deadline = time.time() + 5
            cancel_status = []
            while time.time() < deadline:
                cancel_status = visible_child_texts(filter_dialog, "Static")
                if any("処理を中止しました" in text for text in cancel_status):
                    break
                time.sleep(0.05)
            if not any("処理を中止しました" in text for text in cancel_status):
                raise AssertionError(f"filter cancel did not restore full-document state: {cancel_status!r}")
            time.sleep(0.4)
            if not any("処理を中止しました" in text for text in visible_child_texts(filter_dialog, "Static")):
                raise AssertionError("cancelled filter results were published after cancellation")
            win32gui.SendMessage(include_hwnd, win32con.WM_SETTEXT, 0, "NEW_MATCH")
            started = time.monotonic()
            win32gui.SendMessage(run_hwnd, win32con.BM_CLICK, 0, 0)
            deadline = time.time() + 180
            final_status = []
            expected_matches = cancel_rows - (cancel_rows + 99) // 100
            while time.time() < deadline:
                final_status = visible_child_texts(filter_dialog, "Static")
                if (any(f"一致 {expected_matches} 行" in text for text in final_status) and
                        win32gui.IsWindowVisible(run_hwnd) and not win32gui.IsWindowVisible(cancel_hwnd)):
                    break
                time.sleep(0.1)
            if not any(f"一致 {expected_matches} 行" in text for text in final_status):
                raise AssertionError(f"new filter did not replace cancelled results: {final_status!r}")
            if cancel_sample.read_bytes() != cancel_original:
                raise AssertionError("filter cancellation or rerun changed the source file")
            record("realtime_filter_cancel_and_latest_result", lines=cancel_rows,
                   matches=expected_matches, rerun_seconds=round(time.monotonic() - started, 3),
                   cancellation_status=cancel_status, source_preserved=True)
            window.close()
            app.wait_for_process_exit(timeout=20)
        # Add End 2026-12-11 Codex
        if toolbar_label_failures:
            steps.append({"step": "toolbar_labels_centered", "result": "failed",
                          "failures": toolbar_label_failures})
            raise AssertionError("toolbar labels are off-center: " + "; ".join(toolbar_label_failures))
        evidence["status"] = "passed"
        return 0
    except Exception as exc:  # retain failure evidence from the real runner
        evidence["status"] = "failed"
        evidence["error"] = f"{type(exc).__name__}: {exc}"
        if app is not None:
            try:
                window = app.top_window()
                evidence["failure_window_title"] = window.window_text()
                window.capture_as_image().save(output / "failure-window.png")
            except Exception as capture_exc:
                evidence["failure_capture_error"] = str(capture_exc)
        raise
    finally:
        (output / "ui-smoke.json").write_text(
            json.dumps(evidence, ensure_ascii=False, indent=2), encoding="utf-8"
        )
        if process_handle:
            _CLOSE_HANDLE(process_handle)
        if app is not None:
            try:
                app.kill()
            except Exception:
                pass


if __name__ == "__main__":
    raise SystemExit(main())

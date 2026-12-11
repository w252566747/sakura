#!/usr/bin/env python3
"""Verify CSV table alternating columns and Ctrl+wheel font zoom on Windows."""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import statistics
import time

import win32api
# Add Start 2026-12-11 Codex: Verify unsaved document text before issuing Save.
import win32clipboard
# Add End 2026-12-11 Codex
import win32con
import win32gui
import win32process
from PIL import ImageGrab
from pywinauto import Application


USER32 = ctypes.WinDLL("user32", use_last_error=True)
KERNEL32 = ctypes.WinDLL("kernel32", use_last_error=True)
GDI32 = ctypes.WinDLL("gdi32", use_last_error=True)
SEND_MESSAGE = USER32.SendMessageW
SEND_MESSAGE.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
SEND_MESSAGE.restype = ctypes.c_ssize_t
OPEN_PROCESS = KERNEL32.OpenProcess
OPEN_PROCESS.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
OPEN_PROCESS.restype = wintypes.HANDLE
CLOSE_HANDLE = KERNEL32.CloseHandle
CLOSE_HANDLE.argtypes = [wintypes.HANDLE]
VIRTUAL_ALLOC_EX = KERNEL32.VirtualAllocEx
VIRTUAL_ALLOC_EX.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t,
                             wintypes.DWORD, wintypes.DWORD]
VIRTUAL_ALLOC_EX.restype = ctypes.c_void_p
VIRTUAL_FREE_EX = KERNEL32.VirtualFreeEx
VIRTUAL_FREE_EX.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD]
READ_PROCESS_MEMORY = KERNEL32.ReadProcessMemory
READ_PROCESS_MEMORY.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
WRITE_PROCESS_MEMORY = KERNEL32.WriteProcessMemory
WRITE_PROCESS_MEMORY.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p,
                                 ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
GET_OBJECT = GDI32.GetObjectW
GET_OBJECT.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p]
GET_OBJECT.restype = ctypes.c_int
GET_MENU_ITEM_RECT = USER32.GetMenuItemRect
GET_MENU_ITEM_RECT.argtypes = [wintypes.HWND, wintypes.HANDLE, wintypes.UINT, ctypes.POINTER(wintypes.RECT)]
GET_MENU_ITEM_RECT.restype = wintypes.BOOL


def control_text(hwnd: int) -> str:
    """Read an EDIT control's text across processes using WM_GETTEXT."""
    buffer = ctypes.create_unicode_buffer(4096)
    SEND_MESSAGE(hwnd, 0x000D, len(buffer), ctypes.cast(buffer, ctypes.c_void_p).value)
    return buffer.value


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


def remote_rect(hwnd: int, message: int, index: int, initial: wintypes.RECT) -> wintypes.RECT:
    _, process_id = win32process.GetWindowThreadProcessId(hwnd)
    process = OPEN_PROCESS(0x0008 | 0x0010 | 0x0020 | 0x0400, False, process_id)
    if not process:
        raise ctypes.WinError(ctypes.get_last_error())
    address = None
    try:
        address = VIRTUAL_ALLOC_EX(process, None, ctypes.sizeof(initial), 0x3000, 0x04)
        if not address:
            raise ctypes.WinError(ctypes.get_last_error())
        transferred = ctypes.c_size_t()
        if not WRITE_PROCESS_MEMORY(process, address, ctypes.byref(initial),
                                    ctypes.sizeof(initial), ctypes.byref(transferred)):
            raise ctypes.WinError(ctypes.get_last_error())
        if not SEND_MESSAGE(hwnd, message, index, int(address)):
            raise AssertionError(f"common-control rectangle message {message:#x} failed")
        result = wintypes.RECT()
        if not READ_PROCESS_MEMORY(process, address, ctypes.byref(result),
                                   ctypes.sizeof(result), ctypes.byref(transferred)):
            raise ctypes.WinError(ctypes.get_last_error())
        return result
    finally:
        if address:
            VIRTUAL_FREE_EX(process, address, 0, 0x8000)
        CLOSE_HANDLE(process)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    fixture = args.output / "csv-feature-smoke.csv"
    row_count = 5000
    column_count = 10
    rows = [["", "Value", *(f"Extra{column}" for column in range(3, column_count + 1))],
            ["", "1", *(f"a{column}" for column in range(3, column_count + 1))],
            ["beta", "2", *(f"b{column}" for column in range(3, column_count + 1))]]
    rows.extend([[f"row{index}", str(index),
                  *(f"value{column}_{index}" for column in range(3, column_count + 1))]
                 for index in range(3, row_count)])
    rows[300][2] = "L" * 700  # Beyond both the old 200-row and 512-character limits.
    fixture_original = ("\r\n".join(",".join(row) for row in rows) + "\r\n").encode("utf-8")
    fixture.write_bytes(fixture_original)
    app = None
    evidence: dict[str, object] = {"status": "failed"}
    try:
        trace_path = args.output / "csv-cell-edit-trace.txt"
        os.environ["SAKURA_CSV_CELL_EDIT_TRACE"] = str(trace_path.resolve())
        app = Application(backend="win32").start(f'"{args.exe.resolve()}" "{fixture}"', timeout=30)
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        window.maximize()

        toolbar = None
        button_index = -1
        deadline = time.time() + 15
        while time.time() < deadline:
            for control in window.descendants():
                if control.class_name() != "ToolbarWindow32" or not control.is_visible():
                    continue
                idx = int(control.send_message(0x419, 0x7CF7))  # TB_COMMANDTOINDEX, CSV
                if idx >= 0:
                    toolbar, button_index = control, idx
                    break
            if toolbar:
                break
            time.sleep(0.1)
        if toolbar is None:
            raise AssertionError("CSV toolbar button is not available")
        toolbar.button(button_index).click()

        table = None
        deadline = time.time() + 30
        while time.time() < deadline:
            for control in window.descendants():
                if control.class_name() == "SysListView32" and control.is_visible() and int(control.send_message(0x1004)) == row_count:
                    table = control
                    break
            if table:
                break
            time.sleep(0.1)
        if table is None:
            raise AssertionError(f"CSV button did not open the {row_count}-row CSV table")
        hwnd = table.handle
        window.capture_as_image().save(args.output / "csv-feature-smoke-before.png")

        # The first table cell starts empty. Type through the real EDIT control,
        # commit with Enter, save, and verify the original source file receives it.
        empty_cell = wintypes.RECT()
        empty_cell.top = 0  # LVIR_BOUNDS
        row_bounds = remote_rect(hwnd, 0x100E, 0, empty_cell)
        first_column_width = int(SEND_MESSAGE(hwnd, 0x101D, 1, 0))
        row_number_width = int(SEND_MESSAGE(hwnd, 0x101D, 0, 0))
        cell_point = (row_number_width + first_column_width // 2,
                      (row_bounds.top + row_bounds.bottom) // 2)
        table.double_click_input(coords=cell_point)
        deadline = time.time() + 5
        edit_hwnd = 0
        while time.time() < deadline:
            edit_hwnd = win32gui.FindWindowEx(hwnd, 0, "Edit", None)
            if edit_hwnd and win32gui.IsWindowVisible(edit_hwnd):
                break
            time.sleep(0.05)
        if not edit_hwnd:
            raise AssertionError("Double-clicking the empty CSV field did not open its editor")
        cell_edit = app.window(handle=edit_hwnd)
        # The double-click should leave the newly created EDIT focused. Do not
        # steal and restore focus here: WM_KILLFOCUS intentionally commits edits.
        SEND_MESSAGE(edit_hwnd, 0x00B1, 0, -1)  # EM_SETSEL: select the initially empty field
        cell_edit.type_keys("empty-cell-edited", pause=0.02)
        typed_value = control_text(edit_hwnd)
        if typed_value != "empty-cell-edited":
            trace = trace_path.read_text(encoding="utf-16-le") if trace_path.exists() else "<no trace>"
            raise AssertionError(
                "Keyboard input was not retained in the empty CSV cell editor: "
                f"text={typed_value!r}, visible={win32gui.IsWindowVisible(edit_hwnd)}, "
                f"foreground={win32gui.GetForegroundWindow()}, trace={trace!r}"
            )
        # Commit with Enter through the CSV editor's real key handler.
        win32gui.SendMessage(edit_hwnd, 0x0100, 0x0D, 0)  # WM_KEYDOWN / VK_RETURN
        deadline = time.time() + 3
        while time.time() < deadline and win32gui.IsWindow(edit_hwnd):
            time.sleep(0.05)
        if win32gui.IsWindow(edit_hwnd):
            raise AssertionError("Leaving the empty CSV cell did not finish its edit session")
        try:
            status_texts = window.child_window(class_name="msctls_statusbar32").wrapper_object().texts()
        except Exception as error:
            status_texts = [f"status bar unavailable: {error}"]
        evidence["cell_edit_status_after_enter"] = status_texts

        def cell_rect(row: int, subitem: int) -> wintypes.RECT:
            row_query = wintypes.RECT()
            row_query.top = 0  # LVIR_BOUNDS
            row_bounds = remote_rect(hwnd, 0x100E, row, row_query)  # LVM_GETITEMRECT
            left = sum(int(SEND_MESSAGE(hwnd, 0x101D, column, 0)) for column in range(subitem))
            width = int(SEND_MESSAGE(hwnd, 0x101D, subitem, 0))
            return wintypes.RECT(left, row_bounds.top, left + width, row_bounds.bottom)

        def open_csv_operations_dialog() -> int:
            button_client_rect = remote_rect(toolbar.handle, 0x41D, button_index, wintypes.RECT())  # TB_GETITEMRECT
            toolbar_window_rect = win32gui.GetWindowRect(toolbar.handle)
            point = (toolbar_window_rect[0] + (button_client_rect.left + button_client_rect.right) // 2,
                     toolbar_window_rect[1] + (button_client_rect.top + button_client_rect.bottom) // 2)
            win32api.SetCursorPos(point)
            win32api.mouse_event(win32con.MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0)
            win32api.mouse_event(win32con.MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0)
            deadline = time.time() + 5
            operations = 0
            while time.time() < deadline:
                operations = win32gui.FindWindow("SakuraCsvOperationsWindow", None)
                if operations and win32gui.IsWindowVisible(operations):
                    break
                time.sleep(0.05)
            if not operations or not win32gui.IsWindowVisible(operations):
                raise AssertionError("right-clicking the CSV toolbar did not open its operations window")
            return operations

        def invoke_csv_edit_button(button_id: int, edit_id: int, value: str) -> None:
            operations = open_csv_operations_dialog()
            tabs = win32gui.GetDlgItem(operations, 0x7D20)  # CSV operations tab control.
            if not tabs:
                raise AssertionError("CSV operations dialog has no tab control")
            SEND_MESSAGE(tabs, 0x130C, 5, 0)  # TCM_SETCURSEL: edit page.
            SEND_MESSAGE(operations, win32con.WM_SIZE, 0, 0)  # Apply the selected page layout.
            edit = win32gui.GetDlgItem(operations, edit_id)
            button = win32gui.GetDlgItem(operations, button_id)
            if not edit or not button or not win32gui.IsWindowVisible(button):
                raise AssertionError(f"CSV edit controls are not visible on page 5: {edit_id:#x}, {button_id:#x}")
            edit_control = app.window(handle=edit)
            edit_control.click_input()
            edit_control.type_keys("^a")
            edit_control.type_keys(value, pause=0.02)
            input_value = control_text(edit)
            used_settext_fallback = False
            if input_value != value:
                # The numeric EDIT can be re-populated from the selected table
                # row while injected keystrokes are processed on hosted desktop.
                # Set its actual native text only if keyboard entry did not stick.
                SEND_MESSAGE(edit, 0x00B1, 0, -1)  # EM_SETSEL
                win32gui.SendMessage(edit, 0x000C, 0, value)  # WM_SETTEXT
                time.sleep(0.1)
                input_value = control_text(edit)
                used_settext_fallback = True
            button_label = win32gui.GetWindowText(button)
            if not button_label:
                raise AssertionError(f"CSV edit button {button_id:#x} has no accessible label")
            if input_value != value:
                raise AssertionError(
                    f"CSV edit position was not retained: control={edit_id:#x}, "
                    f"expected={value!r}, actual={input_value!r}"
                )
            app.window(handle=button).click_input()
            time.sleep(0.1)
            input_after_click = control_text(edit)
            status_hwnd = win32gui.GetDlgItem(operations, 0x7D4B)  # CSV_OP_EDIT_STATUS.
            operation_status = control_text(status_hwnd) if status_hwnd else "<missing status control>"
            try:
                main_status = window.child_window(class_name="msctls_statusbar32").wrapper_object().texts()
            except Exception as error:
                main_status = [f"status bar unavailable: {error}"]
            evidence["last_csv_edit_button"] = button_label
            evidence["last_csv_edit_input"] = input_value
            evidence["last_csv_edit_input_used_settext_fallback"] = used_settext_fallback
            evidence["last_csv_edit_input_after_click"] = input_after_click
            evidence["last_csv_edit_status"] = operation_status
            evidence["last_csv_edit_main_status"] = main_status
            edit_started = "CSV セルを更新しています。" in main_status
            evidence["last_csv_edit_started"] = edit_started
            if (operation_status != "編集を原文へ適用しました。テーブルを更新しています。"
                    and not edit_started):
                raise AssertionError(
                    f"CSV edit button did not apply its command: button={button_label!r}, "
                    f"input={input_value!r}, input_after_click={input_after_click!r}, "
                    f"status={operation_status!r}, main_status={main_status!r}"
                )
            win32gui.SendMessage(operations, win32con.WM_CLOSE, 0, 0)

        def wait_cell_editor() -> int:
            # Row/column insertion reparses the complete patched source on the
            # worker thread before it opens the new cell editor. The 5,000-row
            # hosted fixture can take longer than five seconds on a cold runner.
            deadline = time.time() + 30
            edit = 0
            while time.time() < deadline:
                edit = win32gui.FindWindowEx(hwnd, 0, "Edit", None)
                if edit and win32gui.IsWindowVisible(edit):
                    return edit
                time.sleep(0.05)
            count = int(SEND_MESSAGE(hwnd, 0x1004, 0, 0))  # LVM_GETITEMCOUNT
            status = ""
            try:
                status = " | ".join(window.child_window(class_name="msctls_statusbar32").wrapper_object().texts())
            except Exception:
                pass
            raise AssertionError(
                f"CSV insertion did not open the new cell editor within 30s: "
                f"row_count={count}, visible={win32gui.IsWindowVisible(hwnd)}, status={status!r}"
            )

        def copy_table_selection() -> str:
            win32clipboard.OpenClipboard()
            try:
                win32clipboard.EmptyClipboard()
            finally:
                win32clipboard.CloseClipboard()
            SEND_MESSAGE(window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
            deadline = time.time() + 3
            while time.time() < deadline:
                try:
                    win32clipboard.OpenClipboard()
                    try:
                        if win32clipboard.IsClipboardFormatAvailable(win32con.CF_UNICODETEXT):
                            return str(win32clipboard.GetClipboardData(win32con.CF_UNICODETEXT))
                    finally:
                        win32clipboard.CloseClipboard()
                except Exception:
                    pass
                time.sleep(0.05)
            return ""

        # Autosize must inspect a long cell after row 200 and beyond 512 chars.
        # Right-clicking CSV opens the operations window (not a popup menu).
        button_client_rect = remote_rect(toolbar.handle, 0x41D, button_index, wintypes.RECT())  # TB_GETITEMRECT
        toolbar_window_rect = win32gui.GetWindowRect(toolbar.handle)
        button_x = toolbar_window_rect[0] + (button_client_rect.left + button_client_rect.right) // 2
        button_y = toolbar_window_rect[1] + (button_client_rect.top + button_client_rect.bottom) // 2
        win32api.SetCursorPos((button_x, button_y))
        win32api.mouse_event(win32con.MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0)
        win32api.mouse_event(win32con.MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0)
        operations = 0
        deadline = time.time() + 5
        while time.time() < deadline:
            operations = win32gui.FindWindow("SakuraCsvOperationsWindow", None)
            if operations and win32gui.IsWindowVisible(operations):
                break
            time.sleep(0.05)
        if not operations or not win32gui.IsWindowVisible(operations):
            raise AssertionError("right-clicking CSV did not open its operations window")
        autosize_button = win32gui.GetDlgItem(operations, 0x7D26)  # Display settings: full-data auto-fit.
        if not autosize_button or not win32gui.IsWindowVisible(autosize_button):
            raise AssertionError("full-data auto-fit button is not visible in CSV display settings")
        win32gui.SendMessage(autosize_button, win32con.BM_CLICK, 0, 0)
        deadline = time.time() + 15
        fitted_width = int(SEND_MESSAGE(hwnd, 0x101D, 3, 0))
        while time.time() < deadline and fitted_width < 3500:
            time.sleep(0.1)
            fitted_width = int(SEND_MESSAGE(hwnd, 0x101D, 3, 0))
        if fitted_width < 3500:
            raise AssertionError(f"auto-fit ignored the long cell after row 200: "
                                 f"width={fitted_width}")
        evidence["full_data_autosize_width"] = fitted_width
        win32gui.SendMessage(operations, win32con.WM_CLOSE, 0, 0)
        if win32gui.IsWindowVisible(operations):
            raise AssertionError("CSV operations window stayed open after the auto-fit check")

        # Drag-select a 2x2 cell rectangle and verify tab-separated clipboard data.
        start_cell = cell_rect(1, 1)
        end_cell = cell_rect(2, 2)
        start_point = ((start_cell.left + start_cell.right) // 2,
                       (start_cell.top + start_cell.bottom) // 2)
        end_point = ((end_cell.left + end_cell.right) // 2,
                     (end_cell.top + end_cell.bottom) // 2)
        table.set_focus()
        pack_point = lambda point: ((point[1] & 0xFFFF) << 16) | (point[0] & 0xFFFF)
        SEND_MESSAGE(hwnd, win32con.WM_LBUTTONDOWN, win32con.MK_LBUTTON, pack_point(start_point))
        SEND_MESSAGE(hwnd, win32con.WM_MOUSEMOVE, win32con.MK_LBUTTON, pack_point(end_point))
        SEND_MESSAGE(hwnd, win32con.WM_LBUTTONUP, 0, pack_point(end_point))
        rectangle_copy = copy_table_selection()
        if rectangle_copy != "\t1\r\nbeta\t2":
            raise AssertionError(f"CSV rectangle copy mismatch: {rectangle_copy!r}")

        # Clicking the row-number gutter copies a full record.
        row_bounds = cell_rect(2, 1)
        table.click_input(coords=(row_number_width // 2,
                                  (row_bounds.top + row_bounds.bottom) // 2))
        row_copy = copy_table_selection()
        if not row_copy.startswith("beta\t2\tb3"):
            raise AssertionError(f"CSV row-header copy mismatch: {row_copy[:80]!r}")

        # Clicking a column header copies the complete displayed column.
        header_hwnd = int(SEND_MESSAGE(hwnd, 0x101F, 0, 0))  # LVM_GETHEADER
        header_rect = remote_rect(header_hwnd, 0x1207, 2, wintypes.RECT())  # HDM_GETITEMRECT
        header_point = pack_point(((header_rect.left + header_rect.right) // 2,
                                   (header_rect.top + header_rect.bottom) // 2))
        SEND_MESSAGE(header_hwnd, win32con.WM_LBUTTONDOWN, win32con.MK_LBUTTON, header_point)
        SEND_MESSAGE(header_hwnd, win32con.WM_LBUTTONUP, 0, header_point)
        column_copy = copy_table_selection()
        if not column_copy.startswith("Value\r\n1\r\n2"):
            raise AssertionError(f"CSV column-header copy mismatch: {column_copy[:80]!r}")

        # Insert relative to explicit one-based row/column values through the
        # production CSV operations page, then edit each newly created cell.
        invoke_csv_edit_button(0x7D43, 0x7D40, "2")  # Insert above row 2.
        edit_hwnd = wait_cell_editor()
        app.window(handle=edit_hwnd).type_keys("inserted-row-value", pause=0.01)
        SEND_MESSAGE(edit_hwnd, win32con.WM_KEYDOWN, win32con.VK_RETURN, 0x001C0001)
        deadline = time.time() + 5
        while time.time() < deadline and int(SEND_MESSAGE(hwnd, 0x1004, 0, 0)) != row_count + 1:
            time.sleep(0.05)
        if int(SEND_MESSAGE(hwnd, 0x1004, 0, 0)) != row_count + 1:
            raise AssertionError("inserting above the selected CSV row did not add a record")
        invoke_csv_edit_button(0x7D47, 0x7D42, "2")  # Insert left of column 2.
        edit_hwnd = wait_cell_editor()
        app.window(handle=edit_hwnd).type_keys("inserted-column-value", pause=0.01)
        SEND_MESSAGE(edit_hwnd, win32con.WM_KEYDOWN, win32con.VK_RETURN, 0x001C0001)
        header_hwnd = int(SEND_MESSAGE(hwnd, 0x101F, 0, 0))
        deadline = time.time() + 5
        while time.time() < deadline and int(SEND_MESSAGE(header_hwnd, 0x1200, 0, 0)) != column_count + 2:
            time.sleep(0.05)
        if int(SEND_MESSAGE(header_hwnd, 0x1200, 0, 0)) != column_count + 2:
            raise AssertionError("inserting left of the selected CSV column did not add a column")

        sampled_points: dict[str, tuple[int, int]] = {}
        def cell_pixel(row: int, subitem: int) -> tuple[int, int, int]:
            rect = cell_rect(row, subitem)
            origin = win32gui.ClientToScreen(hwnd, (rect.left, rect.top))
            opposite = win32gui.ClientToScreen(hwnd, (rect.right, rect.bottom))
            point = (opposite[0] - 8, (origin[1] + opposite[1]) // 2)
            sampled_points[f"row_{row}_subitem_{subitem}"] = point
            return ImageGrab.grab().convert("RGB").getpixel(point)

        def font_height() -> int:
            font = int(SEND_MESSAGE(hwnd, 0x0031, 0, 0))  # WM_GETFONT
            logfont = LOGFONTW()
            if not font or GET_OBJECT(font, ctypes.sizeof(logfont), ctypes.byref(logfont)) != ctypes.sizeof(logfont):
                raise AssertionError("CSV table font metrics could not be read")
            return int(logfont.lfHeight)

        before = font_height()
        point = win32gui.ClientToScreen(hwnd, (20, 20))
        wheel_lparam = (point[1] << 16) | (point[0] & 0xFFFF)
        SEND_MESSAGE(hwnd, 0x020A, 0x0008 | (120 << 16), wheel_lparam)  # MK_CONTROL + WHEEL_DELTA
        deadline = time.time() + 3
        after = before
        while time.time() < deadline and after == before:
            time.sleep(0.05)
            after = font_height()
        if after == before:
            raise AssertionError(f"Ctrl+wheel did not change CSV font size: {before} -> {after}")

        # Clear the full-column selection used by the earlier copy check so it
        # cannot cover the alternating-column background during pixel sampling.
        reset_cell = cell_rect(1, 1)
        reset_client_point = ((reset_cell.left + reset_cell.right) // 2,
                              (reset_cell.top + reset_cell.bottom) // 2)
        reset_screen_point = win32gui.ClientToScreen(hwnd, reset_client_point)
        # This ListView subclass clears m_nCSVSelectedColumn only on an actual
        # body WM_LBUTTONDOWN. Send desktop input at the translated point so
        # pywinauto's wrapper-relative coordinates cannot hit the header or
        # another child after the window is maximized.
        win32api.SetCursorPos(reset_screen_point)
        win32api.mouse_event(win32con.MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
        win32api.mouse_event(win32con.MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
        win32api.SetCursorPos((win32api.GetSystemMetrics(0) - 8,
                               win32api.GetSystemMetrics(1) - 8))
        win32gui.UpdateWindow(hwnd)
        time.sleep(0.4)
        odd_column = cell_pixel(1, 1)
        even_column = cell_pixel(1, 2)
        if even_column != (230, 238, 247) or odd_column == even_column:
            evidence["csv_table_window_rect"] = win32gui.GetWindowRect(hwnd)
            evidence["sampled_points"] = sampled_points
            evidence["odd_column_rgb"] = odd_column
            evidence["even_column_rgb"] = even_column
            evidence["row_1_selected"] = bool(int(SEND_MESSAGE(hwnd, 0x102C, 1, 0)) & 0x0002)
            evidence["font_height_before"] = before
            evidence["font_height_after"] = after
            raise AssertionError(
                f"even-column fill is missing or too subtle: odd={odd_column}, even={even_column}, "
                f"points={sampled_points}, table={evidence['csv_table_window_rect']}"
            )

        header_hwnd = int(SEND_MESSAGE(hwnd, 0x101F, 0, 0))  # LVM_GETHEADER
        header_rect = remote_rect(header_hwnd, 0x1207, 2, wintypes.RECT())  # HDM_GETITEMRECT
        header = window.child_window(handle=header_hwnd).wrapper_object()
        header.click_input(coords=((header_rect.left + header_rect.right) // 2,
                                   (header_rect.top + header_rect.bottom) // 2))
        win32gui.UpdateWindow(hwnd)
        selected_column = cell_pixel(1, 2)
        if selected_column[0] < 230 or selected_column[1] < 180 or selected_column[2] > 120:
            evidence["selected_column_rgb"] = selected_column
            raise AssertionError(f"selected CSV column is not highlighted in search yellow: {selected_column}")

        repaint_times_ms = []
        for _ in range(7):
            started = time.perf_counter()
            win32gui.InvalidateRect(hwnd, None, False)
            win32gui.UpdateWindow(hwnd)
            repaint_times_ms.append((time.perf_counter() - started) * 1000)
        repaint_median_ms = statistics.median(repaint_times_ms)
        repaint_max_ms = max(repaint_times_ms)
        if repaint_max_ms >= 100:
            evidence["repaint_times_ms"] = repaint_times_ms
            raise AssertionError(f"full visible CSV repaint took too long: {repaint_times_ms}")

        window.capture_as_image().save(args.output / "csv-feature-smoke.png")
        toolbar.button(button_index).click()
        deadline = time.time() + 5
        while time.time() < deadline and win32gui.IsWindowVisible(hwnd):
            time.sleep(0.05)
        if win32gui.IsWindowVisible(hwnd):
            raise AssertionError("CSV table did not close before saving the edited empty cell")
        window.set_focus()
        # Mod Start 2026-12-11 Codex: Separate editor writeback from Save; avoid hosted modifier-key races.
        # Previously: window.type_keys("^s")
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30401, 0)  # F_SELECTALL
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30602, 0)  # F_COPY
        win32clipboard.OpenClipboard()
        try:
            document_text = win32clipboard.GetClipboardData(win32con.CF_UNICODETEXT)
        finally:
            win32clipboard.CloseClipboard()
        document_lines = document_text.splitlines()
        if not document_lines[0].startswith("empty-cell-edited,inserted-column-value,Value,Extra3"):
            trace = trace_path.read_text(encoding="utf-16-le") if trace_path.exists() else "<no trace>"
            raise AssertionError(f"empty-cell edit or inserted column did not reach the source document: "
                                 f"{document_lines[:3]!r}; trace={trace!r}")
        if not document_lines[1].startswith("inserted-row-value,,") or not document_lines[2].startswith(
            ",,1,a3"):
            raise AssertionError(f"inserted row/column values were not written into their selected positions: "
                                 f"{document_lines[:3]!r}")
        win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30103, 0)  # F_FILESAVE
        expected_saved_lines = ("empty-cell-edited,inserted-column-value,Value,Extra3", "inserted-row-value,,")
        # Mod End 2026-12-11 Codex
        deadline = time.time() + 10
        saved_bytes = fixture.read_bytes()
        saved_lines = saved_bytes.decode("utf-8-sig").splitlines()
        while time.time() < deadline and not (
            len(saved_lines) >= 2 and saved_lines[0].startswith(expected_saved_lines[0]) and
            saved_lines[1].startswith(expected_saved_lines[1])
        ):
            time.sleep(0.1)
            saved_bytes = fixture.read_bytes()
            saved_lines = saved_bytes.decode("utf-8-sig").splitlines()
        if not (len(saved_lines) >= 2 and saved_lines[0].startswith(expected_saved_lines[0]) and
                saved_lines[1].startswith(expected_saved_lines[1])):
            trace = trace_path.read_text(encoding="utf-16-le") if trace_path.exists() else "<no trace>"
            raise AssertionError(
                "Editing and saving an empty CSV cell did not update the source file: "
                f"actual_lines={saved_lines[:2]!r}, expected_prefixes={expected_saved_lines!r}, "
                f"status_after_enter={status_texts!r}, trace={trace!r}"
            )
        evidence = {
            "status": "passed",
            "empty_cell_typed_and_saved": True,
            "selected_cell_rectangle_copy": rectangle_copy,
            "selected_row_copy_prefix": row_copy[:80],
            "selected_column_copy_prefix": column_copy[:80],
            "full_data_auto_fit_width_px": fitted_width,
            "inserted_row_and_column_values_saved": True,
            "rows": int(SEND_MESSAGE(hwnd, 0x1004, 0, 0)),
            "columns": column_count + 1,
            "odd_column_rgb": odd_column,
            "even_column_rgb": even_column,
            "selected_column_rgb": selected_column,
            "font_height_before": before,
            "font_height_after": after,
            "full_view_repaint_median_ms": round(repaint_median_ms, 2),
            "full_view_repaint_max_ms": round(repaint_max_ms, 2),
        }
        return 0
    finally:
        (args.output / "csv-feature-smoke.json").write_text(
            json.dumps(evidence, ensure_ascii=False, indent=2), encoding="utf-8"
        )
        if app is not None:
            try:
                app.kill()
            except Exception:
                pass


if __name__ == "__main__":
    raise SystemExit(main())

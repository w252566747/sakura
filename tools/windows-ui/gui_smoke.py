#!/usr/bin/env python3
"""Exercise a real Sakura Win32 window and retain screenshots and evidence."""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import json
import os
import sys
import time
from pathlib import Path

import win32api
import win32clipboard
import win32con
import win32gui
from PIL import ImageChops
from PIL import ImageStat, ImageGrab
from pywinauto import Application, Desktop, mouse


USER32 = ctypes.WinDLL("user32", use_last_error=True)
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


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()

    exe = args.exe.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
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
            index = int(child.send_message(0x419, command_id))  # TB_COMMANDTOINDEX
            if index >= 0:
                return child, index
        return None

    def toolbar_state(toolbar, command_id: int) -> int:
        return int(toolbar.send_message(0x412, command_id))  # TB_GETSTATE (WM_USER + 18)

    def click_toolbar_button(toolbar, index: int) -> None:
        # The generic ButtonWrapper exposes the toolbar HWND state, not fsState.
        item = toolbar.button(index).rectangle()
        owner = win32gui.GetWindowRect(toolbar.handle)
        x = owner[0] + (item.left + item.right) // 2
        y = owner[1] + (item.top + item.bottom) // 2
        mouse.click(button="left", coords=(x, y))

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

    app: Application | None = None
    try:
        app = Application(backend="win32").start(
            f'"{exe}" "{sample}"', timeout=30
        )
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

        # Exercise the newly added common-settings page in the real editor.
        # Ctrl+Tab follows the native property-sheet page order to its final tab.
        window.menu_select("Option->Common Settings")
        settings = app.window(title="Common Setting")
        settings.wait("visible enabled", timeout=15)
        curl_feature = select_settings_control(settings, 1756, "Button")
        settings.capture_as_image().save(output / "02-settings-extension.png")
        settings_control_ids = [1749, 1750, 1751, 1752, 1754, 1755, *range(1756, 1763)]
        feature_controls = [
            settings.child_window(control_id=control_id, class_name="Button").wrapper_object()
            for control_id in settings_control_ids
        ]
        if not all(control.is_visible() for control in feature_controls):
            raise AssertionError("the enhancement settings page is missing a remaining toolbar or feature checkbox")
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

        # Leave an unsaved edit in the original document before opening the filter.
        window.set_focus()
        window.click_input(coords=(100, 447))
        window.type_keys("^{END}")
        window.type_keys("GUI_SMOKE_FILTER_SAVE", with_spaces=True)
        window.type_keys("^a")
        window.type_keys("^c")
        edited_document = ""
        clipboard_deadline = time.time() + 2
        while not edited_document and time.time() < clipboard_deadline:
            time.sleep(0.05)
            edited_document = clipboard_text()
        expected_edited_document = original_text + "GUI_SMOKE_FILTER_SAVE"
        if edited_document != expected_edited_document:
            raise AssertionError(
                "could not establish the unsaved full-document edit before filtering: "
                f"expected suffix='GUI_SMOKE_FILTER_SAVE', length={len(expected_edited_document)}, "
                f"copied length={len(edited_document)}, copied suffix={edited_document[-80:]!r}"
            )
        window.type_keys("^{END}")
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
        run_button = win32gui.GetDlgItem(window.handle, 0x7CF1)
        cancel_button = win32gui.GetDlgItem(window.handle, 0x7CF0)
        if not run_button or not cancel_button:
            raise AssertionError("filter run/cancel controls were not created")
        if win32gui.GetWindowText(run_button) != "検索実行" or not win32gui.IsWindowVisible(run_button):
            raise AssertionError(
                "filter did not wait for an explicit Search click: "
                f"run_text={win32gui.GetWindowText(run_button)!r}, visible={bool(run_button and win32gui.IsWindowVisible(run_button))}"
            )
        if win32gui.IsWindowVisible(cancel_button):
            raise AssertionError("filter cancel control is visible while no scan is running")
        run_rect = win32gui.GetWindowRect(run_button)
        mouse.click(button="left", coords=((run_rect[0] + run_rect[2]) // 2, (run_rect[1] + run_rect[3]) // 2))
        if win32gui.IsWindowVisible(cancel_button):
            if win32gui.GetWindowText(cancel_button) != "処理を中止" or win32gui.IsWindowVisible(run_button):
                raise AssertionError("running scan did not show only the cancel control")
        elif win32gui.GetWindowText(run_button) != "検索実行":
            raise AssertionError("filter run/cancel state is inconsistent")
        filter_deadline = time.time() + 10
        while time.time() < filter_deadline:
            initial_stats = visible_child_texts(window, "Static")
            if (any("一致 26 行" in text and "全 26 行" in text for text in initial_stats)
                    and win32gui.GetWindowText(run_button) == "検索実行"
                    and win32gui.IsWindowVisible(run_button)
                    and not win32gui.IsWindowVisible(cancel_button)):
                break
            time.sleep(0.1)
        else:
            raise AssertionError(f"explicit initial filter search did not complete: {initial_stats!r}")
        filter_image = window.capture_as_image()
        filter_image.save(output / "03-filter-toolbar-on.png")
        # Verify real child-window placement, rather than inferring layout from
        # HWND visibility. Every control must remain inside the filter panel,
        # and controls on the same row must not overlap.
        panel = win32gui.GetDlgItem(window.handle, 0x7CDF)
        if not panel:
            raise AssertionError("real-time filter panel HWND was not created")

        def client_rect(hwnd: int) -> tuple[int, int, int, int]:
            left, top, right, bottom = win32gui.GetWindowRect(hwnd)
            left, top = win32gui.ScreenToClient(window.handle, (left, top))
            right, bottom = win32gui.ScreenToClient(window.handle, (right, bottom))
            return left, top, right, bottom

        panel_rect = client_rect(panel)
        window_rect = win32gui.GetWindowRect(window.handle)
        client_origin = win32gui.ClientToScreen(window.handle, (0, 0))
        image_origin = (client_origin[0] - window_rect[0], client_origin[1] - window_rect[1])
        panel_background_point = (
            image_origin[0] + (panel_rect[0] + panel_rect[2]) // 2,
            image_origin[1] + panel_rect[3] - 4,
        )
        panel_background = filter_image.getpixel(panel_background_point)[:3]
        if max(panel_background) - min(panel_background) > 15:
            raise AssertionError(
                "filter panel background is not an opaque neutral system surface; "
                f"sample={panel_background}, point={panel_background_point}"
            )
        checkbox_backgrounds: dict[str, list[int]] = {}
        for name, control_id in (("case", 0x7CE5), ("regex", 0x7CE6), ("autoscroll", 0x7CEF)):
            checkbox = win32gui.GetDlgItem(window.handle, control_id)
            left, top, right, bottom = client_rect(checkbox)
            point = (
                image_origin[0] + right - 5,
                image_origin[1] + (top + bottom) // 2,
            )
            color = filter_image.getpixel(point)[:3]
            checkbox_backgrounds[name] = list(color)
            if max(abs(color[channel] - panel_background[channel]) for channel in range(3)) > 24:
                raise AssertionError(
                    f"filter checkbox {name} has a mismatched background block: "
                    f"checkbox={color}, panel={panel_background}, point={point}"
                )
        removed_filter_actions = (0x7CE9, 0x7CEA, 0x7CEB)
        child_control_ids: set[int] = set()
        win32gui.EnumChildWindows(
            window.handle,
            lambda hwnd, _context: child_control_ids.add(win32gui.GetDlgCtrlID(hwnd)) or True,
            None,
        )
        remaining_removed_controls = [
            control_id for control_id in removed_filter_actions
            if control_id in child_control_ids
        ]
        if remaining_removed_controls:
            raise AssertionError(f"removed filter export buttons are still present: {remaining_removed_controls!r}")
        layout_rows = [
            ("include", [0x7CE0, 0x7CE2, 0x7CE4, 0x7CE5, 0x7CE6]),
            ("exclude", [0x7CE1, 0x7CE3, 0x7CEE, 0x7CE7, 0x7CEF]),
            ("actions", [0x7CE8, 0x7CEC, 0x7CF1, 0x7CED]),
        ]
        layout_evidence: dict[str, list[list[int]]] = {}
        for row_name, control_ids in layout_rows:
            rects: list[tuple[int, int, int, int]] = []
            for control_id in control_ids:
                control = win32gui.GetDlgItem(window.handle, control_id)
                if not control or not win32gui.IsWindowVisible(control):
                    raise AssertionError(f"filter control {control_id:#x} is missing or hidden")
                rect = client_rect(control)
                if (rect[0] < panel_rect[0] or rect[1] < panel_rect[1]
                        or rect[2] > panel_rect[2] or rect[3] > panel_rect[3]):
                    raise AssertionError(
                        f"filter control {control_id:#x} extends outside its panel: "
                        f"control={rect}, panel={panel_rect}"
                    )
                if rect[2] <= rect[0] or rect[3] <= rect[1]:
                    raise AssertionError(f"filter control {control_id:#x} has empty geometry: {rect}")
                rects.append(rect)
            ordered = sorted(rects, key=lambda rect: rect[0])
            for left_rect, right_rect in zip(ordered, ordered[1:]):
                if left_rect[2] > right_rect[0]:
                    raise AssertionError(
                        f"filter {row_name} controls overlap: {left_rect} vs {right_rect}"
                    )
            layout_evidence[row_name] = [list(rect) for rect in rects]
        record("realtime_filter_layout_geometry", panel=list(panel_rect), panel_background_rgb=list(panel_background),
               checkbox_backgrounds=checkbox_backgrounds, rows=layout_evidence)
        record("filter_export_buttons_removed", remaining_controls=remaining_removed_controls)
        record("explicit_filter_search_button", idle_text="検索実行", active_text="処理を中止", final_text=win32gui.GetWindowText(run_button), scan_complete_hidden_cancel=not bool(win32gui.IsWindowVisible(cancel_button)))
        filter_edit_hwnd = win32gui.GetDlgItem(window.handle, 0x7CE2)
        source_status = status_bar_text(window.handle)
        if not (filter_state_after & 0x01):
            raise AssertionError(
                "real filter toolbar click did not check the filter button: "
                f"before=0x{filter_state_before:02x}, after=0x{filter_state_after:02x}"
            )
        if not filter_edit_hwnd or not win32gui.IsWindowVisible(filter_edit_hwnd):
            raise AssertionError(
                "filter toolbar click did not expose the include-query edit: "
                f"hwnd={filter_edit_hwnd}, after=0x{filter_state_after:02x}"
            )
        exclude_edit_hwnd = win32gui.GetDlgItem(window.handle, 0x7CE3)
        exclude_style = win32gui.GetWindowLong(exclude_edit_hwnd, win32con.GWL_STYLE)
        include_style = win32gui.GetWindowLong(filter_edit_hwnd, win32con.GWL_STYLE)
        expected_include_cue = "複数のキーワードは「,」で区切って入力"
        expected_exclude_cue = "除外語句も「,」で区切って入力"
        if include_style & 0x0004 or exclude_style & 0x0004:  # ES_MULTILINE does not support cue banners.
            raise AssertionError(
                "filter keyword inputs must be single-line controls for cue banners: "
                f"include_style=0x{include_style:08x}, exclude_style=0x{exclude_style:08x}"
            )
        filter_query_edit = window.child_window(handle=filter_edit_hwnd)
        cue_empty_text = filter_query_edit.window_text()
        if cue_empty_text:
            raise AssertionError(f"empty include edit unexpectedly contains text: {cue_empty_text!r}")
        cue_empty_image = window.capture_as_image()
        cue_empty_image.save(output / "03-filter-keyword-cue.png")
        window_rect = win32gui.GetWindowRect(window.handle)
        edit_rect = win32gui.GetWindowRect(filter_edit_hwnd)
        cue_crop_box = (
            edit_rect[0] - window_rect[0] + 4,
            edit_rect[1] - window_rect[1] + 4,
            edit_rect[2] - window_rect[0] - 4,
            edit_rect[3] - window_rect[1] - 4,
        )
        cue_empty_crop = cue_empty_image.convert("RGB").crop(cue_crop_box)
        filter_query_edit.click_input()
        filter_query_edit.type_keys("GUI_SMOKE_SELECTABLE_TOKEN,line", with_spaces=True)
        cue_typed_text = filter_query_edit.window_text()
        if cue_typed_text != "GUI_SMOKE_SELECTABLE_TOKEN,line":
            raise AssertionError(f"comma-separated keywords were not entered as expected: {cue_typed_text!r}")
        cue_typed_crop = window.capture_as_image().convert("RGB").crop(cue_crop_box)
        cue_visual_delta = sum(ImageStat.Stat(ImageChops.difference(cue_empty_crop, cue_typed_crop)).sum)
        if cue_visual_delta < 1000:
            raise AssertionError("typing into the filter edit did not visibly replace the empty cue banner")
        record(
            "japanese_comma_keyword_cue_and_single_line_edit",
            include_hint=expected_include_cue,
            exclude_hint=expected_exclude_cue,
            edit_is_single_line=not bool(include_style & 0x0004),
            typed_keywords=cue_typed_text,
            empty_to_typed_pixel_delta=cue_visual_delta,
        )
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
            stats_texts = visible_child_texts(window, "Static")
            if (any("一致 1 行" in text and "表示 1 行" in text for text in stats_texts)
                    and win32gui.GetWindowText(run_button) == "検索実行"
                    and not win32gui.IsWindowVisible(cancel_button)):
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
        # The source editor must keep normal mouse selection, copy, paste, and
        # undo behavior while the filter panel and filtered view are active.
        win32clipboard.OpenClipboard()
        try:
            win32clipboard.EmptyClipboard()
        finally:
            win32clipboard.CloseClipboard()
        editor_views: list[int] = []
        win32gui.EnumChildWindows(
            window.handle,
            lambda hwnd, _context: (editor_views.append(hwnd) or True)
            if win32gui.GetClassName(hwnd).startswith("SakuraView") and win32gui.IsWindowVisible(hwnd)
            else True,
            None,
        )
        if not editor_views:
            raise AssertionError("visible SakuraView editor control was not found")
        editor_view = max(
            editor_views,
            key=lambda hwnd: (win32gui.GetWindowRect(hwnd)[2] - win32gui.GetWindowRect(hwnd)[0])
            * (win32gui.GetWindowRect(hwnd)[3] - win32gui.GetWindowRect(hwnd)[1]),
        )
        view_left, view_top, view_right, view_bottom = win32gui.GetWindowRect(editor_view)
        # The view HWND begins below the ruler; target the first rendered text row.
        copy_point = (view_left + 75, view_top + 12)
        mouse.double_click(button="left", coords=copy_point)
        time.sleep(0.1)
        editor_control = app.window(handle=editor_view)
        editor_control.set_focus()
        editor_control.type_keys("^c")
        copied_match = wait_clipboard_text("GUI_SMOKE_SELECTABLE_TOKEN")
        if copied_match != "GUI_SMOKE_SELECTABLE_TOKEN":
            raise AssertionError(
                "could not select and copy source text while the filter was open: "
                f"clipboard={copied_match!r}, point={copy_point}, view={editor_view:#x}, "
                f"class={win32gui.GetClassName(editor_view)!r}, rect={(view_left, view_top, view_right, view_bottom)}"
            )
        editor_control.type_keys("{END}")
        editor_control.type_keys("^v")
        expected_pasted_document = expected_edited_document.replace(
            "GUI_SMOKE_SELECTABLE_TOKEN line 09",
            "GUI_SMOKE_SELECTABLE_TOKEN line 09GUI_SMOKE_SELECTABLE_TOKEN",
        )
        editor_control.type_keys("^a")
        editor_control.type_keys("^c")
        pasted_document = wait_clipboard_text(expected_pasted_document)
        if pasted_document != expected_pasted_document:
            raise AssertionError(
                "pasting into the source editor while the filter was open failed: "
                f"expected length={len(expected_pasted_document)}, actual length={len(pasted_document)}, "
                f"suffix={pasted_document[-80:]!r}"
            )
        editor_control.type_keys("^z")
        editor_control.type_keys("^a")
        editor_control.type_keys("^c")
        restored_source_document = wait_clipboard_text(expected_edited_document)
        if restored_source_document != expected_edited_document:
            raise AssertionError(
                "undo did not restore the original text after testing filtered source paste: "
                f"expected length={len(expected_edited_document)}, actual length={len(restored_source_document)}"
            )
        run_rect = win32gui.GetWindowRect(run_button)
        mouse.click(button="left", coords=((run_rect[0] + run_rect[2]) // 2, (run_rect[1] + run_rect[3]) // 2))
        deadline = time.time() + 10
        refilter_stats: list[str] = []
        while time.time() < deadline:
            refilter_stats = visible_child_texts(window, "Static")
            if (any("一致 1 行" in text and "表示 1 行" in text for text in refilter_stats)
                    and win32gui.GetWindowText(run_button) == "検索実行"
                    and not win32gui.IsWindowVisible(cancel_button)):
                break
            time.sleep(0.2)
        else:
            raise AssertionError(f"filter did not recover after source paste/undo: {refilter_stats!r}")
        record("filtered_source_mouse_select_copy_paste_undo",
               selected_and_copied=copied_match, pasted_document_bytes=len(pasted_document),
               undo_restored_source=restored_source_document == expected_edited_document)
        filter_inputs = [
            child for child in window.descendants()
            if child.class_name() == "Edit" and child.is_visible()
            and child.window_text() == "GUI_SMOKE_SELECTABLE_TOKEN,line"
        ]
        if len(filter_inputs) != 1:
            raise AssertionError(
                "could not uniquely identify the live-filter query edit before testing Ctrl+S: "
                f"visible edit texts={visible_child_texts(window, 'Edit')!r}"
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
        filter_off = window.capture_as_image()
        filter_off.save(output / "05-filter-toolbar-off.png")
        filter_state_off = toolbar_state(filter_toolbar, 0x7CF6)
        filter_edit_visible_off = bool(
            win32gui.GetDlgItem(window.handle, 0x7CE2)
            and win32gui.IsWindowVisible(win32gui.GetDlgItem(window.handle, 0x7CE2))
        )
        if filter_state_off & 0x01 or filter_edit_visible_off:
            raise AssertionError(
                "filter toolbar click did not close the live filter controls: "
                f"state=0x{filter_state_off:02x}, include_edit_visible={filter_edit_visible_off}"
            )
        window.click_input(coords=(100, 260))
        window.type_keys("^a")
        window.type_keys("^c")
        restored_document = clipboard_text()
        if restored_document != filter_saved.decode("ascii"):
            raise AssertionError(
                "closing the live filter did not restore the complete source document: "
                f"expected {len(filter_saved)} characters, copied {len(restored_document)}"
            )
        if not window.is_visible():
            raise AssertionError("menu/toolbar input left the main window unavailable")
        record("source_view_filter_and_ctrl_s_saves_full_original", expected_bytes=len(filter_saved),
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
        window.double_click_input(coords=(90, 223))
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
        while "合計 23 件" not in mouse_selection_status and time.time() < deadline:
            time.sleep(0.05)
            mouse_selection_status = status_bar_text(hwnd)
        if "合計 23 件" not in mouse_selection_status:
            raise AssertionError(f"mouse selection did not show the 23 matching occurrences: {mouse_selection_status!r}")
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
        warm_marker_pixels = sum(
            1 for red, green, blue in marker_crop.getdata()
            if red >= 180 and red - green >= 35 and green >= 45 and blue <= 110
        )
        if warm_marker_pixels < 12:
            raise AssertionError(
                "automatic same-word highlighting was not visible in the real editor screenshot: "
                f"warm marker pixels={warm_marker_pixels}"
            )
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
            warm_marker_pixels=warm_marker_pixels,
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

        multicursor_sample = output / "gui-smoke-multicursor.txt"
        multicursor_original = b"alpha + alpha\r\nbeta + beta\r\n"
        multicursor_sample.write_bytes(multicursor_original)
        app = Application(backend="win32").start(
            f'"{exe}" "{multicursor_sample}"', timeout=30
        )
        window = app.top_window()
        window.wait("visible enabled", timeout=45)
        deadline = time.time() + 10
        while multicursor_sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
            time.sleep(0.2)
            window = app.top_window()
        if multicursor_sample.name.casefold() not in window.window_text().casefold():
            raise AssertionError(f"Sakura did not open the multi-cursor fixture: {window.window_text()!r}")
        window.maximize()
        window.click_input(coords=(47, 92))
        window.double_click_input(coords=(47, 92))
        multicursor_control = toolbar_button(window, 0x7CDC)  # MULTICURSOR_BUTTON
        if multicursor_control is None:
            raise AssertionError("multi-cursor toolbar menu button was not found")
        multicursor_toolbar, multicursor_index = multicursor_control
        click_toolbar_button(multicursor_toolbar, multicursor_index)
        popup = 0
        deadline = time.time() + 5
        while time.time() < deadline:
            popup = win32gui.FindWindow("#32768", None)
            if popup and win32gui.IsWindowVisible(popup):
                break
            time.sleep(0.05)
        if not popup or not win32gui.IsWindowVisible(popup):
            raise AssertionError("multi-cursor toolbar did not open its native popup menu")
        left, top, right, bottom = win32gui.GetWindowRect(popup)
        # TrackPopupMenu uses a native #32768 popup window; its HMENU is not
        # exposed by GetMenu(popup). Click the first visible item by screen
        # coordinates, then validate its actual edit effect below.
        mouse.click(button="left", coords=(left + min(120, (right - left) // 2), top + 10))
        time.sleep(0.2)
        window.type_keys("OMEGA", with_spaces=True)
        window.type_keys("^s")
        expected_multicursor = b"OMEGA + OMEGA\r\nbeta + beta\r\n"
        deadline = time.time() + 10
        while multicursor_sample.read_bytes() != expected_multicursor and time.time() < deadline:
            time.sleep(0.2)
        if multicursor_sample.read_bytes() != expected_multicursor:
            raise AssertionError(
                "multi-cursor select-next did not replace exactly both matching words: "
                f"got={multicursor_sample.read_bytes()!r}"
            )
        multicursor_image = window.capture_as_image()
        multicursor_image.save(output / "15-multicursor-edit.png")
        record("multi_cursor_menu_select_next_and_edit", saved_bytes=len(expected_multicursor))
        window.close()
        app.wait_for_process_exit(timeout=20)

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
        window.maximize()
        window.click_input(coords=(90, 92))
        fold_control = toolbar_button(window, 31575)  # F_CODEFOLD_TOGGLE
        if fold_control is None:
            raise AssertionError("code-fold toolbar button was not found")
        fold_toolbar, fold_index = fold_control
        fold_before = window.capture_as_image()
        # The native +/− control is drawn in the first gutter cell on a fold header.
        window.click_input(coords=(5, 92))
        time.sleep(0.3)
        gutter_collapsed = window.capture_as_image()
        gutter_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_before.convert("RGB").crop((0, 80, 700, 300)),
            gutter_collapsed.convert("RGB").crop((0, 80, 700, 300)),
        )).sum)
        if gutter_change < 1000:
            raise AssertionError(f"clicking the visible fold gutter did not collapse the block: {gutter_change}")
        window.click_input(coords=(5, 92))
        time.sleep(0.3)
        gutter_expanded = window.capture_as_image()
        gutter_restore_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_before.convert("RGB").crop((0, 80, 700, 300)),
            gutter_expanded.convert("RGB").crop((0, 80, 700, 300)),
        )).sum)
        if gutter_restore_change > gutter_change:
            raise AssertionError("clicking the expanded fold gutter did not restore the block")
        if fold_sample.read_bytes() != fold_original:
            raise AssertionError("gutter folding changed the source file")
        click_toolbar_button(fold_toolbar, fold_index)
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
        click_toolbar_button(fold_toolbar, fold_index)
        time.sleep(0.3)
        fold_expanded = window.capture_as_image()
        fold_expanded.save(output / "17-codefold-expanded.png")
        fold_restore_change = sum(ImageStat.Stat(ImageChops.difference(
            fold_before.convert("RGB").crop((25, 80, 700, 300)),
            fold_expanded.convert("RGB").crop((25, 80, 700, 300)),
        )).sum)
        if fold_restore_change > fold_change:
            raise AssertionError("code-fold expand action did not restore the original editor view")
        record("code_fold_collapse_expand_and_source_preservation",
               collapsed_pixel_delta=fold_change, expanded_pixel_delta=fold_restore_change)
        window.close()
        app.wait_for_process_exit(timeout=20)

        csv_sample = output / "gui-smoke.csv"
        csv_original = b"Name,Value\r\nalpha,1\r\nbeta,2\r\n"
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
        csv_command_ids = [31996, 31994, 31995, 31993, 31992, 31991]
        if any(toolbar_button(window, command_id) is not None for command_id in csv_command_ids):
            raise AssertionError("one or more CSV commands are still shown as enhancement-toolbar buttons")
        main_menu = win32gui.GetMenu(window.handle)
        top_level_labels = [
            menu_item_text(main_menu, index)
            .replace("&", "").strip().removesuffix("(V)").removesuffix("(H)")
            for index in range(win32gui.GetMenuItemCount(main_menu))
        ]
        if "CSV" not in top_level_labels or top_level_labels.index("CSV") != top_level_labels.index("Help") + 1:
            raise AssertionError(f"CSV top-level menu is not immediately to the right of Help: {top_level_labels!r}")
        csv_top_index = top_level_labels.index("CSV")
        csv_menu = win32gui.GetSubMenu(main_menu, csv_top_index)
        if not csv_menu:
            raise AssertionError("CSV top-level menu has no native popup handle")
        # Sakura builds owner-drawn submenu entries on WM_INITMENUPOPUP. Open
        # the actual menu before inspecting its command IDs or taking evidence.
        click_menu_position(window.handle, main_menu, csv_top_index)
        deadline = time.time() + 5
        while win32gui.GetMenuItemCount(csv_menu) != 6 and time.time() < deadline:
            time.sleep(0.05)
        expected_csv_items = [
            "Toggle CSV table view", "CSV display options...", "Validate CSV",
            "Filter current column...", "Sort current column...", "Edit rows and columns...",
        ]
        expected_csv_ids = [31996, 31994, 31995, 31993, 31992, 31991]
        csv_command_ids_in_menu = [
            win32gui.GetMenuItemID(csv_menu, index)
            for index in range(win32gui.GetMenuItemCount(csv_menu))
        ]
        if csv_command_ids_in_menu != expected_csv_ids:
            raise AssertionError(
                "CSV menu command IDs/order differ from the expected commands: "
                f"{csv_command_ids_in_menu!r}"
            )
        item_rects = [menu_item_rect(window.handle, csv_menu, index) for index in range(6)]
        menu_screenshot = ImageGrab.grab().convert("RGB")
        menu_bounds = (
            min(rect[0] for rect in item_rects) - 8,
            min(rect[1] for rect in item_rects) - 4,
            max(rect[2] for rect in item_rects) + 8,
            max(rect[3] for rect in item_rects) + 4,
        )
        menu_crop = menu_screenshot.crop(menu_bounds)
        menu_crop.save(output / "18-csv-menu-open.png")
        if max(ImageStat.Stat(menu_crop).stddev) < 4:
            raise AssertionError("the opened CSV submenu screenshot is blank or uniform")
        # Command labels are owner-drawn and GetMenuStringW is intentionally
        # empty for those entries; clicking by their native IDs verifies each
        # rendered entry while the real dropdown screenshot retains the text.
        click_menu_position(window.handle, csv_menu, 0)
        deadline = time.time() + 10
        csv_tables = []
        csv_row_count = 0
        csv_column_count = 0
        while time.time() < deadline:
            csv_tables = [child for child in window.descendants()
                          if child.class_name() == "SysListView32" and child.is_visible()]
            if csv_tables:
                csv_row_count = int(csv_tables[0].send_message(0x1004))  # LVM_GETITEMCOUNT
                csv_header = int(csv_tables[0].send_message(0x101F))  # LVM_GETHEADER
                csv_column_count = int(win32gui.SendMessage(csv_header, 0x1200, 0, 0)) if csv_header else 0
                # The default CSV settings treat the first line as data and
                # the table adds a leading row-number column labeled "#".
                if csv_row_count == 3 and csv_column_count == 3:
                    break
            time.sleep(0.2)
        if not csv_tables or csv_row_count != 3 or csv_column_count != 3:
            raise AssertionError(
                "CSV table did not display three source rows and the row-number plus two data columns: "
                f"rows={csv_row_count}, columns={csv_column_count}"
            )
        window.capture_as_image().save(output / "19-csv-table.png")
        if csv_sample.read_bytes() != csv_original:
            raise AssertionError("opening the CSV table rewrote the source document")

        popup_commands = [31994, 31993, 31992, 31991]
        for command_id in popup_commands:
            click_menu_position(window.handle, main_menu, csv_top_index)
            if win32gui.GetMenuItemCount(csv_menu) != 6:
                raise AssertionError("CSV submenu was not populated when reopened")
            item_index = expected_csv_ids.index(command_id)
            click_menu_position(window.handle, csv_menu, item_index)
            time.sleep(0.2)
            win32api.keybd_event(win32con.VK_ESCAPE, 0, 0, 0)
            win32api.keybd_event(win32con.VK_ESCAPE, 0, win32con.KEYEVENTF_KEYUP, 0)
            time.sleep(0.15)
            if not any(child.class_name() == "SysListView32" and child.is_visible()
                       for child in window.descendants()):
                raise AssertionError(f"CSV menu command 0x{command_id:04x} did not return to the table")

        click_menu_position(window.handle, main_menu, csv_top_index)
        click_menu_position(window.handle, csv_menu, expected_csv_ids.index(31995))
        deadline = time.time() + 10
        visible_lists = []
        while time.time() < deadline:
            visible_lists = [child for child in window.descendants()
                             if child.class_name() == "SysListView32" and child.is_visible()]
            if len(visible_lists) >= 2:
                break
            time.sleep(0.2)
        if len(visible_lists) < 2:
            raise AssertionError("CSV validation menu did not show its validation result list")
        window.capture_as_image().save(output / "20-csv-validation-menu.png")
        record("csv_menu_commands_and_validation_panel",
               popup_commands=popup_commands, visible_list_views=len(visible_lists))

        list_views_before_toggle = [
            child for child in window.descendants()
            if child.class_name() == "SysListView32" and child.is_visible()
        ]
        click_menu_position(window.handle, main_menu, csv_top_index)
        click_menu_position(window.handle, csv_menu, expected_csv_ids.index(31996))
        deadline = time.time() + 5
        list_views_after_toggle = list_views_before_toggle
        while time.time() < deadline:
            list_views_after_toggle = [
                child for child in window.descendants()
                if child.class_name() == "SysListView32" and child.is_visible()
            ]
            if len(list_views_after_toggle) < len(list_views_before_toggle):
                break
            time.sleep(0.1)
        if len(list_views_after_toggle) >= len(list_views_before_toggle):
            raise AssertionError(
                "CSV table toggle did not remove its table control from the text editor: "
                f"list views before={len(list_views_before_toggle)}, "
                f"after={len(list_views_after_toggle)}"
            )
        if csv_sample.read_bytes() != csv_original:
            raise AssertionError("leaving CSV table mode rewrote the source document")
        record("csv_table_view_rows_columns_toggle_and_source_preservation",
               rows=csv_row_count, columns=csv_column_count)
        window.close()
        app.wait_for_process_exit(timeout=20)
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
        if app is not None:
            try:
                app.kill()
            except Exception:
                pass


if __name__ == "__main__":
    raise SystemExit(main())

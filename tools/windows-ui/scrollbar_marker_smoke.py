#!/usr/bin/env python3
"""Exercise scrollbar marker paint, category visibility, tooltip, and navigation."""

from __future__ import annotations

import argparse
import ctypes
import json
import time
from ctypes import wintypes
from pathlib import Path

import win32api
import win32con
import win32gui
from PIL import ImageChops, ImageGrab, ImageStat
from pywinauto import Application, mouse


class SCROLLINFO(ctypes.Structure):
    _fields_ = [
        ("cbSize", ctypes.c_uint),
        ("fMask", ctypes.c_uint),
        ("nMin", ctypes.c_int),
        ("nMax", ctypes.c_int),
        ("nPage", ctypes.c_uint),
        ("nPos", ctypes.c_int),
        ("nTrackPos", ctypes.c_int),
    ]


USER32 = ctypes.WinDLL("user32", use_last_error=True)
_GET_SCROLL_INFO = USER32.GetScrollInfo
_GET_SCROLL_INFO.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.POINTER(SCROLLINFO)]
_GET_SCROLL_INFO.restype = ctypes.c_bool
_GET_MENU_ITEM_RECT = USER32.GetMenuItemRect
_GET_MENU_ITEM_RECT.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint,
                                ctypes.POINTER(wintypes.RECT)]
_GET_MENU_ITEM_RECT.restype = ctypes.c_bool
_GET_MENU_STRING = USER32.GetMenuStringW
_GET_MENU_STRING.argtypes = [ctypes.c_void_p, ctypes.c_uint, wintypes.LPWSTR,
                             ctypes.c_int, ctypes.c_uint]
_GET_MENU_STRING.restype = ctypes.c_int


def scroll_position(hwnd: int) -> int:
    info = SCROLLINFO()
    info.cbSize = ctypes.sizeof(info)
    info.fMask = 0x0017  # SIF_RANGE | SIF_PAGE | SIF_POS | SIF_TRACKPOS
    if not _GET_SCROLL_INFO(hwnd, win32con.SB_CTL, ctypes.byref(info)):
        raise ctypes.WinError(ctypes.get_last_error())
    return int(info.nPos)


def menu_text(menu: int, index: int) -> str:
    buffer = ctypes.create_unicode_buffer(256)
    _GET_MENU_STRING(menu, index, buffer, len(buffer), win32con.MF_BYPOSITION)
    return buffer.value


def choose_menu_item(owner: int, menu: int, index: int) -> None:
    rect = wintypes.RECT()
    if not _GET_MENU_ITEM_RECT(owner, menu, index, ctypes.byref(rect)):
        raise ctypes.WinError(ctypes.get_last_error())
    mouse.click(button="left", coords=((rect.left + rect.right) // 2,
                                        (rect.top + rect.bottom) // 2))


def virtual_desktop_origin() -> tuple[int, int]:
    return (win32api.GetSystemMetrics(win32con.SM_XVIRTUALSCREEN),
            win32api.GetSystemMetrics(win32con.SM_YVIRTUALSCREEN))


def capture_virtual_desktop():
    return ImageGrab.grab(all_screens=True)


def screen_rect_in_capture(rect: tuple[int, int, int, int]) -> tuple[int, int, int, int]:
    origin_x, origin_y = virtual_desktop_origin()
    left, top, right, bottom = rect
    return (left - origin_x, top - origin_y, right - origin_x, bottom - origin_y)


def capture_screen_rect(rect: tuple[int, int, int, int]):
    return capture_virtual_desktop().crop(screen_rect_in_capture(rect))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    sample = output / "scrollbar-marker-smoke.txt"
    sample.write_text("\r\n".join(
        f"SCROLLBAR_MARKER_TARGET line {line:03d}" for line in range(1, 501)
    ), encoding="ascii", newline="")

    app = Application(backend="win32").start(f'"{exe}" "{sample}"', timeout=30)
    window = app.top_window()
    window.wait("visible enabled", timeout=45)
    deadline = time.time() + 10
    while sample.name.casefold() not in window.window_text().casefold() and time.time() < deadline:
        time.sleep(0.1)
        window = app.top_window()
    if sample.name.casefold() not in window.window_text().casefold():
        raise AssertionError(f"scrollbar marker fixture did not open: {window.window_text()!r}")
    window.maximize()
    window.set_focus()

    views: list[int] = []
    scrollbars: list[int] = []

    def collect(hwnd: int, _context: object) -> bool:
        if not win32gui.IsWindowVisible(hwnd):
            return True
        name = win32gui.GetClassName(hwnd)
        if name.startswith("SakuraView"):
            views.append(hwnd)
        elif name.casefold() == "scrollbar":
            rect = win32gui.GetWindowRect(hwnd)
            if rect[3] - rect[1] > 300 and rect[2] - rect[0] < 80:
                scrollbars.append(hwnd)
        return True

    win32gui.EnumChildWindows(window.handle, collect, None)
    if not views or not scrollbars:
        raise AssertionError(f"editor view/vertical scrollbar missing: views={views!r}, bars={scrollbars!r}")
    view = max(views, key=lambda h: (win32gui.GetWindowRect(h)[2] - win32gui.GetWindowRect(h)[0])
               * (win32gui.GetWindowRect(h)[3] - win32gui.GetWindowRect(h)[1]))
    scrollbar = max(scrollbars, key=lambda h: win32gui.GetWindowRect(h)[3] - win32gui.GetWindowRect(h)[1])
    scroll_rect = win32gui.GetWindowRect(scrollbar)
    baseline = capture_screen_rect(scroll_rect).convert("RGB")

    editor = app.window(handle=view)
    editor.set_focus()
    editor.type_keys("^{HOME}")
    win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30970, 0)  # F_BOOKMARK_SET
    editor.type_keys("{DOWN 249}")
    win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30970, 0)
    editor.type_keys("^{END}")
    win32gui.SendMessage(window.handle, win32con.WM_COMMAND, 30970, 0)
    editor.type_keys("^{HOME}")

    marked = baseline
    deadline = time.time() + 8
    while time.time() < deadline:
        time.sleep(0.2)
        marked = capture_screen_rect(win32gui.GetWindowRect(scrollbar)).convert("RGB")
        if sum(ImageStat.Stat(ImageChops.difference(baseline, marked)).sum) > 40:
            break
    marker_paint_delta = sum(ImageStat.Stat(ImageChops.difference(baseline, marked)).sum)
    marked.save(output / "scrollbar-markers-visible.png")
    if marker_paint_delta <= 40:
        raise AssertionError("bookmark markers were not painted in the real scrollbar")

    # Open the actual scrollbar menu and hide only the bookmark lane.
    rect = win32gui.GetWindowRect(scrollbar)
    menu_point = (rect[2] - 5, rect[1] + (rect[3] - rect[1]) // 2)
    mouse.right_click(coords=menu_point)
    deadline = time.time() + 5
    popup = 0
    while time.time() < deadline:
        popup = win32gui.FindWindow("#32768", None)
        if popup and win32gui.IsWindowVisible(popup):
            break
        time.sleep(0.05)
    if not popup:
        raise AssertionError("right-clicking the scrollbar did not open marker settings")
    menu = int(win32gui.SendMessage(popup, 0x01E1, 0, 0))
    bookmark_index = next((i for i in range(win32gui.GetMenuItemCount(menu))
                           if menu_text(menu, i) == "ブックマーク"), -1)
    if bookmark_index < 0:
        raise AssertionError("scrollbar marker menu is missing the bookmark category")
    choose_menu_item(view, menu, bookmark_index)
    time.sleep(0.4)
    hidden = capture_screen_rect(win32gui.GetWindowRect(scrollbar)).convert("RGB")
    hidden_delta = sum(ImageStat.Stat(ImageChops.difference(marked, hidden)).sum)
    hidden.save(output / "scrollbar-bookmark-markers-hidden.png")
    if hidden_delta <= 40:
        raise AssertionError("hiding the bookmark category did not change scrollbar pixels")

    # Re-enable the lane through the same real menu, then test hover feedback and navigation.
    rect = win32gui.GetWindowRect(scrollbar)
    mouse.right_click(coords=(rect[2] - 5, rect[1] + (rect[3] - rect[1]) // 2))
    deadline = time.time() + 5
    popup = 0
    while time.time() < deadline:
        popup = win32gui.FindWindow("#32768", None)
        if popup and win32gui.IsWindowVisible(popup):
            break
        time.sleep(0.05)
    if not popup:
        raise AssertionError("scrollbar settings did not reopen after hiding a category")
    menu = int(win32gui.SendMessage(popup, 0x01E1, 0, 0))
    bookmark_index = next((i for i in range(win32gui.GetMenuItemCount(menu))
                           if menu_text(menu, i) == "ブックマーク"), -1)
    if bookmark_index < 0:
        raise AssertionError("bookmark category disappeared from scrollbar settings")
    choose_menu_item(view, menu, bookmark_index)
    time.sleep(0.4)

    bar_rect = win32gui.GetWindowRect(scrollbar)
    client = win32gui.GetClientRect(scrollbar)
    client_width = client[2] - client[0]
    client_height = client[3] - client[1]
    track_top = win32api.GetSystemMetrics(win32con.SM_CYVSCROLL)
    track_height = max(0, client_height - track_top * 2)
    target_local = (track_top + (track_height - 1) // 2)
    target_screen = (bar_rect[0] + client_width - 5, bar_rect[1] + target_local)
    before_hover = capture_virtual_desktop().convert("RGB")
    win32api.SetCursorPos(target_screen)
    time.sleep(0.8)
    hovered = capture_virtual_desktop().convert("RGB")
    hovered.save(output / "scrollbar-marker-tooltip.png")
    tooltip_delta = sum(ImageStat.Stat(ImageChops.difference(before_hover, hovered)).sum)
    tooltips: list[tuple[int, tuple[int, int, int, int]]] = []

    def collect_marker_tooltip(hwnd: int, _context: object) -> bool:
        if (win32gui.GetClassName(hwnd) == "tooltips_class32"
                and win32gui.IsWindowVisible(hwnd)):
            tooltips.append((hwnd, win32gui.GetWindowRect(hwnd)))
        return True

    win32gui.EnumWindows(collect_marker_tooltip, None)
    if not tooltips:
        raise AssertionError("hovering a bookmark tick did not activate a visible scrollbar tooltip")
    # Tracking tooltips can be owned by the scrollbar child window instead of
    # the editor view. Identify this tooltip by its on-screen position beside
    # the hovered tick; unrelated tooltips elsewhere on the desktop do not pass.
    def tooltip_distance(item: tuple[int, tuple[int, int, int, int]]) -> int:
        _, candidate = item
        dx = max(candidate[0] - target_screen[0], 0, target_screen[0] - candidate[2])
        dy = max(candidate[1] - target_screen[1], 0, target_screen[1] - candidate[3])
        return max(dx, dy)

    tooltip_hwnd, tooltip_rect = min(tooltips, key=tooltip_distance)
    if tooltip_distance((tooltip_hwnd, tooltip_rect)) > 60:
        raise AssertionError(
            "no visible scrollbar tooltip appeared beside the hovered marker: "
            f"{target_screen=}, tooltip_rects={[rect for _, rect in tooltips]!r}"
        )
    tooltip_capture_rect = screen_rect_in_capture(tooltip_rect)
    if (tooltip_rect[2] <= tooltip_rect[0] or tooltip_rect[3] <= tooltip_rect[1]
            or tooltip_capture_rect[0] < 0 or tooltip_capture_rect[1] < 0
            or tooltip_capture_rect[2] > hovered.width or tooltip_capture_rect[3] > hovered.height):
        raise AssertionError(
            "scrollbar marker tooltip is outside the captured virtual desktop: "
            f"{tooltip_rect=}, {tooltip_capture_rect=}, capture_size={hovered.size}, "
            f"virtual_origin={virtual_desktop_origin()}"
        )
    near_horizontal = min(abs(tooltip_rect[0] - target_screen[0]),
                          abs(tooltip_rect[2] - target_screen[0]))
    near_vertical = min(abs(tooltip_rect[1] - target_screen[1]),
                        abs(tooltip_rect[3] - target_screen[1]))
    tooltip_image = hovered.crop(tooltip_capture_rect)
    tooltip_text_pixels = sum(1 for red, green, blue in tooltip_image.getdata()
                              if max(red, green, blue) < 160)
    if near_horizontal > 60 or near_vertical > 60 or tooltip_text_pixels < 8:
        raise AssertionError(
            "scrollbar tooltip is not visibly rendered beside its marker: "
            f"{tooltip_rect=}, {target_screen=}, {tooltip_text_pixels=}, {tooltip_delta=}"
        )
    before_position = scroll_position(scrollbar)
    mouse.click(button="left", coords=target_screen)
    deadline = time.time() + 5
    after_position = scroll_position(scrollbar)
    while time.time() < deadline and after_position == before_position:
        time.sleep(0.1)
        after_position = scroll_position(scrollbar)
    if after_position == before_position:
        raise AssertionError(f"clicking the bookmark overview tick did not scroll: {before_position=}")

    # Restore the caret to the selected overview location before closing.
    scrolled = capture_screen_rect(win32gui.GetWindowRect(scrollbar)).convert("RGB")
    scrolled.save(output / "scrollbar-marker-after-navigation.png")
    result = {
        "status": "passed",
        "fixture_lines": 500,
        "marker_paint_pixel_delta": marker_paint_delta,
        "hidden_category_pixel_delta": hidden_delta,
        "hover_tooltip_screen_pixel_delta": tooltip_delta,
        "hover_tooltip_rect": tooltip_rect,
        "hover_tooltip_text_pixels": tooltip_text_pixels,
        "hover_tooltip_owner_class": win32gui.GetClassName(win32gui.GetWindow(tooltip_hwnd, win32con.GW_OWNER)),
        "hover_tooltip_owner_is_editor_or_child": (
            win32gui.GetWindow(tooltip_hwnd, win32con.GW_OWNER) == view
            or win32gui.IsChild(window.handle, win32gui.GetWindow(tooltip_hwnd, win32con.GW_OWNER))
        ),
        "navigation_scroll_position_before": before_position,
        "navigation_scroll_position_after": after_position,
        "category": "ブックマーク",
    }
    (output / "scrollbar-marker-smoke.json").write_text(
        json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    window.close()
    try:
        app.wait_for_process_exit(timeout=20)
    except Exception:
        app.kill()
    # GitHub's Windows console can default to cp1252 even though the JSON
    # evidence is UTF-8. Escaping non-ASCII keeps the status line portable.
    print(json.dumps(result, ensure_ascii=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

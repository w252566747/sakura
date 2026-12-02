#!/usr/bin/env python3
"""Observe Control transitions around startup; never inject or release keys.

Run on the affected Windows session:
  python ctrl_startup_probe.py --exe C:\\path\\sakura.exe --output ctrl-evidence.json
Only Control events and state changes are recorded, not typed text. An injected
event flag does NOT identify its originating process. Ordinary Windows CI
cannot reproduce a user's keyboard driver, remapping software or input device.
"""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=float, default=30)
    args = parser.parse_args()
    if sys.platform != 'win32':
        parser.error('Run this read-only input observer on Windows.')
    exe = args.exe.resolve(strict=True)
    if not 5 <= args.seconds <= 300:
        parser.error('--seconds must be between 5 and 300')
    user32 = ctypes.WinDLL('user32', use_last_error=True)
    kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
    callback_type = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, ctypes.c_int,
                                     wintypes.WPARAM, wintypes.LPARAM)

    class KeyEvent(ctypes.Structure):
        _fields_ = [('vkCode', wintypes.DWORD), ('scanCode', wintypes.DWORD),
                    ('flags', wintypes.DWORD), ('time', wintypes.DWORD),
                    ('extraInfo', ctypes.c_size_t)]

    class StickyKeys(ctypes.Structure):
        _fields_ = [('cbSize', wintypes.UINT), ('dwFlags', wintypes.DWORD)]

    user32.SetWindowsHookExW.argtypes = [ctypes.c_int, callback_type,
                                       wintypes.HINSTANCE, wintypes.DWORD]
    user32.SetWindowsHookExW.restype = wintypes.HANDLE
    user32.CallNextHookEx.argtypes = [wintypes.HANDLE, ctypes.c_int,
                                     wintypes.WPARAM, wintypes.LPARAM]
    user32.CallNextHookEx.restype = ctypes.c_ssize_t
    user32.UnhookWindowsHookEx.argtypes = [wintypes.HANDLE]
    user32.GetAsyncKeyState.argtypes = [ctypes.c_int]
    user32.GetAsyncKeyState.restype = ctypes.c_short
    user32.GetForegroundWindow.restype = wintypes.HWND
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user32.SystemParametersInfoW.argtypes = [wintypes.UINT, wintypes.UINT,
                                           wintypes.LPVOID, wintypes.UINT]
    user32.PeekMessageW.argtypes = [ctypes.POINTER(wintypes.MSG), wintypes.HWND,
                                   wintypes.UINT, wintypes.UINT, wintypes.UINT]
    kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
    kernel32.GetModuleHandleW.restype = wintypes.HMODULE
    started = time.monotonic()
    events = []

    def elapsed():
        return round(time.monotonic() - started, 4)

    def snapshot():
        sticky = StickyKeys(ctypes.sizeof(StickyKeys), 0)
        sticky_ok = user32.SystemParametersInfoW(0x003A, sticky.cbSize, ctypes.byref(sticky), 0)
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(user32.GetForegroundWindow(), ctypes.byref(pid))
        return {
            'control': bool(user32.GetAsyncKeyState(0x11) & 0x8000),
            'left': bool(user32.GetAsyncKeyState(0xA2) & 0x8000),
            'right': bool(user32.GetAsyncKeyState(0xA3) & 0x8000),
            'sticky_flags': int(sticky.dwFlags) if sticky_ok else None,
            'foreground_pid': pid.value,
        }

    @callback_type
    def observe(code, message, address):
        if code >= 0:
            event = ctypes.cast(address, ctypes.POINTER(KeyEvent)).contents
            if event.vkCode in (0x11, 0xA2, 0xA3):
                events.append({'at': elapsed(), 'kind': 'control_event',
                               'key': event.vkCode, 'scan_code': event.scanCode,
                               'up': bool(event.flags & 0x80),
                               'injected': bool(event.flags & 0x10),
                               'flags': event.flags, 'windows_time': event.time})
        return user32.CallNextHookEx(None, code, message, address)

    evidence = {'exe': str(exe), 'sha256': hashlib.sha256(exe.read_bytes()).hexdigest(),
                'events': events, 'baseline': snapshot(),
                'note': 'Session state and Ctrl events only; event origin PID is unknown.'}
    hook = user32.SetWindowsHookExW(13, observe, kernel32.GetModuleHandleW(None), 0)
    if not hook:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        # Observe a baseline before starting Sakura so pre-existing stuck Ctrl
        # is distinguishable from transitions during process startup.
        launched = False
        last = None
        while elapsed() < args.seconds:
            msg = wintypes.MSG()
            while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
                pass  # Pumps low-level hook delivery; no input is intercepted.
            state = snapshot()
            if state != last:
                events.append({'at': elapsed(), 'kind': 'session_state', **state})
                last = state
            if not launched and elapsed() >= 2:
                process = subprocess.Popen([str(exe)], cwd=str(exe.parent))
                evidence['launched_pid'] = process.pid
                events.append({'at': elapsed(), 'kind': 'launch'})
                launched = True
            time.sleep(0.01)
    finally:
        user32.UnhookWindowsHookEx(hook)
        evidence['final'] = snapshot()
        args.output.write_text(json.dumps(evidence, ensure_ascii=False, indent=2), encoding='utf-8')
        print(f'Control evidence saved to {args.output}. Sakura was left running.')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

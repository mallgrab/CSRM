"""Window-addressed Control test input. Run a test on a non-interactive desktop:

    python window_input.py path/to/test.py [args ...]
"""
import ctypes as ct
from ctypes import wintypes as wt
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile


user = ct.WinDLL("user32", use_last_error=True)
kernel = ct.WinDLL("kernel32", use_last_error=True)
window_callback = ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
user.GetWindowThreadProcessId.argtypes = [wt.HWND, ct.POINTER(wt.DWORD)]
user.EnumWindows.argtypes = [window_callback, wt.LPARAM]
user.IsWindowVisible.argtypes = [wt.HWND]
user.GetClientRect.argtypes = [wt.HWND, ct.POINTER(wt.RECT)]
user.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]


class GameWindow:
    def __init__(self, pid, *, include_hidden=False):
        windows = []

        @window_callback
        def find(hwnd, _):
            owner, rect = wt.DWORD(), wt.RECT()
            user.GetWindowThreadProcessId(hwnd, ct.byref(owner))
            if (owner.value == pid and (include_hidden or user.IsWindowVisible(hwnd))
                    and user.GetClientRect(hwnd, ct.byref(rect))):
                windows.append((rect.right * rect.bottom, hwnd))
            return True

        if not user.EnumWindows(find, 0) or not windows:
            raise RuntimeError(f"No {'matching' if include_hidden else 'visible'} window for game PID {pid} on this desktop")
        self.pid = pid
        self.hwnd = max(windows)[1]

    def post(self, message, value, detail):
        owner = wt.DWORD()
        user.GetWindowThreadProcessId(self.hwnd, ct.byref(owner))
        if owner.value != self.pid:
            raise RuntimeError(f"Game window for PID {self.pid} no longer exists")
        if not user.PostMessageW(self.hwnd, message, value, detail):
            raise ct.WinError(ct.get_last_error())

    def key(self, scan, down):
        vk = user.MapVirtualKeyW(scan, 1)
        if not vk:
            raise ValueError(f"Unmapped scan code {scan:#x}")
        self.post(0x100 if down else 0x101, vk, 1 | (scan << 16) | (0 if down else 3 << 30))

    def button(self, right, down):
        message = (0x204 if right else 0x201) + (0 if down else 1)
        self.post(message, (2 if right else 1) if down else 0, 0)


class StartupInfo(ct.Structure):
    _fields_ = [("cb", wt.DWORD), ("reserved", wt.LPWSTR), ("desktop", wt.LPWSTR),
                ("title", wt.LPWSTR), ("dimensions", wt.DWORD * 7), ("flags", wt.DWORD),
                ("show", wt.WORD), ("reservedSize", wt.WORD), ("reservedPtr", wt.LPVOID),
                ("stdin", wt.HANDLE), ("stdout", wt.HANDLE), ("stderr", wt.HANDLE)]


class ProcessInfo(ct.Structure):
    _fields_ = [("process", wt.HANDLE), ("thread", wt.HANDLE), ("pid", wt.DWORD), ("tid", wt.DWORD)]


def private_desktop(script, args):
    import msvcrt
    name = f"CSRM-Test-{os.getpid()}"
    user.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, wt.LPVOID, wt.DWORD, wt.DWORD, wt.LPVOID]
    user.CreateDesktopW.restype = wt.HANDLE
    user.CloseDesktop.argtypes = [wt.HANDLE]
    kernel.CloseHandle.argtypes = [wt.HANDLE]
    kernel.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
    kernel.GetExitCodeProcess.argtypes = [wt.HANDLE, ct.POINTER(wt.DWORD)]
    kernel.CreateProcessW.argtypes = [wt.LPCWSTR, wt.LPWSTR, wt.LPVOID, wt.LPVOID, wt.BOOL,
                                      wt.DWORD, wt.LPVOID, wt.LPCWSTR, ct.POINTER(StartupInfo), ct.POINTER(ProcessInfo)]
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1ff, None)
    if not desktop:
        raise ct.WinError(ct.get_last_error())
    try:
        with tempfile.TemporaryFile() as output, open(os.devnull, "rb") as empty:
            si, pi = StartupInfo(), ProcessInfo()
            si.cb, si.desktop, si.flags = ct.sizeof(si), name, 0x101
            si.stdin = msvcrt.get_osfhandle(empty.fileno())
            si.stdout = si.stderr = msvcrt.get_osfhandle(output.fileno())
            for h in (si.stdin, si.stdout):
                os.set_handle_inheritable(h, True)
            child = [sys.executable, "-u", str(Path(__file__).resolve()), "--run", str(Path(script).resolve()), *args]
            cmd = ct.create_unicode_buffer(subprocess.list2cmdline(child))
            if not kernel.CreateProcessW(sys.executable, cmd, None, None, True, 0x08000000, None, None, ct.byref(si), ct.byref(pi)):
                raise ct.WinError(ct.get_last_error())
            kernel.CloseHandle(pi.thread)
            try:
                kernel.WaitForSingleObject(pi.process, 0xffffffff)
                code = wt.DWORD()
                if not kernel.GetExitCodeProcess(pi.process, ct.byref(code)):
                    raise ct.WinError(ct.get_last_error())
            finally:
                kernel.CloseHandle(pi.process)
            output.seek(0)
            sys.stdout.buffer.write(output.read())
            return code.value
    finally:
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--run"]:
        sys.argv = sys.argv[2:]
        sys.path.insert(0, str(Path(sys.argv[0]).parent))
        runpy.run_path(sys.argv[0], run_name="__main__")
        sys.exit(0)
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    sys.exit(private_desktop(sys.argv[1], sys.argv[2:]))

"""Launch only the single-player lab on its own unshown desktop. Never switch desktops."""
import ctypes as ct
from ctypes import wintypes as w
from pathlib import Path
import subprocess
import sys
import uuid
import re
import os
import json
import time

ROOT = Path(__file__).resolve().parents[2]
LAB = ROOT/'build/sandbox'
INI = LAB/'scripts/III.VC.SA.WindowedMode.ini'


class Startup(ct.Structure):
    _fields_ = [('size', w.DWORD), ('reserved', w.LPWSTR), ('desktop', w.LPWSTR),
                ('title', w.LPWSTR), ('geometry', w.DWORD*7), ('flags', w.DWORD),
                ('show', w.WORD), ('bytes', w.WORD), ('extra', w.LPVOID), ('io', w.HANDLE*3)]


class Process(ct.Structure):
    _fields_ = [('process', w.HANDLE), ('thread', w.HANDLE), ('pid', w.DWORD), ('tid', w.DWORD)]


def watch(handle, pid, saved, scene):
    # A handle inherited from CreateProcess identifies this exact launch, even after PID reuse.
    kernel = ct.WinDLL('kernel32', use_last_error=True)
    kernel.WaitForSingleObject.argtypes = (w.HANDLE, w.DWORD)
    kernel.WaitForSingleObject.restype = w.DWORD
    kernel.GetProcessId.argtypes = (w.HANDLE,)
    kernel.TerminateProcess.argtypes = (w.HANDLE, w.UINT)
    kernel.CloseHandle.argtypes = (w.HANDLE,)
    if kernel.GetProcessId(handle) != pid:
        raise RuntimeError('Unexpected background test handle')
    log = ROOT/'build/runtime.log'
    previous = None
    last_change = time.monotonic()
    expired = False
    while True:
        state = kernel.WaitForSingleObject(handle, 2000 if scene else 0xffffffff)
        if state == 0:
            break
        if state != 258:
            raise ct.WinError(ct.get_last_error())
        if scene:
            stamp = log.stat().st_mtime_ns if log.exists() else 0
            if stamp != previous:
                previous, last_change = stamp, time.monotonic()
            # Isolated previews have no live SCM assertion to inspect. Never time out story sessions.
            if time.monotonic()-last_change > 180 and not expired:
                expired = True
                kernel.TerminateProcess(handle, 124)
    kernel.CloseHandle(handle)
    if INI.resolve().is_relative_to(LAB) and not INI.is_symlink():
        INI.write_bytes(bytes.fromhex(saved))
    if scene and log.exists() and previous is not None:
        from tools.Validation.story import summary
        report = summary(log.read_text(encoding='utf-8', errors='replace'))
        report['watchdog_timeout'] = expired
        (ROOT/'build'/f'preview-{pid}.json').write_text(json.dumps(report, indent=2))


def launch(args):
    game = (Path(__file__).resolve().parents[2]/'build/sandbox/SALF-STORIES.exe').resolve(strict=True)
    if game != Path(r'D:\dev\salf_ext\build\sandbox\SALF-STORIES.exe') or '-stories-background-test' not in args:
        raise RuntimeError('Unsupported background launch')
    kernel = ct.WinDLL('kernel32', use_last_error=True)
    user = ct.WinDLL('user32', use_last_error=True)
    user.CreateDesktopW.argtypes = (w.LPCWSTR, w.LPCWSTR, w.LPVOID, w.DWORD, w.DWORD, w.LPVOID)
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = (w.HANDLE,)
    user.WaitForInputIdle.argtypes = (w.HANDLE, w.DWORD)
    kernel.CloseHandle.argtypes = (w.HANDLE,)
    kernel.CreateProcessW.argtypes = (w.LPCWSTR, w.LPWSTR, w.LPVOID, w.LPVOID, w.BOOL, w.DWORD,
                                     w.LPVOID, w.LPCWSTR, ct.POINTER(Startup), ct.POINTER(Process))
    # WindowedMode writes the client size back as the next outer size.
    # Keep repeats deterministic without changing the real game's settings.
    ini = INI
    if ini.is_symlink() or not ini.resolve().is_relative_to(game.parent):
        raise RuntimeError('Invalid sandbox window configuration')
    config = ini.read_bytes()
    target = config
    # This lab's window frame takes 10 by 32 pixels. Check the actual
    # back buffer in the probe log instead of assuming the desktop DPI.
    width, height = (1290, 752) if '-stories-wide-test' in args else (1024, 768)
    for key, value in ((b'maximized', 0), (b'positionX', -1), (b'positionY', -1),
                       (b'resolutionX', width), (b'resolutionY', height)):
        target = re.sub(b'(?m)^'+key+b'=-?[0-9]+', key+b'='+str(value).encode(), target)
    info = Startup()
    info.size = ct.sizeof(info)
    info.desktop = 'SALF-STORIES-' + uuid.uuid4().hex
    desk = user.CreateDesktopW(info.desktop, None, None, 0, 0x01ff, None)
    if not desk:
        raise ct.WinError(ct.get_last_error())
    watching = False
    try:
        ini.write_bytes(target)
        cmd = ct.create_unicode_buffer(subprocess.list2cmdline([str(game), *args]))
        child = Process()
        if not kernel.CreateProcessW(str(game), cmd, None, None, False, 0x4000, None,
                                     str(game.parent), ct.byref(info), ct.byref(child)):
            raise ct.WinError(ct.get_last_error())
        kernel.CloseHandle(child.thread)
        try:
            os.set_handle_inheritable(child.process, True)
            info = subprocess.STARTUPINFO()
            info.lpAttributeList = {'handle_list': [child.process]}
            preview = any(arg.startswith('-stories-scene=') for arg in args)
            subprocess.Popen([sys.executable, '-B', '-m', 'tools.Validation.background', '--watch',
                              str(child.process), str(child.pid), config.hex(), str(int(preview))],
                             cwd=ROOT, startupinfo=info, creationflags=subprocess.CREATE_NO_WINDOW,
                             stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            watching = True
            user.WaitForInputIdle(child.process, 5000)
            print(child.pid)
        finally:
            kernel.CloseHandle(child.process)
    finally:
        user.CloseDesktop(desk)
        if not watching:
            ini.write_bytes(config)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--watch']:
        watch(int(sys.argv[2]), int(sys.argv[3]), sys.argv[4], bool(int(sys.argv[5])))
    else:
        launch(sys.argv[1:])

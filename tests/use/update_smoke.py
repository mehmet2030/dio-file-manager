"""Consent, verified downloads, restart admission and rollback on a private desktop.

DFM_EXE is build A; DFM_UPDATE_TARGET is the production v0.1.14 build B.
All app copies, profile/registry redirects, downloads and pictures stay in DFM_USE_WORK.
The loopback fixture binds port zero; production URL policy is also checked in dfm-update.
"""
import ctypes as C
from ctypes import wintypes as W
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time
import uuid
import winreg

import input_smoke as base

WORK = base.WORK
SOURCE = base.EXE
TARGET = Path(os.environ['DFM_UPDATE_TARGET'])
SHOTS = Path(os.environ.get('DFM_UPDATE_SHOTS', WORK / 'shots'))
PAYLOAD = TARGET.read_bytes()
FEED = {'tag': 'v0.1.14', 'bad': False, 'slow': False, 'hits': 0, 'stall': False, 'stalled': threading.Event(), 'release': threading.Event()}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        FEED['hits'] += 1
        if self.path == '/releases/latest':
            data = json.dumps({'tag_name': FEED['tag'], 'draft': False, 'prerelease': False,
                               'html_url': 'https://github.com/omid3098/dio-file-manager/releases/tag/' + FEED['tag'],
                               'assets': [{'name': 'dio-file-manager.exe', 'size': len(PAYLOAD),
                                           'browser_download_url': self.server.origin + '/asset',
                                           'digest': 'sha256:' + ('0' * 64 if FEED['bad'] else hashlib.sha256(PAYLOAD).hexdigest())}]}).encode()
        else:
            data = PAYLOAD
        self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        try:
            for n in range(0, len(data), 8192):
                self.wfile.write(data[n:n + 8192])
                self.wfile.flush()
                if FEED['stall'] and self.path == '/asset':
                    FEED['stalled'].set()
                    FEED['release'].wait(20)
                    return
                if FEED['slow'] and self.path == '/asset':
                    time.sleep(.025)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass


def assert_fit(a):
    s = a.snap()
    for key in ('primary', 'later', 'skip', 'notes'):
        x, y, w, h = s['update'][key]
        if w:
            assert x >= 0 and y >= 24 and x + w <= s['vw'] and y + h <= s['vh'] - 24, (key, s['update'])


def button(a, key):
    r = a.snap()['update'][key]
    assert r[2] > 0 and r[3] > 0, (key, a.snap()['update'])
    assert r[0] >= 0 and r[1] >= 0 and r[0] + r[2] <= a.snap()['vw'] + 1 and r[1] + r[3] <= a.snap()['vh'] + 1, (key, r)
    a.click(r[0] + r[2] / 2, r[1] + r[3] / 2)


def until(a, state, seconds=10):
    a.until(f'update state {state}', lambda: a.snap()['update']['state'] == state, seconds)


def open_surface(a):
    s = a.snap()
    if s['narrow']:
        r = s['menu_button']
        a.click(r[0] + r[2] / 2, r[1] + r[3] / 2)
        a.key(0x26)
        a.key(13)
    else:
        r = s['update']['footer']
        a.click(r[0] + 30, r[1] + r[3] / 2)
    a.until('update surface did not open', lambda: a.snap()['update']['open'])
    time.sleep(.3)


def shot(a, name):
    time.sleep(.35)  # Capture after CUI's dialog and toast fade-in finishes.
    s = a.snap()
    if s['narrow'] and 'offer-' in name:
        from PIL import Image
        x, y, w, h = s['menu_button']
        scale = s['chrome']['scale']
        rect = tuple(round(v * scale) for v in (x + w - 9, y + 3, x + w - 3, y + 9))
        accent = (138, 180, 255) if a.theme == 'dark' else (91, 99, 230)
        with Image.open(str(a.base) + '.png') as im:
            pixels = im.convert('RGB').crop(rect).getdata()
            assert sum(all(abs(c - e) <= 2 for c, e in zip(p, accent)) for p in pixels) >= 8, ('pending update dot missing', rect)
    shutil.copyfile(str(a.base) + '.png', SHOTS / (name + '.png'))


def new_app(name, *, theme='light', size='1280x800', crash=False):
    case = WORK / name
    case.mkdir(parents=True, exist_ok=True)
    (case / 'appdata').mkdir(exist_ok=True)
    folder = case / 'files'
    folder.mkdir(exist_ok=True)
    (folder / 'note.txt').write_text('update fixture', encoding='utf-8')
    appdir = case / 'app'
    appdir.mkdir(exist_ok=True)
    exe = appdir / 'dio-file-manager.exe'
    shutil.copyfile(SOURCE, exe)
    base.WORK, base.EXE = case, exe
    os.environ.update(DFM_TEST_REGROOT=r'Software\DioFmTest\update-' + uuid.uuid4().hex,
                      DFM_TEST_LOCAL=str(case / 'launcher'), DFM_TEST_FRESH_ONLY=str(folder),
                      DFM_TEST_GROWTH_ROOTS='', DFM_TEST_NO_AGENTS='1')
    os.environ.pop('DFM_TEST_CRASH', None)
    if crash == 'seh':
        os.environ['DFM_TEST_CRASH'] = 'startup'
        os.environ.pop('DFM_TEST_UPDATE_CRASH', None)
    elif crash:
        os.environ['DFM_TEST_UPDATE_CRASH'] = '1'
    else:
        os.environ.pop('DFM_TEST_UPDATE_CRASH', None)
    return base.App(name, folder, theme=theme, extra=('--size', size))


def cpu(a, label):
    # No snapshot requests while measuring: they deliberately draw and capture a window.
    time.sleep(3)
    result = subprocess.run([sys.executable, r'C:\Users\Omid\.agents\tools\cpu_budget.py',
                             '--pid', str(a.proc.pid), '--max', '0.1'], capture_output=True,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    (WORK / ('cpu-' + label + '.log')).write_bytes(result.stdout + result.stderr)
    METRICS.setdefault('cpu_budgets', {})[label] = result.returncode == 0
    print(result.stdout.decode(errors='replace'), flush=True)


def default_command(a, value):
    result = subprocess.run([str(base.EXE), '--test-state', str(a.base), '--default-fm', value],
                            capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW,
                            env=dict(os.environ, APPDATA=str(base.WORK / 'appdata')), timeout=20)
    assert result.returncode == 0, (value, result.stderr)


def active_copy_guard():
    os.environ['DFM_TEST_COPY_DELAY_MS'] = '100'
    a = new_app('active-copy')
    try:
        large = Path(a.folder) / 'large.bin'
        with large.open('wb') as file:
            for _ in range(128):
                file.write(b'x' * (1024 * 1024))
        dest = base.WORK / 'destination'
        dest.mkdir()
        a.key(0x74)
        a.until('copy source not listed', lambda: a.snap()['count'] == 2)
        until(a, 2)
        open_surface(a)
        button(a, 'primary')
        until(a, 4)
        a.key(27)
        with base.preserved_clipboard(a.hwnd):
            a.key(ord('A'), (17,))
            a.key(ord('C'), (17,))
            a.path(dest)
            a.key(ord('V'), (17,))
        a.until('copy did not start', lambda: a.snap()['job']['active'])
        open_surface(a)
        button(a, 'primary')
        assert a.snap()['update']['state'] == 4 and a.proc.poll() is None
        assert base.EXE.read_bytes() == SOURCE.read_bytes(), 'active copy allowed executable swap'
    finally:
        a.close()
        os.environ.pop('DFM_TEST_COPY_DELAY_MS', None)


def readonly_guard():
    import csv
    a = new_app('read-only')
    user = subprocess.run(['whoami', '/user', '/fo', 'csv', '/nh'], capture_output=True,
                          text=True, check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    sid = next(csv.reader([user.stdout.strip()]))[1]
    appdir = base.EXE.parent
    denied = False
    try:
        until(a, 2)
        open_surface(a)
        subprocess.run(['icacls', str(appdir), '/deny', '*' + sid + ':(WD)'], check=True,
                       capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
        denied = True
        button(a, 'primary')
        until(a, 6)
        assert 'read-only' in a.snap()['update']['error']
    finally:
        if denied:
            subprocess.run(['icacls', str(appdir), '/remove:d', '*' + sid], check=True,
                           capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
        a.close()


def swap_window_guard():
    import psutil
    a = new_app('swap-window')
    held = base.EXE.with_suffix('.held')
    gate = None
    renamed = False
    try:
        default_command(a, 'on')
        h = 14695981039346656037
        for c in str(base.EXE).replace('/', '\\').lower():
            h = ((h ^ ord(c)) * 1099511628211) & ((1 << 64) - 1)
        base.K.CreateMutexW.argtypes = [C.c_void_p, W.BOOL, W.LPCWSTR]
        base.K.CreateMutexW.restype = W.HANDLE
        base.K.ReleaseMutex.argtypes = [W.HANDLE]
        base.K.CloseHandle.argtypes = [W.HANDLE]
        gate = base.K.CreateMutexW(None, True, f'Local\\DioFmUpdate_{h:016x}')
        assert gate
        base.EXE.rename(held)
        renamed = True
        launcher = Path(os.environ['DFM_TEST_LOCAL']) / 'dio-file-manager-launcher.exe'
        requested = base.WORK / 'requested folder'
        requested.mkdir()
        launch_state = base.WORK / 'launcher-open'
        child = subprocess.Popen([str(launcher), '--test-state', str(launch_state), '--path', str(requested)], creationflags=subprocess.CREATE_NO_WINDOW)
        base.U.FindWindowW.argtypes = [W.LPCWSTR, W.LPCWSTR]
        base.U.FindWindowW.restype = W.HWND
        title = 'DioFmResident' + ''.join(c if c.isalnum() else '_' for c in os.environ['DFM_TEST_REGROOT'] + r'\State')
        resident = None
        deadline = time.monotonic() + 8
        while not resident and time.monotonic() < deadline:
            resident = base.U.FindWindowW('DioFileManagerResident', title)
            time.sleep(.02)
        assert resident, title
        base.U.PostMessageW(resident, 0x0312, 1, 0)
        time.sleep(3.5)
        assert child.poll() is None, 'launcher did not wait on swap mutex'
        held.rename(base.EXE)
        renamed = False
        base.K.ReleaseMutex(gate)
        base.K.CloseHandle(gate)
        gate = None
        assert child.wait(timeout=5) == 0
        def opened_windows():
            windows = []
            def find(hwnd, _):
                pid = W.DWORD()
                base.U.GetWindowThreadProcessId(hwnd, C.byref(pid))
                title = C.create_unicode_buffer(256)
                base.U.GetWindowTextW(hwnd, title, 256)
                if pid.value != a.proc.pid and title.value == 'Dio File Manager':
                    try:
                        if Path(psutil.Process(pid.value).exe()).resolve() == base.EXE.resolve():
                            windows.append(hwnd)
                    except (OSError, psutil.Error):
                        pass
                return True
            base.U.EnumWindows(base.ENUM(find), 0)
            return windows
        a.until('launcher or hotkey request lost during swap', lambda: len(opened_windows()) == 2)
        Path(str(launch_state) + '.request').touch()
        for hwnd in opened_windows():
            base.U.InvalidateRect(hwnd, None, False)
        state = Path(str(launch_state) + '.json')
        a.until('launcher did not open requested folder', lambda: state.exists() and Path(json.loads(state.read_text(encoding='utf-8'))['path']) == requested)
        default_command(a, 'status')
        log = Path(str(a.base) + '.resident').read_text(encoding='utf-8-sig')
        assert 'hotkey-open' in log, log
        assert 'hotkey-gone' not in log and 'bridge-open' not in log
    finally:
        close_extra_windows(a)
        if renamed:
            held.rename(base.EXE)
        if gate:
            base.K.ReleaseMutex(gate)
            base.K.CloseHandle(gate)
        default_command(a, 'off')
        a.close()


def modal_mouse_guard():
    a = new_app('modal-mouse')
    try:
        folder = Path(a.folder) / 'subfolder'
        folder.mkdir()
        a.path(folder)
        until(a, 2)
        open_surface(a)
        a.msg(0x20C, 1 << 16, a.point(100, 100))  # WM_XBUTTONUP, XBUTTON1
        assert a.snap()['update']['open']
        a.key(27)
        s = a.snap()
        assert not s['update']['open']
        assert Path(s['path']) == folder, 'mouse Back queued behind the update dialog'
    finally:
        a.close()


def successor(a):
    import psutil
    deadline = time.monotonic() + 15
    old = a.proc.pid
    found = None
    while time.monotonic() < deadline:
        for p in psutil.process_iter(['pid', 'exe']):
            try:
                if p.pid != old and p.info['exe'] and Path(p.info['exe']).resolve() == base.EXE.resolve():
                    found = p
                    break
            except (OSError, psutil.Error):
                continue
        if found and a.proc.poll() is not None:
            break
        time.sleep(.05)
    assert found and a.proc.poll() == 0, 'old supervisor did not commit and close'
    def find(h, _):
        pid = W.DWORD()
        base.U.GetWindowThreadProcessId(h, C.byref(pid))
        title = C.create_unicode_buffer(256)
        base.U.GetWindowTextW(h, title, 256)
        if pid.value == found.pid and title.value == 'Dio File Manager':
            a.hwnd = h
        return True
    a.hwnd = None
    base.U.EnumWindows(base.ENUM(find), 0)
    assert a.hwnd
    # App.close uses only these Popen methods. Open a psutil process through its compatible wait/poll adapter.
    class Process:
        pid = found.pid
        def poll(self):
            return None if found.is_running() else 0
        def wait(self, timeout=None):
            return found.wait(timeout)
        def kill(self):
            found.kill()
    a.adopt_process(a.hwnd, Process())
    a.until('successor has no snapshot', lambda: a.snap()['update']['version'] == 'v0.1.14')
    if getattr(a, 'expected_loc', 0) == 4:
        assert a.snap()['loc'] == 4, 'update did not reopen Other Locations'
    else:
        assert Path(a.snap()['path']) == Path(a.folder), 'update did not reopen the folder'


def menu(a):
    r = a.snap()['menu_button']
    a.click(r[0] + r[2] / 2, r[1] + r[3] / 2)
    time.sleep(.2)


def close_extra_windows(a):
    import psutil
    pids = set()
    for p in psutil.process_iter(['pid', 'exe']):
        try:
            if p.pid != a.proc.pid and p.info['exe'] and Path(p.info['exe']).resolve() == base.EXE.resolve():
                pids.add(p.pid)
        except (OSError, psutil.Error):
            pass
    def close(h, _):
        pid = W.DWORD()
        base.U.GetWindowThreadProcessId(h, C.byref(pid))
        if pid.value in pids:
            base.U.PostMessageW(h, 0x10, 0, 0)
        return True
    base.U.EnumWindows(base.ENUM(close), 0)
    time.sleep(.3)


def stalled_transfer():
    a = new_app('stalled')
    try:
        until(a, 2)
        open_surface(a)
        for attempt in range(2):
            FEED['stalled'].clear()
            FEED['release'].clear()
            FEED['stall'] = True
            button(a, 'primary')
            until(a, 3)
            assert FEED['stalled'].wait(5)
            if attempt == 0:
                # Measure the request abort, excluding snapshots and the input driver's settle sleeps.
                r = a.snap()['update']['primary']
                p = a.point(r[0] + r[2] / 2, r[1] + r[3] / 2)
                staged = Path(str(base.EXE) + '.download.' + str(a.proc.pid))
                assert staged.exists(), 'No active staged download to cancel'
                a.msg(0x200, 0, p)
                a.msg(0x201, 1, p)
                start = time.monotonic()
                a.msg(0x202, 0, p)
                while staged.exists() and time.monotonic() - start < 1:
                    time.sleep(.005)
                elapsed = (time.monotonic() - start) * 1000
                METRICS['cancel_ms'] = elapsed
                assert not staged.exists() and elapsed < 200, elapsed
                until(a, 2, 1)
                FEED['stall'] = False
                FEED['release'].set()
                a.key(27)
                # Skip changes the menu action to Check, which must work after cancellation.
                open_surface(a)
                button(a, 'skip')
                hits = FEED['hits']
                open_surface(a)
                a.until('cancel then Check did not run', lambda: FEED['hits'] > hits and a.snap()['update']['state'] == 2)
                FEED['bad'] = True
                # Fresh metadata with a bad digest, then Retry must recover.
                button(a, 'skip')
                open_surface(a)
                until(a, 2)
                button(a, 'primary')
                until(a, 6)
                FEED['bad'] = False
                button(a, 'primary')
                until(a, 4)
                a.key(27)
                a.close()
                a = new_app('stalled-shutdown')
                until(a, 2)
                open_surface(a)
            else:
                start = time.monotonic()
                a.msg(0x10)
                a.proc.wait(timeout=1)
                elapsed = (time.monotonic() - start) * 1000
                METRICS['shutdown_ms'] = elapsed
                assert elapsed < 200, elapsed
    finally:
        FEED['stall'] = FEED['bad'] = False
        FEED['release'].set()
        a.close()


def restart_places():
    for name in ('other', 'root', 'spaces'):
        a = new_app('restart-' + name)
        try:
            if name == 'other':
                row = next(r for r in a.snap()['sbrows'] if r['key'] == 'other')['r']
                a.click(row[0] + row[2] / 2, row[1] + row[3] / 2)
                a.expected_loc = 4
            else:
                folder = Path(base.EXE.anchor) if name == 'root' else base.WORK / 'folder with spaces'
                folder.mkdir(exist_ok=True)
                a.path(folder)
                a.folder = folder
            until(a, 2)
            open_surface(a)
            button(a, 'primary')
            until(a, 4)
            button(a, 'primary')
            successor(a)
            assert base.EXE.read_bytes() == PAYLOAD
        finally:
            a.close()


def visual_only():
    prefix = 'preview-' if '--preview' in sys.argv else ''
    for theme in ('light', 'dark'):
        for size in ('1280x800', '360x280'):
            a = new_app(prefix + 'visual-' + theme + '-' + size, theme=theme, size=size)
            try:
                until(a, 2)
                shot(a, prefix + 'offer-' + theme + '-' + size)
                if size == '360x280':
                    menu(a)
                    a.key(0x26)
                    shot(a, prefix + 'menu-' + theme + '-' + size)
                    a.key(27)
                    a.click(22, 23)
                    a.until('sidebar sheet did not open', lambda: a.snap()['overlay'])
                    time.sleep(.3)
                    shot(a, prefix + 'sidebar-' + theme + '-' + size)
                    a.key(27)
                open_surface(a)
                assert_fit(a)
                shot(a, prefix + 'dialog-' + theme + '-' + size)
                FEED['slow'] = True
                button(a, 'primary')
                until(a, 3)
                assert_fit(a)
                shot(a, prefix + 'downloading-' + theme + '-' + size)
                FEED['slow'] = False
                until(a, 4)
                assert_fit(a)
                shot(a, prefix + 'ready-' + theme + '-' + size)
            finally:
                FEED['slow'] = False
                a.close()
    return 0


METRICS = {}


def inside():
    SHOTS.mkdir(parents=True, exist_ok=True)
    server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    server.origin = f'http://127.0.0.1:{server.server_port}'
    threading.Thread(target=server.serve_forever, daemon=True).start()
    os.environ['DFM_TEST_UPDATE_FEED'] = server.origin + '/releases/latest'
    results = []
    try:
        if '--visual-only' in sys.argv:
            return visual_only()
        FEED['tag'] = 'v0.1.13'
        a = new_app('current')
        try:
            time.sleep(2)
            assert a.snap()['update']['state'] == 0 and not a.snap()['update']['attention']
            assert a.snap()['popups'] == 0
            open_surface(a)
            hits = FEED['hits']
            button(a, 'primary')
            a.until('manual check did not run', lambda: FEED['hits'] > hits and a.snap()['update']['state'] == 0)
            a.key(27)
            if '--budgets' in sys.argv:
                cpu(a, 'current')
            results.append('up-to-date silence and manual check')
        finally:
            a.close()
        FEED['tag'] = 'v0.1.14'
        stalled_transfer()
        restart_places()
        active_copy_guard()
        readonly_guard()
        swap_window_guard()
        modal_mouse_guard()
        results.append('active copy restart refusal, read-only staging refusal, resident and launcher requests survive a 3.5s swap gate, modal mouse Back is dropped')
        for theme in ('light', 'dark'):
            a = new_app('offer-' + theme, theme=theme)
            try:
                until(a, 2)
                assert a.snap()['update']['attention']
                shot(a, 'offer-' + theme + '-1280x800')
                if theme == 'light' and '--budgets' in sys.argv:
                    cpu(a, 'available')
                a.cell(0)
                open_surface(a)
                a.key(46)
                a.key(13)
                assert (a.folder / 'note.txt').exists() and a.snap()['selected'] == 1
                assert not Path(str(a.base) + '.opened').exists(), 'Enter opened file behind modal'
                shot(a, 'dialog-' + theme + '-1280x800')
                FEED['slow'] = True
                button(a, 'primary')
                until(a, 3)
                shot(a, 'downloading-' + theme + '-1280x800')
                FEED['slow'] = False
                until(a, 4)
                shot(a, 'ready-' + theme + '-1280x800')
                a.key(27)
                if theme == 'light' and '--budgets' in sys.argv:
                    cpu(a, 'ready')
            finally:
                a.close()
            a = new_app('narrow-' + theme, theme=theme, size='360x280')
            try:
                until(a, 2)
                shot(a, 'offer-' + theme + '-360x280')
                menu(a)
                a.key(0x26)
                shot(a, 'menu-' + theme + '-360x280')
                a.key(27)
                # Sidebar Sheet also exposes the update pill at the minimum window size.
                a.click(22, 23)
                a.until('sidebar sheet did not open', lambda: a.snap()['overlay'])
                time.sleep(.3)
                shot(a, 'sidebar-' + theme + '-360x280')
                a.key(27)
                open_surface(a)
                assert_fit(a)
                shot(a, 'dialog-' + theme + '-360x280')
                FEED['slow'] = True
                button(a, 'primary')
                until(a, 3)
                assert_fit(a)
                shot(a, 'downloading-' + theme + '-360x280')
                button(a, 'primary')
                until(a, 2)
                FEED['slow'] = False
                button(a, 'skip')
                a.until('Skip did not clear the offer', lambda: not a.snap()['update']['attention'])
                hits = FEED['hits']
                open_surface(a)
                a.until('skip then manual Check did not fetch', lambda: FEED['hits'] > hits and a.snap()['update']['state'] == 2)
                assert not a.snap()['update']['attention']
                button(a, 'skip')
                a.close()
                # Restart the exact same copy/profile: skip and cadence survive a process restart.
                a = base.App('skip-restarted', a.folder, theme=theme, extra=('--size', '360x280'))
                time.sleep(1.5)
                assert not a.snap()['update']['attention']
                open_surface(a)
                until(a, 2)
                assert not a.snap()['update']['attention']
                button(a, 'primary')
                until(a, 4)
                shot(a, 'ready-' + theme + '-360x280')
                results.append(theme + ' offer, narrow menu, skip persistence, manual rediscovery, verified staging')
            finally:
                a.close()
        FEED['bad'], FEED['slow'] = True, True
        a = new_app('bad-digest')
        try:
            until(a, 2)
            open_surface(a)
            button(a, 'primary')
            until(a, 3)
            latency = [a.msg(0) * 1000 for _ in range(30)]
            assert max(latency) < 50, latency
            METRICS['slow_download_max_ms'] = max(latency)
            until(a, 6)
            assert 'verification' in a.snap()['update']['error']
            FEED['bad'] = False
            # Retry re-fetches metadata: a digest error must not strand the stale bad digest.
            button(a, 'primary')
            until(a, 4)
            results.append('bad digest recovery, retry and slow-download latency <50ms')
        finally:
            FEED['slow'] = False
            a.close()
        for crash in (False, True, 'seh'):
            a = new_app('rollback-seh' if crash == 'seh' else 'rollback' if crash else 'swap', crash=crash)
            try:
                before = base.EXE.read_bytes()
                default_command(a, 'on')
                until(a, 2)
                open_surface(a)
                button(a, 'primary')
                until(a, 4)
                if not crash:
                    other = base.App('second-window', a.folder)
                    try:
                        button(a, 'primary')
                        until(a, 4)
                        assert 'Close other' in a.snap()['update']['error']
                    finally:
                        other.close()
                launcher = Path(os.environ['DFM_TEST_LOCAL']) / 'dio-file-manager-launcher.exe'
                launcher_before = launcher.read_bytes()
                button(a, 'primary')
                if crash:
                    until(a, 6, 15)
                    assert 'rolled back' in a.snap()['update']['error']
                    assert base.EXE.read_bytes() == before
                    assert a.msg(0) < .05
                    default_command(a, 'status')
                    assert launcher.read_bytes() == launcher_before
                    if crash == 'seh':
                        report = base.WORK / 'appdata/dio-file-manager/last-crash.txt'
                        assert report.exists() and 'exception=0xC0000005' in report.read_text()
                    results.append('crashing successor rollback restores identical bytes and keeps the old window usable')
                else:
                    successor(a)
                    assert base.EXE.read_bytes() == PAYLOAD
                    launcher = Path(os.environ['DFM_TEST_LOCAL']) / 'dio-file-manager-launcher.exe'
                    a.until('committed successor did not refresh launcher', lambda: launcher.exists() and launcher.read_bytes() == PAYLOAD, 15)
                    results.append('second-window refusal then A to B commit, v0.1.14 and same-folder reopen')
            finally:
                default_command(a, 'off')
                a.close()
    finally:
        server.shutdown()
        server.server_close()
    (WORK / 'metrics.json').write_text(json.dumps(METRICS, indent=2), encoding='utf-8')
    (WORK / 'results.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    for r in results:
        print('PASS:', r, flush=True)
    return int(not all(METRICS.get('cpu_budgets', {}).values()))


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    (WORK / 'tmp').mkdir(exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if '--inside' in sys.argv:
        return inside()
    result = subprocess.run([sys.executable, r'C:\Users\Omid\.agents\tools\gaming.py', 'check'], creationflags=subprocess.CREATE_NO_WINDOW)
    if result.returncode:
        return result.returncode
    sys.path.insert(0, r'C:\Users\Omid\.agents\skills\correct')
    from hidden import popen
    with (WORK / 'out.log').open('wb') as out, (WORK / 'err.log').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside', *sys.argv[1:]], base.ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=900)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

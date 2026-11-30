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
FEED = {'tag': 'v0.1.14', 'bad': False, 'slow': False, 'hits': 0}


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
                if FEED['slow'] and self.path == '/asset':
                    time.sleep(.025)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass


def button(a, key):
    r = a.snap()['update'][key]
    assert r[2] > 0 and r[3] > 0, (key, a.snap()['update'])
    assert r[0] >= 0 and r[1] >= 0 and r[0] + r[2] <= a.snap()['vw'] + 1 and r[1] + r[3] <= a.snap()['vh'] + 1, (key, r)
    a.click(r[0] + r[2] / 2, r[1] + r[3] / 2)


def until(a, state, seconds=10):
    a.until(f'update state {state}; got {a.snap()["update"]}', lambda: a.snap()['update']['state'] == state, seconds)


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
    a.snap()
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
    if crash:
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
    assert result.returncode == 0, result.stdout.decode(errors='replace')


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
        child = subprocess.Popen([str(launcher), '--test-state', str(a.base)], creationflags=subprocess.CREATE_NO_WINDOW)
        base.U.FindWindowW.argtypes = [W.LPCWSTR, W.LPCWSTR]
        base.U.FindWindowW.restype = W.HWND
        resident = base.U.FindWindowW('DioFileManagerResident', None)
        assert resident
        base.U.PostMessageW(resident, 0x0312, 1, 0)
        child.wait(timeout=5)
        time.sleep(.5)
        held.rename(base.EXE)
        renamed = False
        base.K.ReleaseMutex(gate)
        base.K.CloseHandle(gate)
        gate = None
        default_command(a, 'status')
        log = Path(str(a.base) + '.resident').read_text(encoding='utf-8-sig')
        assert 'hotkey-gone' not in log and 'bridge-open' not in log
    finally:
        if renamed:
            held.rename(base.EXE)
        if gate:
            base.K.ReleaseMutex(gate)
            base.K.CloseHandle(gate)
        default_command(a, 'off')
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
    assert Path(a.snap()['path']) == Path(a.folder), 'update did not reopen the folder'


def inside():
    SHOTS.mkdir(parents=True, exist_ok=True)
    server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    server.origin = f'http://127.0.0.1:{server.server_port}'
    threading.Thread(target=server.serve_forever, daemon=True).start()
    os.environ['DFM_TEST_UPDATE_FEED'] = server.origin + '/releases/latest'
    results = []
    try:
        FEED['tag'] = 'v0.1.13'
        a = new_app('current')
        try:
            time.sleep(2)
            assert a.snap()['update']['state'] == 0 and not a.snap()['update']['attention']
            assert a.snap()['popups'] == 0
            open_surface(a)
            button(a, 'primary')
            until(a, 0)
            a.key(27)
            if '--budgets' in sys.argv:
                cpu(a, 'current')
            results.append('up-to-date silence and manual check')
        finally:
            a.close()
        FEED['tag'] = 'v0.1.14'
        active_copy_guard()
        readonly_guard()
        swap_window_guard()
        results.append('active copy restart refusal, read-only staging refusal, resident and launcher swap-window protection')
        for theme in ('light', 'dark'):
            a = new_app('offer-' + theme, theme=theme)
            try:
                until(a, 2)
                assert a.snap()['update']['attention']
                shot(a, 'offer-' + theme + '-1280x800')
                open_surface(a)
                shot(a, 'dialog-' + theme + '-1280x800')
                button(a, 'primary')
                until(a, 4)
                shot(a, 'ready-' + theme + '-1280x800')
                a.key(27)
                if theme == 'light' and '--budgets' in sys.argv:
                    cpu(a, 'available')
            finally:
                a.close()
            a = new_app('narrow-' + theme, theme=theme, size='360x280')
            try:
                until(a, 2)
                shot(a, 'offer-' + theme + '-360x280')
                open_surface(a)
                shot(a, 'dialog-' + theme + '-360x280')
                button(a, 'skip')
                a.until('Skip did not clear the offer', lambda: not a.snap()['update']['attention'])
                a.close()
                # Restart the exact same copy/profile: skip and cadence survive a process restart.
                a = base.App('skip-restarted', a.folder, theme=theme, extra=('--size', '360x280'))
                time.sleep(1.5)
                assert not a.snap()['update']['attention']
                open_surface(a)
                button(a, 'primary')
                until(a, 2)
                assert not a.snap()['update']['attention']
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
        for crash in (False, True):
            a = new_app('rollback' if crash else 'swap', crash=crash)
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
                button(a, 'primary')
                if crash:
                    until(a, 6, 15)
                    assert 'rolled back' in a.snap()['update']['error']
                    assert base.EXE.read_bytes() == before
                    assert a.msg(0) < .05
                    default_command(a, 'status')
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
    (WORK / 'results.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    for r in results:
        print('PASS:', r, flush=True)
    return 0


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

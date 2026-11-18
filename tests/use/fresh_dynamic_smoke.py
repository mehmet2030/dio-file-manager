"""Temporary busy-folder pauses in an isolated app on the hidden desktop; no input or captures."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(os.environ['DFM_USE_WORK'])
EXE = Path(os.environ['DFM_EXE'])
GAMING = r'C:\Users\Omid\.agents\tools\gaming.py'


def gaming():
    subprocess.run([sys.executable, GAMING, 'check'], check=True, creationflags=subprocess.CREATE_NO_WINDOW)


class App:
    def __init__(self, name, folder, open_view=True, real_drives=False):
        gaming()
        self.state = WORK / name
        env = dict(os.environ, APPDATA=str(WORK / name / 'appdata'), DFM_TEST_FRESH_ONLY=str(folder),
                   DFM_TEST_GROWTH_ROOTS='', DFM_TEST_NO_AGENTS='1',
                   DFM_TEST_FRESH_RETRY_MS=os.environ.get('DFM_TEST_FRESH_RETRY_MS', '3000'),
                   DFM_TEST_FRESH_PROBE_MS=os.environ.get('DFM_TEST_FRESH_PROBE_MS', '1000'))
        if real_drives:
            env.pop('DFM_TEST_FRESH_ONLY')
        self.proc = subprocess.Popen([str(EXE), '--path', str(WORK / 'view'), '--zoom', '0',
                                      '--test-state', str(self.state), *(['--loc', 'fresh'] if open_view else [])], cwd=ROOT,
                                     env=env, creationflags=subprocess.CREATE_NO_WINDOW)
        time.sleep(1)
        self.hwnd = None
        user = C.WinDLL('user32')
        callback = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
        def find(hwnd, _):
            pid = W.DWORD()
            user.GetWindowThreadProcessId(hwnd, C.byref(pid))
            if pid.value == self.proc.pid:
                self.hwnd = hwnd
            return True
        user.EnumWindows(callback(find), 0)
        assert self.hwnd, 'app window not created on private desktop'
        deadline = time.monotonic() + 90
        while not self.snap()['fresh_running']:
            assert time.monotonic() < deadline, 'watch planning did not finish'
            time.sleep(.2)

    def snap(self):
        request = Path(str(self.state) + '.request')
        request.touch()
        user = C.WinDLL('user32')
        user.InvalidateRect.argtypes = [W.HWND, C.c_void_p, W.BOOL]
        user.PostMessageW.argtypes = [W.HWND, W.UINT, W.WPARAM, W.LPARAM]
        user.InvalidateRect(self.hwnd, None, False)
        user.PostMessageW(self.hwnd, 0, 0, 0)
        deadline = time.monotonic() + 8
        while request.exists() and time.monotonic() < deadline:
            assert self.proc.poll() is None, self.proc.returncode
            time.sleep(.03)
        assert not request.exists(), 'state request timed out'
        return json.loads(Path(str(self.state) + '.json').read_text(encoding='utf-8'))

    def count(self):
        state = self.snap()
        assert not state['fresh_missed'], 'notification overflow'
        return sum(group[1] for group in state['fresh'])

    def close(self):
        self.proc.terminate()
        self.proc.wait(timeout=5)


def inside():
    (WORK / 'view').mkdir(parents=True)
    sandbox = WORK / 'sandbox'
    reports = sandbox / 'reports'
    reports.mkdir(parents=True)
    app = App('quiet', sandbox)
    try:
        for i in range(500):
            (reports / f'item-{i}.txt').write_bytes(b'x')
        time.sleep(2)
        before = app.count()
        assert 0 < before < 500, before
        (reports / 'while-paused.txt').write_bytes(b'skipped')
        time.sleep(5)
        assert app.count() == before, 'skipped files were imported on return'
        (reports / 'returned.txt').write_bytes(b'new')
        time.sleep(3)
        assert app.count() == before + 1, 'quiet ordinary folder was not watched again'
    finally:
        app.close()
    build = sandbox / 'build'
    build.mkdir()
    app = App('still-busy', sandbox)
    stop = threading.Event()
    def writer():
        i = 0
        while not stop.is_set():
            (build / f'output-{i}.obj').write_bytes(b'x')
            i += 1
            stop.wait(.003)
    thread = threading.Thread(target=writer)
    thread.start()
    try:
        time.sleep(10)  # two shortened retry/probe cycles
        before = app.count()
        assert 0 < before < 1000, 'busy ordinary folder did not pause'
        (reports / 'ordinary.txt').write_bytes(b'normal')
        time.sleep(2)
        assert app.count() == before + 1, 'ordinary watched file did not show'
        stop.set()
        thread.join()
        time.sleep(6)
        assert app.count() == before + 1, 'quiet return imported skipped output'
        (build / 'after-return.txt').write_bytes(b'new')
        time.sleep(3)
        assert app.count() == before + 2, 'quiet folder did not return'
    finally:
        stop.set()
        thread.join()
        app.close()
    quiet = sandbox / 'quiet-again'
    quiet.mkdir()
    build = sandbox / 'continuous-writer'
    build.mkdir()
    app = App('continuous-neighbour', sandbox)
    stop = threading.Event()
    thread = threading.Thread(target=writer)
    try:
        for i in range(500):
            (quiet / f'item-{i}.txt').write_bytes(b'x')
        time.sleep(2)
        quiet_count = app.count()
        thread.start()
        deadline = time.monotonic() + 6
        while app.count() <= quiet_count:
            assert time.monotonic() < deadline, 'busy neighbour never reported its initial files'
            time.sleep(.2)
        time.sleep(2)
        before = app.count()
        time.sleep(6)
        assert thread.is_alive(), 'neighbour stopped before the quiet return'
        actual = app.count()
        assert actual == before, f'retry changed baseline {before} to {actual}'
        (quiet / 'after-return.txt').write_bytes(b'new')
        time.sleep(3)
        assert app.count() == before + 1, 'quiet A never returned while B kept writing'
    finally:
        stop.set()
        if thread.is_alive():
            thread.join()
        app.close()
    print('PASS: arbitrary pause, quiet return, continued busy pause, no backfill, ordinary arrivals')


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    if '--inside' in sys.argv:
        inside()
        return
    gaming()
    sys.path.insert(0, r'C:\Users\Omid\.claude\skills\correct')
    from hidden import popen
    with (WORK / 'inside.log').open('wb') as out, (WORK / 'inside.err').open('wb') as err:
        process = popen([sys.executable, '-B', str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            code = process.wait(timeout=90)
        finally:
            process.close()
    print((WORK / 'inside.log').read_text(encoding='utf-8', errors='replace'))
    print((WORK / 'inside.err').read_text(encoding='utf-8', errors='replace'))
    raise SystemExit(code)


if __name__ == '__main__':
    main()

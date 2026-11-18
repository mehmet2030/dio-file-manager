"""Just Made CPU under a build: 3,000 temp-name/rename files in six folders in 30 s.
Run like why_smoke.py (DFM_EXE, DFM_USE_WORK). Both views must stay below 0.1%
of one core in each of five cycle-counter windows. Also report cpu_budget.py's
unchanged process-tree readings, including every strict-limit failure.
"""
import ctypes as C
from ctypes import wintypes as W
import importlib.util
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import threading
import time
import uuid
import winreg

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks/fresh_cpu'))
import input_smoke as base
WORK = base.WORK
TOOLS = Path(r'C:\Users\Omid\.agents\tools')
spec = importlib.util.spec_from_file_location('cpu_budget', TOOLS / 'cpu_budget.py')
cpu = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cpu)
K = C.WinDLL('kernel32', use_last_error=True)
K.OpenProcess.restype = W.HANDLE
K.QueryProcessCycleTime.argtypes = [W.HANDLE, C.POINTER(C.c_ulonglong)]
K.CloseHandle.argtypes = [W.HANDLE]
with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'HARDWARE\DESCRIPTION\System\CentralProcessor\0') as key:
    MHZ = winreg.QueryValueEx(key, '~MHz')[0]


def cycles(h):
    n = C.c_ulonglong()
    assert K.QueryProcessCycleTime(h, C.byref(n)), C.get_last_error()
    return n.value


def build(folder, go, result):
    try:
        go.wait()
        start = result['started_at'] = time.monotonic()
        for i in range(3000):
            d = folder / f'part{i % 6}'
            p = d / f'f{i:05}.tmp'
            p.write_bytes(b'o' * 200)
            p.replace(d / f'f{i:05}.obj')
            if i == 2999:
                result['last_write_at'] = time.monotonic()
                result['last_write_elapsed'] = result['last_write_at'] - start
            time.sleep(max(0, start + (i + 1) * .01 - time.monotonic()))
        result['operations'] = 3000
        result['elapsed'] = time.monotonic() - start
    except BaseException as error:
        result['error'] = repr(error)


def gaming():
    r = subprocess.run([sys.executable, str(TOOLS / 'gaming.py'), 'check'], creationflags=subprocess.CREATE_NO_WINDOW)
    if r.returncode == 3:
        r = subprocess.run([sys.executable, str(TOOLS / 'gaming.py'), 'wait', '--cap', '60'], creationflags=subprocess.CREATE_NO_WINDOW)
    assert r.returncode == 0, f'gaming gate {r.returncode}; stopped'


def sample(view, run):
    gaming()
    name = f'{view}-{run}-{uuid.uuid4().hex[:8]}'
    folder = WORK / name
    for i in range(6):
        (folder / f'part{i}').mkdir(parents=True)
    os.environ['DFM_TEST_FRESH_ONLY'] = str(folder)
    extra = ('--loc', 'fresh', '--zoom', '0') if view == 'open' else ('--zoom', '0')
    app = base.App(name, WORK / 'view', 'list', 'dark', extra=extra)
    h = K.OpenProcess(0x1000, False, app.proc.pid)
    assert h
    result, writer = {}, None
    try:
        state = app.snap()
        assert state['fresh_running'] == 1 and (state['loc'] == 5) == (view == 'open')
        time.sleep(8)  # snapshot drawing and startup finish before either counter begins
        go = threading.Event()
        writer = threading.Thread(target=build, args=(folder, go, result))
        writer.start()
        tree = cpu.ProcessTree(cpu.psutil.Process(app.proc.pid))
        tree.poll()
        c0, t0 = cycles(h), time.monotonic()
        go.set()
        strict = cpu.measure(tree, 30)
        elapsed = time.monotonic() - t0
        cycle_pct = (cycles(h) - c0) / (MHZ * 1e6) / elapsed * 100
        writer.join(timeout=15)
        assert not writer.is_alive() and result.get('operations') == 3000, result
        time.sleep(5)  # the last arrival must reach the visible list without F5
        state = app.snap()
        row = dict(view=view, run=run, cycles_pct=cycle_pct, process_tree_pct=strict,
                   strict_pass=strict < .1, elapsed=elapsed, writer=result,
                   missed=state['fresh_missed'], groups=state['fresh_total'],
                   listed_files=sum(g[1] for g in state['fresh']))
        print(json.dumps(row), flush=True)
        with (WORK / 'samples.jsonl').open('a', encoding='utf-8') as f:
            f.write(json.dumps(row) + '\n')
        assert t0 <= result['started_at'] <= result['last_write_at'] <= t0 + elapsed, 'writer outlasted the CPU window: %s' % row
        assert not row['missed'], row
        if view == 'open':
            assert 0 < row['listed_files'] < 3000, row  # busy program output pauses
            ordinary = folder / 'ordinary'
            ordinary.mkdir()
            (ordinary / 'personal.txt').write_bytes(b'user file')
            time.sleep(3)
            assert sum(g[1] for g in app.snap()['fresh']) == row['listed_files'] + 1, 'ordinary arrival lost'
        return row
    finally:
        if writer:
            writer.join(timeout=15)
        K.CloseHandle(h)
        app.close()


def inside():
    (WORK / 'view').mkdir(parents=True, exist_ok=True)
    rows = []
    for run in range(1, 6):
        for view in ('closed', 'open') if run % 2 else ('open', 'closed'):
            rows.append(sample(view, run))
    for view in ('closed', 'open'):
        selected = [r for r in rows if r['view'] == view]
        print(json.dumps(dict(view=view, cycles_median=statistics.median(r['cycles_pct'] for r in selected),
                              strict_all_pass=all(r['strict_pass'] for r in selected))), flush=True)
    assert all(r['cycles_pct'] < .1 for r in rows), 'Just Made exceeds 0.1% of one core; see samples.jsonl'


def main():
    for d in ('tmp', 'appdata', 'localappdata'):
        (WORK / d).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'),
                      APPDATA=str(WORK / 'appdata'), LOCALAPPDATA=str(WORK / 'localappdata'))
    if '--inside' in sys.argv:
        inside()
        return 0
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (WORK / 'fresh-cpu.log').open('wb') as out, (WORK / 'fresh-cpu.err').open('wb') as err:
        process = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return process.wait(timeout=700)
        finally:
            process.close()


if __name__ == '__main__':
    raise SystemExit(main())

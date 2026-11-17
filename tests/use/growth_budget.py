"""What grew on a real folder tree: budgets (docs/design.md "What grew"), on the hidden desktop.

The scan walks PATH in place of drive C (a sandbox drive list and DFM_TEST_GROWTH_ROOTS), never a real drive. Fails over:
  - the exe is at most 30,000 bytes larger than DFM_BASE_EXE (the same code without this feature), and under 819,200 bytes in all;
  - while the scan runs the window answers every message in under 50 ms;
  - the peak working set is at most the base exe's, running the same minute, plus 20 MB;
  - idle CPU is below 0.1 % of one core over 20 s once the scan has ended;
  - growth.txt is at most 512 KB.
Usage: DFM_BASE_EXE=<exe without the feature> python tests/use/growth_budget.py PATH [PATH ...]   (DFM_EXE, DFM_USE_WORK as in input_smoke.py)
Use --real-drives to opt into read-only scans of the real fixed drives. DFM_BASE_EXE then selects
an optional old build with the feature, which reports snapshot times. C: must produce its first chip
within 600 s if above the display threshold. Add --capture to save a chip and popover after measuring.
Writes <work>/growth-budget.json.
"""
import ctypes as C
from ctypes import wintypes as W
import json
import msvcrt
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base

WORK = base.WORK
K = C.WinDLL('kernel32', use_last_error=True)
P = C.WinDLL('psapi', use_last_error=True)
MB = 10 ** 6
FIRST_SCAN_SECONDS = 600
MIN_NEW_BYTES = 100 << 20


class MEM(C.Structure):
    _fields_ = [('cb', W.DWORD), ('PageFaultCount', W.DWORD), ('PeakWorkingSetSize', C.c_size_t), ('WorkingSetSize', C.c_size_t),
                ('QuotaPeakPagedPoolUsage', C.c_size_t), ('QuotaPagedPoolUsage', C.c_size_t),
                ('QuotaPeakNonPagedPoolUsage', C.c_size_t), ('QuotaNonPagedPoolUsage', C.c_size_t),
                ('PagefileUsage', C.c_size_t), ('PeakPagefileUsage', C.c_size_t)]


K.OpenProcess.restype = W.HANDLE
K.OpenProcess.argtypes = [W.DWORD, W.BOOL, W.DWORD]
P.GetProcessMemoryInfo.argtypes = [W.HANDLE, C.POINTER(MEM), W.DWORD]
K.GetProcessTimes.argtypes = [W.HANDLE, C.POINTER(W.FILETIME), C.POINTER(W.FILETIME), C.POINTER(W.FILETIME), C.POINTER(W.FILETIME)]
K.GetTickCount64.restype = C.c_ulonglong
K.CreateFileW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, C.c_void_p, W.DWORD, W.DWORD, W.HANDLE]
K.CreateFileW.restype = W.HANDLE
INVALID_HANDLE = C.c_void_p(-1).value


def mem_mb(h):
    m = MEM(); m.cb = C.sizeof(m)
    assert P.GetProcessMemoryInfo(h, C.byref(m), m.cb)
    return m.WorkingSetSize / 1048576, m.PeakWorkingSetSize / 1048576


def cpu_s(h):
    c, e, k, u = (W.FILETIME() for _ in range(4))
    assert K.GetProcessTimes(h, C.byref(c), C.byref(e), C.byref(k), C.byref(u))
    t = lambda f: ((f.dwHighDateTime << 32) | f.dwLowDateTime) / 1e7
    return t(k) + t(u)


def run_one(exe, label, path, with_scan):
    base.EXE = Path(exe)
    gfile = WORK / 'appdata' / 'dio-file-manager' / 'growth.txt'
    gfile.unlink(missing_ok=True)
    os.environ['DFM_TEST_GROWTH_ROOTS'] = f'C={path}' if with_scan else ''
    os.environ['DFM_TEST_GROWTH_DELAY_MS'] = '300'
    out = dict(exe=label, path=str(path))
    a = base.App(f'budget-{label}', WORK / 'folder', 'grid', 'light')
    try:
        h = K.OpenProcess(0x1000 | 0x0400, False, a.proc.pid)
        t0 = time.monotonic()
        worst, peak = 0.0, 0.0
        while time.monotonic() - t0 < (900 if with_scan else 12):
            worst = max(worst, a.msg(0))
            peak = max(peak, mem_mb(h)[1])
            if with_scan and gfile.exists() and time.monotonic() - t0 > 1:
                break
            time.sleep(.05)
        out['scan_seconds'] = round(time.monotonic() - t0, 1)
        if with_scan:
            assert gfile.exists(), 'no snapshot after 15 minutes'
        time.sleep(1.0)
        c0, w0 = cpu_s(h), time.monotonic()
        time.sleep(20)   # no message sent: the window is left alone
        out['idle_cpu_pct_of_one_core_over_20s'] = round(100 * (cpu_s(h) - c0) / (time.monotonic() - w0), 3)
        ws, pk = mem_mb(h)
        out.update(max_message_ms_during_scan=round(worst * 1000, 1), working_set_mb=round(ws, 1), peak_working_set_mb=round(max(peak, pk), 1),
                   growth_file_bytes=gfile.stat().st_size if gfile.exists() else 0)
    finally:
        a.close()
    return out


def real_roots():
    mask = K.GetLogicalDrives()
    roots = [f'{chr(65 + i)}:\\' for i in range(26) if mask >> i & 1]
    K.GetDriveTypeW.argtypes = [W.LPCWSTR]
    return {r[0]: r for r in roots if K.GetDriveTypeW(r) == 3}


def first_snapshots(file):
    # Allow the worker to replace the snapshot atomically even while we read the previous one.
    h = K.CreateFileW(str(file), 0x80000000, 7, None, 3, 0, None)
    if h == INVALID_HANDLE:
        return {}
    with os.fdopen(msvcrt.open_osfhandle(h, os.O_RDONLY | os.O_BINARY), encoding='utf-8') as f:
        lines = f.read().splitlines()
    roots = {}
    letter = None
    for line in lines:
        if line.startswith('S '):
            letter = line.split()[1]
        elif letter is not None and line.startswith('F '):
            _, _, fresh, path = line.split(' ', 3)
            if path == '':
                roots[letter] = int(fresh)
    return roots


def first_chips(file, start_tick, final=False):
    try:
        lines = file.read_text(encoding='ascii').splitlines(keepends=True)
    except FileNotFoundError:
        return {}
    chips = {}
    for line in lines:
        if line.endswith('\n'):
            fields = line.split()
            if final and (len(fields) < 3 or fields[2] != 'final'):
                continue
            letter, tick = fields[:2]
            chips.setdefault(letter, (int(tick) - start_tick) / 1000)
    return chips


def run_real(exe, label, roots, folder):
    base.EXE = Path(exe)
    file = WORK / 'appdata' / 'dio-file-manager' / 'growth.txt'
    file.unlink(missing_ok=True)
    os.environ.pop('DFM_TEST_DRIVES', None)
    os.environ.pop('DFM_TEST_GROWTH_DELAY_MS', None)
    os.environ.pop('DFM_TEST_GROWTH_REAL_DRIVES', None)
    os.environ.pop('DFM_TEST_GROWTH_ROOTS', None)
    if label == 'old':
        # The old exe needs explicit roots to run the equivalent drive walks in test mode.
        os.environ['DFM_TEST_GROWTH_ROOTS'] = ';'.join(f'{letter}={path}' for letter, path in roots.items())
    else:
        os.environ['DFM_TEST_GROWTH_REAL_DRIVES'] = '1'
    paint_file = WORK / (label + '.growth-paint')
    paint_file.unlink(missing_ok=True)
    os.environ['DFM_TEST_GROWTH_PAINT_LOG'] = str(paint_file)
    start_tick = K.GetTickCount64()
    a = base.App(label, folder, 'grid', 'dark', extra=('--size', '1280x800'))
    h = K.OpenProcess(0x1000 | 0x0400, False, a.proc.pid)
    scans, chips, finals, fresh = {}, {}, {}, {}
    idle = None
    worst = 0.0
    timeouts = 0
    reply = C.c_size_t()
    try:
        cap = 2400
        while time.monotonic() - a.started <= cap:
            before = time.monotonic()
            C.set_last_error(0)
            if not base.U.SendMessageTimeoutW(a.hwnd, 0, 0, 0, 2, 500, C.byref(reply)):
                if C.get_last_error() != 1460:
                    raise C.WinError(C.get_last_error())
                timeouts += 1
            worst = max(worst, time.monotonic() - before)
            arrived = first_snapshots(file)
            new_scan = arrived.keys() - scans.keys()
            for letter in sorted(new_scan):
                scans[letter] = time.monotonic() - a.started
                fresh[letter] = arrived[letter]
                print(f'{label} {letter}: snapshot at {scans[letter]:.1f}s', flush=True)
            painted = first_chips(paint_file, start_tick)
            for letter in painted.keys() - chips.keys():
                print(f'{label} {letter}: first chip at {painted[letter]:.3f}s', flush=True)
            chips = painted
            finals = first_chips(paint_file, start_tick, final=True)
            due_chips = {letter for letter, n in fresh.items() if n >= MIN_NEW_BYTES and label == 'growth'}
            if roots.keys() <= scans.keys() and due_chips <= finals.keys():
                break
            if label == 'growth' and time.monotonic() - a.started > FIRST_SCAN_SECONDS:
                if 'C' not in chips and fresh.get('C', MIN_NEW_BYTES) >= MIN_NEW_BYTES:
                    break
            time.sleep(.1)
        if roots.keys() <= scans.keys():
            time.sleep(1)
            c0, w0 = cpu_s(h), time.monotonic()
            time.sleep(20)
            idle = 100 * (cpu_s(h) - c0) / (time.monotonic() - w0)
            cpu_log = WORK / f'{label}.idle-cpu.log'
            with cpu_log.open('w', encoding='utf-8') as out:
                check = subprocess.run([sys.executable, r'C:\Users\Omid\.agents\tools\cpu_budget.py',
                                        '--pid', str(a.proc.pid), '--max', '0.1'],
                                       stdout=out, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
            print(cpu_log.read_text(encoding='utf-8'), flush=True)
            out_cpu = check.returncode
        else:
            out_cpu = None
        if label == 'growth' and chips and '--capture' in sys.argv:
            shown = {d['root']: d for d in a.snap()['growth']['drives']}
            drive = shown['C' if 'C' in chips else min(chips, key=chips.get)]
            x, y, w, height = drive['chip']
            a.click(x + w / 2, y + height / 2)
            a.until('growth popover did not open', lambda: a.snap()['growth']['pop'] >= 0)
            time.sleep(.4)
            a.snap()
            shutil.copyfile(str(a.base) + '.png', WORK / 'what-grew-popover.png')
        ws, peak = mem_mb(h)
        return dict(exe=label, fixed=list(roots), scan_seconds=scans, chip_seconds=chips, final_chip_seconds=finals,
                    new_file_bytes=fresh, cpu_seconds=round(cpu_s(h), 3),
                    working_set_mb=ws, peak_working_set_mb=peak, idle_cpu_pct=idle,
                    max_message_ms=worst * 1000, message_timeouts=timeouts, idle_cpu_check_exit=out_cpu)
    finally:
        K.CloseHandle(h)
        # A slow window must still return the results of the capped scan.
        base.U.AttachThreadInput(a.our_tid, a.tid, False)
        base.U.PostMessageW(a.hwnd, 0x10, 0, 0)
        try:
            a.proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            a.proc.kill()
            a.proc.wait()


def real_inside():
    roots = real_roots()
    assert 'C' in roots, 'C: is not a fixed drive'
    folder = WORK / 'folder'
    folder.mkdir(exist_ok=True)
    results = []
    if os.environ.get('DFM_BASE_EXE'):
        results.append(run_real(os.environ['DFM_BASE_EXE'], 'old', roots, folder))
        print(json.dumps(results[-1]), flush=True)
    r = run_real(os.environ['DFM_EXE'], 'growth', roots, folder)
    results.append(r)
    print(json.dumps(r), flush=True)
    (WORK / 'growth-budget.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    fails = []
    for letter in roots:
        new_bytes = r['new_file_bytes'].get(letter)
        chip = r['chip_seconds'].get(letter)
        if new_bytes is None:
            fails.append(f'{letter}: snapshot was not saved before the check ended')
        elif new_bytes < MIN_NEW_BYTES:
            if chip is not None:
                fails.append(f'{letter}: showed a chip below the display threshold')
            print(f'{letter}: below the display threshold', flush=True)
        elif letter == 'C' and (chip is None or chip > FIRST_SCAN_SECONDS):
            fails.append(f'C: no chip drawn within {FIRST_SCAN_SECONDS} seconds')
        elif chip is None:
            fails.append(f'{letter}: no chip drawn before the check ended')
    if r['max_message_ms'] > 50 or r['message_timeouts']:
        fails.append(f"message delay {r['max_message_ms']:.1f} ms (budget 50)")
    if r['idle_cpu_pct'] is None or r['idle_cpu_pct'] >= 0.1:
        fails.append(f"idle CPU {r['idle_cpu_pct']} % (budget below 0.1)")
    if r['idle_cpu_check_exit'] != 0:
        fails.append('not all five idle CPU windows passed')
    if len(results) == 2 and r['peak_working_set_mb'] > results[0]['peak_working_set_mb'] + 20:
        fails.append(f"peak working set {r['peak_working_set_mb']:.1f} MB, main {results[0]['peak_working_set_mb']:.1f} MB")
    for reason in fails:
        print('FAIL ' + reason, flush=True)
    return bool(fails)


def inside():
    if '--real-drives' in sys.argv:
        return real_inside()
    (WORK / 'folder').mkdir(parents=True, exist_ok=True)
    os.environ['DFM_TEST_DRIVES'] = str(WORK / 'drives.txt')
    (WORK / 'drives.txt').write_text(f'C 3 Local Disk|{238200 * MB}|{38700 * MB}\n', encoding='utf-8')
    exe, base_exe = Path(os.environ['DFM_EXE']), Path(os.environ['DFM_BASE_EXE'])
    fails, results = [], []
    grew = exe.stat().st_size - base_exe.stat().st_size
    if grew > 30000: fails.append(f'exe grew {grew} bytes (budget 30000)')
    if exe.stat().st_size >= 819200: fails.append(f'exe is {exe.stat().st_size} bytes (budget 819200)')
    results.append(dict(exe_bytes=exe.stat().st_size, base_exe_bytes=base_exe.stat().st_size, growth_bytes=grew))
    for p in sys.argv[sys.argv.index('--inside') + 1:]:
        ref = run_one(base_exe, 'base', p, False)
        r = run_one(exe, 'growth', p, True)
        results += [ref, r]
        print(json.dumps(ref), json.dumps(r), flush=True)
        if r['max_message_ms_during_scan'] >= 50: fails.append(f"{p}: message delay {r['max_message_ms_during_scan']} ms")
        if r['peak_working_set_mb'] > ref['peak_working_set_mb'] + 20: fails.append(f"{p}: peak working set {r['peak_working_set_mb']} MB, base {ref['peak_working_set_mb']} MB")
        if r['idle_cpu_pct_of_one_core_over_20s'] >= 0.1: fails.append(f"{p}: idle CPU {r['idle_cpu_pct_of_one_core_over_20s']} %")
        if r['growth_file_bytes'] > 512 * 1024: fails.append(f"{p}: growth.txt {r['growth_file_bytes']} bytes")
    (WORK / 'growth-budget.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    print('FAIL ' + '; '.join(fails) if fails else 'budgets met', flush=True)
    return 1 if fails else 0


def main():
    for d in ('tmp', 'appdata'):
        (WORK / d).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if '--real-drives' in sys.argv:
        local = WORK / 'localappdata'
        local.mkdir(exist_ok=True)
        os.environ.update(LOCALAPPDATA=str(local), DFM_TEST_REGROOT=rf'Software\DFMTest\{uuid.uuid4().hex}')
    if '--inside' in sys.argv:
        return inside()
    if '--real-drives' not in sys.argv and not os.environ.get('DFM_BASE_EXE'):
        print('set DFM_BASE_EXE to the exe built without this feature')
        return 2
    gaming = r'C:\Users\Omid\.agents\tools\gaming.py'
    rc = subprocess.run([sys.executable, gaming, 'check'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc == 3:
        subprocess.run([sys.executable, gaming, 'wait', '--cap', '60'], check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    elif rc:
        return rc
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (WORK / 'growth-budget.log').open('wb') as out, (WORK / 'growth-budget.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside', *sys.argv[1:]], ROOT, dict(os.environ, DFM_EXE=str(base.EXE)), b'', out, err)
        try:
            return run.wait(timeout=5400)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

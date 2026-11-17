"""What grew on a real folder tree: budgets (docs/design.md "What grew"), on the hidden desktop.

The scan walks PATH in place of drive C (a sandbox drive list and DFM_TEST_GROWTH_ROOTS), never a real drive. Fails over:
  - the exe is at most 30,000 bytes larger than DFM_BASE_EXE (the same code without this feature), and under 819,200 bytes in all;
  - while the scan runs the window answers every message in under 50 ms;
  - the peak working set is at most the base exe's, running the same minute, plus 20 MB;
  - idle CPU is below 0.1 % of one core over 20 s once the scan has ended;
  - growth.txt is at most 512 KB.
Usage: DFM_BASE_EXE=<exe without the feature> python tests/use/growth_budget.py PATH [PATH ...]   (DFM_EXE, DFM_USE_WORK as in input_smoke.py)
Writes <work>/growth-budget.json.
"""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base

WORK = base.WORK
K = C.WinDLL('kernel32', use_last_error=True)
P = C.WinDLL('psapi', use_last_error=True)
MB = 10 ** 6


class MEM(C.Structure):
    _fields_ = [('cb', W.DWORD), ('PageFaultCount', W.DWORD), ('PeakWorkingSetSize', C.c_size_t), ('WorkingSetSize', C.c_size_t),
                ('QuotaPeakPagedPoolUsage', C.c_size_t), ('QuotaPagedPoolUsage', C.c_size_t),
                ('QuotaPeakNonPagedPoolUsage', C.c_size_t), ('QuotaNonPagedPoolUsage', C.c_size_t),
                ('PagefileUsage', C.c_size_t), ('PeakPagefileUsage', C.c_size_t)]


K.OpenProcess.restype = W.HANDLE
K.OpenProcess.argtypes = [W.DWORD, W.BOOL, W.DWORD]
P.GetProcessMemoryInfo.argtypes = [W.HANDLE, C.POINTER(MEM), W.DWORD]
K.GetProcessTimes.argtypes = [W.HANDLE, C.POINTER(W.FILETIME), C.POINTER(W.FILETIME), C.POINTER(W.FILETIME), C.POINTER(W.FILETIME)]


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


def inside():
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
    if '--inside' in sys.argv:
        return inside()
    if not os.environ.get('DFM_BASE_EXE'):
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
            return run.wait(timeout=3000)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

"""Just Made budgets, measured on the release exe on the private desktop (run it like fresh_smoke.py). It watches one sandbox only
(DFM_TEST_FRESH_ONLY) so the numbers are the app's own cost, not other programs' writing on the drives. Over any budget it exits 1.
  - the exe stays under the size budget;
  - CPU of the process over 30 s: under 0.1 % of one core while nothing is written, and while a build-like writer creates 2,000 files;
  - working set with 60,000 tracked files: at most 25 MB over the same app with none;
  - the window answers a message within 50 ms (worst of the probes) while 2,000 files are written and Just Made is open."""
import ctypes as C
from ctypes import wintypes as W
import json, os, shutil, subprocess, sys, threading, time
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]   # the worktree
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base
WORK = base.WORK
SB = WORK / 'sandbox'
K = C.WinDLL('kernel32', use_last_error=True)
P = C.WinDLL('psapi', use_last_error=True)
K.OpenProcess.restype = W.HANDLE
OUT, FAIL = {}, []

class PMC(C.Structure):
    _fields_ = [('cb', W.DWORD), ('PageFaultCount', W.DWORD), ('PeakWorkingSetSize', C.c_size_t), ('WorkingSetSize', C.c_size_t),
                ('QuotaPeakPagedPoolUsage', C.c_size_t), ('QuotaPagedPoolUsage', C.c_size_t), ('QuotaPeakNonPagedPoolUsage', C.c_size_t),
                ('QuotaNonPagedPoolUsage', C.c_size_t), ('PagefileUsage', C.c_size_t), ('PeakPagefileUsage', C.c_size_t)]

import winreg
with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'HARDWARE\DESCRIPTION\System\CentralProcessor\0') as _k:
    MHZ = winreg.QueryValueEx(_k, '~MHz')[0]

def cpu_ms(h):
    """CPU time of all threads in ms of one core, from the cycle counter (the clock-tick time of GetProcessTimes steps by 15.6 ms)."""
    cy = C.c_ulonglong()
    K.QueryProcessCycleTime(h, C.byref(cy))
    return cy.value / (MHZ * 1000.0)

def ws_mb(h):
    m = PMC(); m.cb = C.sizeof(m)
    P.GetProcessMemoryInfo(h, C.byref(m), m.cb)
    return m.WorkingSetSize / 1048576.0

def check(name, ok, value, budget):
    OUT[name] = {'value': value, 'budget': budget, 'ok': bool(ok)}
    if not ok: FAIL.append(name)

def probe_during(a, work, seconds=None):
    """Worst round trip of a message to the window while `work` runs."""
    worst, n, stop = [0.0], [0], threading.Event()
    def loop():
        r = C.c_size_t()
        while not stop.is_set():
            t = time.perf_counter()
            base.U.SendMessageTimeoutW(a.hwnd, 0, 0, 0, 2, 2000, C.byref(r))
            worst[0] = max(worst[0], (time.perf_counter() - t) * 1000); n[0] += 1
            time.sleep(.005)
    th = threading.Thread(target=loop); th.start()
    try: work()
    finally: stop.set(); th.join()
    return worst[0], n[0]

def start(name, fresh_view):
    view = WORK / 'view'; view.mkdir(exist_ok=True)   # outside the watched sandbox: the folder listing's own watcher stays quiet
    a = base.App(name, view, 'list', 'dark', extra=('--loc', 'fresh', '--zoom', '0') if fresh_view else ())
    return a, K.OpenProcess(0x1000 | 0x0400 | 0x0010, False, a.proc.pid)

def main():
    shutil.rmtree(SB, ignore_errors=True)
    SB.mkdir(parents=True)
    os.environ['DFM_TEST_FRESH_ONLY'] = str(SB)
    size = Path(base.EXE).stat().st_size
    check('exe_bytes', size <= 819200, size, 819200)
    # 1. the app is in an ordinary folder (Just Made not open). Two copies run side by side: one watches the folder, the control watches an
    #    empty one, so the window's own work is taken out; the cost of Just Made is the difference.
    (SB.parent / 'none').mkdir(exist_ok=True)
    exe_dir = WORK / 'exe'; exe_dir.mkdir(exist_ok=True)
    shutil.copyfile(base.EXE, exe_dir / 'dio-file-manager.exe'); base.EXE = exe_dir / 'dio-file-manager.exe'   # the build below rewrites the original
    BUILD = Path(os.environ.get('DFM_BUDGET_BUILD') or ROOT.parent / 'build')   # the build folder the real-build line rebuilds
    os.environ['DFM_TEST_FRESH_ONLY'] = str(SB)
    a, h = start('budget-a', False)
    os.environ['DFM_TEST_FRESH_ONLY'] = str(SB.parent / 'none')
    c, hc = start('budget-c', False)
    def both(seconds, work=None):
        a0, c0 = cpu_ms(h), cpu_ms(hc)
        (work or (lambda: time.sleep(seconds)))()
        return round(cpu_ms(h) - a0, 1), round(cpu_ms(hc) - c0, 1)
    def diff(name, r, budget):
        OUT[name + '_watching_and_control'] = r
        check(name, r[0] - r[1] < budget, round(r[0] - r[1], 1), budget)
    try:
        time.sleep(4)
        diff('cpu_ms_quiet_30s', both(30), 30)
        # stress, for information: 2,000 new files in 30 s, each made through a temp name and a rename
        def stress():
            d = SB / 'build'; d.mkdir()
            t0 = time.monotonic()
            for i in range(2000):
                tmp = d / f'o{i}.tmp'; tmp.write_bytes(b'o' * 200)
                os.replace(tmp, d / f'o{i}.obj')
                time.sleep(max(0, t0 + (i + 1) * 0.015 - time.monotonic()))
            time.sleep(3)
        r = both(0, stress)
        OUT['stress_2000_files_in_30s_ms_watching_and_control'] = r
        OUT['stress_us_per_file'] = round((r[0] - r[1]) * 1000 / 2000, 1)
        time.sleep(130)   # past the last size recheck
        diff('cpu_ms_quiet_after_stress_30s', both(30), 30)
    finally:
        K.CloseHandle(h); K.CloseHandle(hc); a.close(); c.close()
    # a real build: this project, rebuilt from clean while the app watches its build folder (a minute or two of compiling and linking)
    os.environ['DFM_TEST_FRESH_ONLY'] = str(BUILD)
    a, h = start('budget-d', False)
    os.environ['DFM_TEST_FRESH_ONLY'] = str(SB.parent / 'none')
    c, hc = start('budget-e', False)
    try:
        time.sleep(15)   # past the window's own start-up work (an idle copy spent 2 ms or 30 ms in the build's window depending on whether it was still starting)
        def real_build():
            t0 = time.monotonic()
            r = subprocess.run(['cmake', '--build', str(BUILD), '--config', 'MinSizeRel', '--clean-first', '-j', '8', '--target', 'dio-file-manager'],
                               capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
            OUT['real_build_s'] = round(time.monotonic() - t0, 1); OUT['real_build_exit'] = r.returncode
            time.sleep(5)
        r = both(0, real_build)
        s = a.snap()
        OUT['real_build_groups'] = s['fresh_total']; OUT['real_build_missed'] = s['fresh_missed']
        OUT['real_build_files'] = sum(g[1] for g in s['fresh'])
        diff('cpu_ms_during_real_build', r, round(0.001 * OUT['real_build_s'] * 1000, 1))   # 0.1 % of one core over the build's own time
    finally:
        K.CloseHandle(h); K.CloseHandle(hc); a.close(); c.close()
    os.environ['DFM_TEST_FRESH_ONLY'] = str(SB)
    # 2. Just Made open: the window stays quick while 2,000 files are written, and with 60,000 tracked files
    a, h = start('budget-b', True)
    try:
        time.sleep(4)
        def burst():
            d = SB / 'burst'; d.mkdir()
            for i in range(2000): (d / f'f{i:04d}.log').write_bytes(b'x' * 100)
            time.sleep(4)
        worst, n = probe_during(a, burst)
        OUT['probes'] = n
        check('window_delay_ms_during_2000_files', worst < 50, round(worst, 1), 50)
        a.snap(); time.sleep(2)
        ws0 = ws_mb(h)
        OUT['ws_before_bulk_mb'] = round(ws0, 1)
        t0 = time.monotonic()
        for k in range(40):
            d = SB / 'bulk' / f'd{k:02d}'; d.mkdir(parents=True)
            for i in range(1500): (d / f'f{i}.dat').write_bytes(b'b')
        OUT['bulk_write_s'] = round(time.monotonic() - t0, 1)
        time.sleep(15)
        s = a.snap()
        OUT['fresh_total_groups_after_bulk'] = s['fresh_total']; OUT['missed_after_bulk'] = s['fresh_missed']
        time.sleep(2)
        ws1 = ws_mb(h)
        OUT['ws_60000_mb'] = round(ws1, 1)
        check('ws_growth_mb_60000_files', ws1 - ws0 <= 25, round(ws1 - ws0, 1), 25)
        worst, n = probe_during(a, lambda: (a.key(0x74), time.sleep(1.5)))
        check('window_delay_ms_listing_with_60000_files', worst < 50, round(worst, 1), 50)
    finally:
        K.CloseHandle(h); a.close()
    OUT['failed'] = FAIL
    print(json.dumps(OUT, indent=1))
    (WORK / 'budget.json').write_text(json.dumps(OUT, indent=1), encoding='utf-8')
    sys.exit(1 if FAIL else 0)

main()

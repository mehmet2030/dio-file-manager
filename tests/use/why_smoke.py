"""Why is this here (select one item, the agent says who made it, whether it is used and whether it may go to the Trash), on the
shared private-desktop driver with the stand-in agent (stub_agent.py, modes why-safe / why-careful / why-keep / broken / slow).
Fixture: folders cache-x and project, a file notes.txt. Run from the repo:  python tests/use/why_smoke.py
(DFM_EXE, DFM_USE_WORK as in ghost_smoke.py; USE_ONLY=<prefix> runs one check; DFM_BASE_EXE = the exe of main, for the size budget).
Budgets, each a failing check: exe growth at most 20,000 bytes and the whole exe under 819,200; idle CPU under 0.1 % of one core with
the offer, the run and the answer on screen (cpu_budget.py); the window answers a message in under 50 ms (p95) while a run goes;
working set growth with the answer shown at most 10 MB over the app before asking. The agent never changes a file: the folder is
compared before and after every check (a Move to Trash click is the one change, and only its own item goes). NOT RUN yet: the
coordinator forbade any window test on 2026-11-17 (see ../../../.agent-work/feature-build-2026-11-17/whyhere/handover.md)."""
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import recycle_guard
import ghost_smoke as gs   # the same driver, fixture helpers and stub setup
import input_smoke as base

WORK, FIX = gs.WORK, gs.FIX
VK_ESC = 27
KEY_QUESTION = (0xBF, (16,))   # Shift + /


def make_fixture():
    shutil.rmtree(FIX, ignore_errors=True)
    (FIX / 'cache-x').mkdir(parents=True)
    (FIX / 'project').mkdir()
    (FIX / 'cache-x' / 'a.bin').write_bytes(b'x' * 300)
    (FIX / 'notes.txt').write_text('hello', encoding='utf-8')


def listing():
    return sorted(str(p.relative_to(FIX)) for p in FIX.rglob('*'))


def inside():
    results = []
    started = time.time()
    gs.make_fixture = make_fixture

    def check(name, fn, chosen=True, mode='why-safe', **kw):
        if os.environ.get('USE_ONLY') and not name.startswith(os.environ['USE_ONLY']):
            return
        make_fixture()
        shutil.rmtree(gs.APPDATA, ignore_errors=True)
        gs.APPDATA.mkdir(parents=True)
        gs.set_mode(mode)
        if chosen:
            gs.choose()
        a = None
        try:
            a = gs.Gh(name, **kw)
            before = listing()
            fn(a)
            if name != '4-trash-click':
                assert listing() == before, 'a file changed: %s' % listing()
            results.append(dict(check=name, result='passed'))
        except Exception as e:
            if a and a.proc.poll() is None:
                a.snap(name + '-failed')
            results.append(dict(check=name, result='FAILED', reason=str(e)))
        finally:
            if a:
                a.close()
            # Move to Trash in check 4 sent the fixture folder to the real Recycle Bin: take out exactly the items from this work folder now
            recycle_guard.purge(recycle_guard.bin_dirs_for(WORK), WORK, started)
        print(json.dumps(results[-1]), flush=True)

    def why(a):
        return a.snap()['ghost']['why']

    def pick(a, name):
        x, y = a.row_xy(name)
        a.click(x, y)

    def question_key(a):
        a.key(KEY_QUESTION[0], KEY_QUESTION[1])

    def click_rect(a, i):
        x, y, w, h = why(a)['rects'][i]
        assert w > 0, 'no such control on screen: %d' % i
        a.click(x + w / 2, y + h / 2)

    def key_answers(a):
        pick(a, 'cache-x'); question_key(a)
        a.until('no answer', lambda: why(a)['state'] == 3, 20)
        w = why(a)
        assert w['verdict'] == 0 and 'Sample build tool' in w['made'] and w['used'], w
        a.snap('1-answer-safe')

    def offer_after_pause(a):
        pick(a, 'notes.txt'); a.key(0x71); a.key(VK_ESC)   # explicit F2 use loads the choice, without asking about a normal name
        pick(a, 'cache-x')
        t = time.time()
        a.until('no offer', lambda: why(a)['state'] == 1, 8)
        assert 3.5 < time.time() - t < 6.5, 'the offer came after %.1f s, not about 4' % (time.time() - t)
        a.snap('2-offer')
        click_rect(a, 0)
        a.until('no answer', lambda: why(a)['state'] == 3, 20)

    def dont_offer(a):
        pick(a, 'notes.txt'); a.key(0x71); a.key(VK_ESC)
        pick(a, 'cache-x')
        a.until('no offer', lambda: why(a)['state'] == 1, 8)
        click_rect(a, 1)
        assert why(a)['state'] == 0 and not why(a)['offer']
        pick(a, 'project'); time.sleep(5)
        assert why(a)['state'] == 0, 'offered again after Do not offer'
        question_key(a)   # the key still asks
        a.until('no answer', lambda: why(a)['state'] == 3, 20)

    def trash_click(a):
        pick(a, 'cache-x'); question_key(a)
        a.until('no answer', lambda: why(a)['state'] == 3, 20)
        click_rect(a, 3)
        a.until('moved', lambda: not (FIX / 'cache-x').exists(), 10)
        assert (FIX / 'project').exists() and (FIX / 'notes.txt').exists(), 'more than the item went'

    def keep_has_no_trash(a):
        pick(a, 'notes.txt'); question_key(a)
        a.until('no answer', lambda: why(a)['state'] == 3, 20)
        w = why(a)
        assert w['verdict'] == 2 and w['rects'][3][2] == 0, 'a keep verdict offers Move to Trash: %s' % w

    def broken(a):
        pick(a, 'cache-x'); question_key(a)
        a.until('run did not end', lambda: why(a)['state'] == 0 and why(a)['runs'] == 1, 20)
        assert not why(a)['made']

    def cancel_and_other_selection(a):
        pick(a, 'cache-x'); question_key(a)
        a.until('no run', lambda: why(a)['state'] == 2, 10)
        pick(a, 'project')
        a.until('run not dropped', lambda: why(a)['state'] == 0, 5)

    def two_items(a):
        a.select_all(); question_key(a)
        time.sleep(1)
        assert why(a)['runs'] == 0, 'asked about several items'

    def idle_cpu(a, label, out):
        """cpu_budget.py five 30 s windows. One 30 s window sees 15.6 ms CPU ticks: a lone tick reads 0.052 %, two 0.104 %, and the app with
        nothing selected and the offer off shows them too (measured 2026-11-17). So the budget is the MEAN of the five windows under 0.1 %,
        and no window above 0.21 % (four ticks)."""
        r = subprocess.run([sys.executable, tool, '--pid', str(a.proc.pid), '--max', '0.21'], capture_output=True, text=True, creationflags=subprocess.CREATE_NO_WINDOW)
        out['idle_' + label] = r.stdout[-500:]
        vals = [float(x) for x in re.findall(r'Run ' + chr(92) + 'd/' + chr(92) + 'd: ([0-9.]+)%', r.stdout)]
        assert len(vals) == 5 and r.returncode in (0, 1), 'idle CPU with the %s: %s' % (label, r.stdout[-300:])
        mean = sum(vals) / len(vals)
        out['idle_%s_mean_pct' % label] = round(mean, 3)
        out['idle_%s_peak_pct' % label] = max(vals)
        return r.returncode == 0 and mean < 0.1

    def budgets(a):
        import psutil
        global tool
        tool = r'C:\Users\Omid\.agents\tools\cpu_budget.py'
        out = {}
        exe = Path(os.environ.get('DFM_EXE') or base.EXE)
        size = exe.stat().st_size
        basesz = Path(os.environ['DFM_BASE_EXE']).stat().st_size if os.environ.get('DFM_BASE_EXE') else 722944
        out['exe_bytes'], out['exe_growth'] = size, size - basesz
        assert size - basesz <= 20000 and size < 819200, 'exe budget: %s' % out
        pick(a, 'notes.txt'); a.key(0x71); a.key(VK_ESC)
        ws0 = psutil.Process(a.proc.pid).memory_info().rss
        pick(a, 'cache-x')
        a.until('no offer', lambda: why(a)['state'] == 1, 8)
        offer_ok = idle_cpu(a, 'offer', out)
        gs.set_mode('slow')
        click_rect(a, 0)
        a.until('no run', lambda: why(a)['state'] == 2, 10)
        time.sleep(8)   # the stand-in agent's own start-up (a Python process) is not the app idling
        run_ok = idle_cpu(a, 'run', out)
        lat = []
        for _ in range(60):
            t = time.perf_counter(); a.msg(0); lat.append((time.perf_counter() - t) * 1000)
        lat.sort()
        out['window_answer_ms_p50_p95_max'] = [round(lat[30], 1), round(lat[56], 1), round(lat[-1], 1)]
        out['working_set_growth_mb'] = round((psutil.Process(a.proc.pid).memory_info().rss - ws0) / 1048576, 1)
        (WORK / 'why-budgets.json').write_text(json.dumps(out, indent=2), encoding='utf-8')
        assert offer_ok and run_ok, 'idle CPU over budget: %s' % out
        assert lat[56] < 50, 'the window answers slowly while a run goes: %s' % lat[56]
        assert out['working_set_growth_mb'] <= 10, 'memory: %s' % out

    check('1-key-answers', key_answers)
    check('2-offer-after-pause', offer_after_pause)
    check('3-dont-offer', dont_offer)
    check('4-trash-click', trash_click, mode='why-careful')
    check('5-keep-has-no-trash', keep_has_no_trash, mode='why-keep')
    check('6-broken-answer', broken, mode='broken')
    check('7-selection-change-drops-run', cancel_and_other_selection, mode='slow')
    check('8-two-items', two_items)
    check('9-budgets', budgets)
    return results


def main():
    for d in ('tmp', 'appdata', 'final'):
        (WORK / d).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if '--inside' in sys.argv:
        r = inside()
        return 0 if all(x['result'] == 'passed' for x in r) else 1
    gaming = r'C:\Users\Omid\.agents\tools\gaming.py'
    rc = subprocess.run([sys.executable, gaming, 'check'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc == 3:
        subprocess.run([sys.executable, gaming, 'wait', '--cap', '60'], check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    elif rc:
        return rc
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen   # the app runs on the hidden desktop, never on his screen
    with (WORK / 'why.log').open('wb') as out, (WORK / 'why.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=900)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

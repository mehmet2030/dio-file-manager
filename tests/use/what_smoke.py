"""What is this + the AI submenu, using real Win32 messages on a private desktop.
DFM_REAL_WHAT=1 runs two real Claude Haiku requests instead of the stand-in.
All settings, fixtures and captures stay below DFM_USE_WORK. No real pointer input.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/what-is-this/tmp/use'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base
import ghost_smoke as gs

WORK = base.WORK
FIX = WORK / 'fixture'
REAL = os.environ.get('DFM_REAL_WHAT') == '1'
TARGET = ROOT if REAL else FIX
PERSIAN = 'گزارش فروش و نتیجه‌های ماه گذشته برای بررسی وضعیت کسب‌وکار.txt'


def gaming():
    tool = r'C:\Users\Omid\.agents\tools\gaming.py'
    rc = subprocess.run([sys.executable, tool, 'check'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc == 3:
        rc = subprocess.run([sys.executable, tool, 'wait', '--cap', '60'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc:
        raise RuntimeError('Window run deferred: gaming check %d' % rc)


def inside():
    results = []
    configs = [('grid-light', 'grid', 'light', '1440x900'), ('list-dark', 'list', 'dark', '1440x900')]
    if not REAL:
        configs += [('grid-dark', 'grid', 'dark', '1440x900'), ('list-light', 'list', 'light', '1440x900'),
                    ('narrow-persian', 'grid', 'dark', '390x844')]

    def ai(a, name, action=2, picture=None):
        s = a.snap()
        idx = s['names'].index(name)
        x, y, w, h = s['row']
        xy = (x + 80, y + (idx - s['first']) * h + h / 2) if a.view == 'list' else a.cell_xy(idx)
        a.rclick(*xy)
        for _ in range(6):
            a.key(40)
        a.key(39)  # Right opens AI; Enter and a mouse click work too.
        time.sleep(.4)
        if picture:
            a.snap(picture)
        for _ in range(action):
            a.key(40)
        a.key(13)

    for label, view, theme, size in configs:
        gaming()
        (WORK / 'appdata/dio-file-manager').mkdir(parents=True, exist_ok=True)
        (WORK / 'appdata/dio-file-manager/agent.txt').write_text('agent=claude\nmodel=haiku\nwhy_offer=0\n' if REAL else 'agent=test\nmodel=\nwhy_offer=0\n')
        os.environ['DFM_STUB_MODE'] = str(gs.MODE)
        os.environ['DFM_STUB_PID'] = str(gs.PID)
        if REAL:
            os.environ.pop('DFM_TEST_AGENT', None)
            os.environ.pop('DFM_TEST_NO_AGENTS', None)
        else:
            os.environ['DFM_TEST_AGENT'] = 'python -I "%s"' % gs.STUB
            os.environ['DFM_TEST_NO_AGENTS'] = '1'
        gs.set_mode('ok')
        a = None
        before = {str(p.relative_to(FIX)): p.read_bytes() for p in FIX.rglob('*') if p.is_file()}
        try:
            a = base.App(label, TARGET, view, theme, ('--zoom', '3' if view == 'grid' else '0', '--size', size))
            a.wait_ready()
            assert a.snap()['what']['runs'] == 0, 'ran without a request'
            name = 'src' if label == 'list-dark' else PERSIAN if label == 'narrow-persian' else 'README.md'
            if not REAL and label == 'grid-light':
                a.cell(a.snap()['names'].index(name))
                other = a.snap()['names'].index('src')
                a.click(*a.cell_xy(other), mods=(17,))
                a.click(*a.cell_xy(other), mods=(17,))
                assert a.snap()['selection'] == [name] and a.snap()['cursor'] == other, 'stale cursor case not set up'
            ai(a, name, picture='ai-submenu' if label == 'grid-light' else None)
            a.until('no description', lambda: a.snap()['what']['state'] == 2, 180 if REAL else 15)
            s = a.snap(label + '-answer')
            assert s['what']['open'] and s['what']['text'], s['what']
            if label == 'narrow-persian':
                assert 'گزارش' in s['what']['text'], s['what']
            a.key(27)
            a.until('Esc did not close it', lambda: not a.snap()['what']['open'])
            if not REAL and label == 'grid-light':
                # Invalid output, process failure, timeout, outside click while waiting.
                for mode, timeout in [('broken', None), ('fail', None), ('slow', 1800)]:
                    if timeout:
                        a.close()
                        os.environ['DFM_TEST_AGENT_TIMEOUT_MS'] = str(timeout)
                        gaming()
                        a = base.App(label + '-timeout', FIX, view, theme, ('--zoom', '3'))
                    gs.set_mode(mode)
                    ai(a, 'README.md')
                    if mode == 'slow':
                        a.until('no wait state', lambda: a.snap()['what']['state'] == 1)
                        a.snap('waiting')
                    a.until('no plain error', lambda: a.snap()['what']['state'] == 3, 12)
                    assert a.snap()['what']['text'] and a.snap()['what']['open']
                    a.snap('error-' + mode)
                    a.key(27)
                os.environ.pop('DFM_TEST_AGENT_TIMEOUT_MS', None)
                gs.set_mode('slow')
                ai(a, 'README.md')
                a.until('no pending run', lambda: a.snap()['what']['state'] == 1)
                a.click(520, 420)
                a.until('outside click did not close', lambda: not a.snap()['what']['open'])
                gs.set_mode('ok')
                # Both moved menu commands still reach their original flows.
                ai(a, 'README.md', action=1)
                a.until('Suggest names did not run from AI', lambda: bool(a.snap()['ghost']['pairs']))
                a.key(27)
                ai(a, 'README.md', action=3)
                a.until('Why did not run from AI', lambda: a.snap()['ghost']['why']['state'] == 3)
                a.key(27)
            after = {str(p.relative_to(FIX)): p.read_bytes() for p in FIX.rglob('*') if p.is_file()}
            assert before == after, 'request changed fixture files'
            results.append(dict(check=label, result='passed', answer=s['what']['text']))
        except Exception as e:
            if a and a.proc.poll() is None:
                a.snap(label + '-failed')
            results.append(dict(check=label, result='FAILED', reason=str(e)))
        finally:
            if a:
                a.close()
        print(json.dumps(results[-1], ensure_ascii=True), flush=True)
        time.sleep(1)
    (WORK / 'results.json').write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding='utf-8')
    return int(any(r['result'] != 'passed' for r in results))


def main():
    for path in (WORK / 'tmp', WORK / 'appdata', FIX / 'src'):
        path.mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if not REAL:
        (FIX / 'README.md').write_text((ROOT / 'README.md').read_text(encoding='utf-8'), encoding='utf-8')
        (FIX / PERSIAN).write_text('گزارش فروش ماه گذشته: میزان فروش ده درصد بیشتر شد.', encoding='utf-8')
        (FIX / 'src/main.c').write_text('/* Source code for the file manager. */\nint main(void) { return 0; }\n')
    if '--inside' in sys.argv:
        return inside()
    gaming()
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (WORK / 'what.log').open('wb') as out, (WORK / 'what.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=600)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

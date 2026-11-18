"""What grew, through the real window on the private desktop.
Sandbox drives (DFM_TEST_DRIVES) and a growth.txt fixture in the redirected APPDATA stand in for the owner's drives; DFM_TEST_GROWTH_ROOTS
names the folders a scan may walk (none by default: a check never walks a real drive). Cases:
  net      two snapshots a week apart: C shows "+18.4 GB" with a lighter part on its bar; a click opens the popover (the total, "since <day>",
           the folders with growth of their own, the one that shrank); a click on a row opens that folder; Esc closes it
  dayone   one snapshot only: "+12.4 GB", "new files, last 7 days" and the line about when the weekly figure shows
  quiet    growth under 100 MB, or no snapshot: no chip, no lighter part
  scan     no file: a fast drive displays a chip while another drive is still scanning
Pictures of the whole window, light and dark, go to WORK/shots. Run from the repo: python tests/use/growth_smoke.py
(DFM_USE_WORK and DFM_EXE select isolated artifacts and the executable.)
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base

WORK = base.WORK
SHOTS = Path(os.environ.get('DFM_SHOTS', WORK / 'shots'))
GB = 10 ** 9
MB = 10 ** 6
DAY = 86400
# letter, type, label, total, free
DRIVES = [
    ('C', 3, 'Local Disk', 238200 * MB, 38700 * MB),   # used 199.5 GB
    ('D', 3, 'Projects', 512 * GB, 300 * GB),
    ('E', 3, 'Shared', 500 * GB, 250 * GB),
    ('G', 2, 'USB Stick', 64 * GB, 44 * GB),
]


def write_drives():
    f = WORK / 'drives.txt'
    f.write_text(''.join(f'{l} {t} {n}|{tot}|{free}\n' for l, t, n, tot, free in DRIVES), encoding='utf-8')
    return f


def snap(letter, t, used, total, folders):
    """folders: (path, size, fresh); the first must be the root ('')."""
    return f'S {letter} {t} {used} {total}\n' + ''.join(f'F {s} {fr} {p}\n' for p, s, fr in folders)


def write_growth(text):
    d = WORK / 'appdata' / 'dio-file-manager'
    d.mkdir(parents=True, exist_ok=True)
    f = d / 'growth.txt'
    if text is None:
        f.unlink(missing_ok=True)
    else:
        f.write_text('dfm-growth 1\n' + text, encoding='utf-8')


def net_fixture():
    now = int(time.time())
    total, used = 238200 * MB, 199500 * MB
    old = [('', 150 * GB, 0), ('Windows', 20 * GB, 0), ('Users', 60 * GB, 0), ('Users\\Omid', 59 * GB, 0), ('Users\\Omid\\Downloads', 10 * GB, 0),
           ('Users\\Omid\\AppData\\Local\\Temp', 2 * GB, 0), ('ProgramData\\Old', 5 * GB, 0)]
    new = [('', 168 * GB, 12 * GB), ('Windows', 20 * GB, 0), ('Users', 78 * GB, 12 * GB), ('Users\\Omid', 77 * GB, 12 * GB), ('Users\\Omid\\Downloads', 14 * GB, 3 * GB),
           ('Users\\Omid\\AppData\\Local\\Temp', 11 * GB, 8 * GB), ('ProgramData\\Old', 3 * GB, 0)]
    return snap('C', now - 7 * DAY, used - 18400 * MB, total, old) + snap('C', now - 60, used, total, new)


def dayone_fixture():
    now = int(time.time())
    total, used = 238200 * MB, 199500 * MB
    new = [('', 168 * GB, 12400 * MB), ('Users', 78 * GB, 12 * GB), ('Users\\Omid\\Downloads', 14 * GB, 4 * GB)]
    return snap('C', now - 60, used, total, new)


def quiet_fixture():
    now = int(time.time())
    a = snap('C', now - 7 * DAY, 199 * GB, 238200 * MB, [('', 100 * GB, 0), ('Users', 30 * GB, 0)])
    b = snap('C', now - 60, 199 * GB + 50 * MB, 238200 * MB, [('', 100 * GB, 40 * MB), ('Users', 30 * GB, 40 * MB)])
    return a + b   # 50 MB: under the 100 MB that is shown (and D, E: no snapshot at all)


def shot(a, label):
    SHOTS.mkdir(parents=True, exist_ok=True)
    a.snap()
    shutil.copyfile(str(a.base) + '.png', SHOTS / (label + '.png'))


def growth_of(s, letter):
    for d in s['growth']['drives']:
        if d['root'] == letter:
            return d
    return None


def wait_chip(a, letter, seconds=15):
    a.until(f'no chip for {letter}', lambda: growth_of(a.snap(), letter) is not None and growth_of(a.snap(), letter)['chip'][2] > 0, seconds)
    return growth_of(a.snap(), letter)


def centre(r):
    return r[0] + r[2] / 2, r[1] + r[3] / 2


def open_popover(a, letter='C'):
    c = wait_chip(a, letter)
    a.click(*centre(c['chip']))
    a.until('popover did not open', lambda: a.snap()['growth']['pop'] >= 0, 3)
    time.sleep(.5)
    return a.snap()


def inside():
    results = []
    shutil.rmtree(SHOTS, ignore_errors=True)
    os.environ['DFM_TEST_DRIVES'] = str(write_drives())
    os.environ['DFM_TEST_GROWTH_ROOTS'] = ''
    folder = WORK / 'folder'
    folder.mkdir(parents=True, exist_ok=True)

    def check(name, fn, fixture, theme='light', size='1280x800', roots=None, delay=None):
        if os.environ.get('USE_ONLY') and not name.startswith(os.environ['USE_ONLY']):
            return
        write_growth(fixture)
        os.environ['DFM_TEST_GROWTH_ROOTS'] = roots or ''
        if delay:
            os.environ['DFM_TEST_GROWTH_DELAY_MS'] = str(delay)
        else:
            os.environ.pop('DFM_TEST_GROWTH_DELAY_MS', None)
        a = None
        try:
            a = base.App(name, folder, 'grid', theme, extra=('--size', size))
            fn(a, name)
            results.append(dict(check=name, result='passed'))
        except Exception as e:
            if a and a.proc.poll() is None:
                try:
                    a.snap(name + '-failed')
                except Exception:
                    pass
            results.append(dict(check=name, result='FAILED', reason=repr(e)))
        finally:
            if a and a.proc.poll() is None:
                a.proc.kill()

    def net(a, n):
        c = wait_chip(a, 'C')
        assert c['text'] == '+18.4 GB' and c['net'], f'{n}: chip {c}'
        assert c['seg'][2] >= 4, f'{n}: no lighter part on the bar: {c["seg"]}'
        chip, seg = c['chip'], c['seg']
        assert chip[0] > seg[0] + seg[2] - 1 or chip[1] + chip[3] <= seg[1] + 11, f'{n}: chip {chip} and bar part {seg} overlap'
        s = a.snap()
        assert growth_of(s, 'D') is None and growth_of(s, 'E') is None and growth_of(s, 'G') is None, f'{n}: a chip on a drive without growth'
        shot(a, n + '-closed')
        s = open_popover(a)
        g = s['growth']
        assert g['since'].startswith('since '), f'{n}: since line {g["since"]!r}'
        rows = g['rows']
        assert rows[0]['path'] == 'Users\\Omid\\AppData\\Local\\Temp' and abs(rows[0]['bytes'] - 9 * GB) < 10 * MB, f'{n}: first row {rows[:1]}'
        paths = [r['path'] for r in rows]
        assert 'Users\\Omid\\Downloads' in paths and 'Users\\Omid' in paths, f'{n}: rows {paths}'
        assert all(r['rect'][2] > 40 for r in rows), f'{n}: row buttons {[r["rect"] for r in rows]}'
        shot(a, n + '-popover')
        a.key(27)   # Esc
        a.until('Esc did not close the popover', lambda: a.snap()['growth']['pop'] < 0, 3)
        open_popover(a)
        row = next(r for r in a.snap()['growth']['rows'] if r['path'] == 'Users\\Omid\\Downloads')
        a.click(*centre(row['rect']))
        a.until('the row did not open its folder', lambda: a.snap()['path'].lower().endswith('users\\omid\\downloads') or a.snap()['loc'] != 0, 5)
        assert a.snap()['growth']['pop'] < 0, f'{n}: popover stays open after a row'

    def dayone(a, n):
        c = wait_chip(a, 'C')
        assert c['text'] == '+12.4 GB' and not c['net'], f'{n}: chip {c}'
        s = open_popover(a)
        assert s['growth']['since'] == 'new files, last 7 days', f'{n}: {s["growth"]["since"]!r}'
        assert s['growth']['rows'][0]['path'] == 'Users\\Omid\\Downloads' or s['growth']['rows'][0]['path'] == 'Users', f'{n}: rows {s["growth"]["rows"]}'
        shot(a, n)

    def quiet(a, n):
        time.sleep(1.5)
        s = a.snap()
        assert not s['growth']['drives'], f'{n}: {s["growth"]["drives"]}'
        shot(a, n)

    def scan(a, n):
        if a.snap()['narrow']:
            a.click(26, 23)
            a.until('the sidebar sheet did not open', lambda: a.snap()['overlay'], 3)
        d = wait_chip(a, 'D', 30)
        assert d['text'] == '+270.0 MB', f'{n}: chip {d}'
        c = wait_chip(a, 'C', 30)
        assert c['partial'] and c['text'].endswith((' so far', '\u2026')), f'{n}: no clearly partial first chip: {c}'
        if a.snap()['narrow']:
            assert c['text'].endswith('\u2026'), f'{n}: the partial chip did not shorten first: {c}'
        partial = c['bytes']
        shot(a, n + '-partial')
        s = open_popover(a)
        assert 'scan in progress' in s['growth']['since'], f'{n}: partial popover {s["growth"]}'
        shot(a, n + '-partial-popover')
        a.key(27)
        a.until('partial chip was not replaced', lambda: not growth_of(a.snap(), 'C')['partial'], 30)
        c = growth_of(a.snap(), 'C')
        assert c['text'].endswith('MB') and not c['net'], f'{n}: chip {c}'
        assert c['bytes'] == 670 * MB and partial <= c['bytes'], f'{n}: double counted or lost bytes: {partial}, {c}'
        file = WORK / 'appdata' / 'dio-file-manager' / 'growth.txt'
        def saved():
            try:
                text = file.read_text(encoding='utf-8')
            except (FileNotFoundError, PermissionError):
                return False
            return '\nS C ' in text and '\nS D ' in text
        a.until('both snapshots were not saved', saved)

    scanroot = WORK / 'scanroot'
    shutil.rmtree(scanroot, ignore_errors=True)
    for sub, sz in (('big', 300), ('big/nested', 270), ('small', 100)):
        (scanroot / sub).mkdir(parents=True, exist_ok=True)
        with open(scanroot / sub / 'f.bin', 'wb') as f:
            f.truncate(sz * MB)
    for theme in ('light', 'dark'):
        check(f'net-{theme}', net, net_fixture(), theme)
        check(f'dayone-{theme}', dayone, dayone_fixture(), theme)
    check('quiet', quiet, quiet_fixture())
    for i in range(140):
        (scanroot / f'z-{i}').mkdir()
    os.environ['DFM_TEST_FSZ_DELAY_MS'] = '50'
    fast = scanroot / 'big' / 'nested'
    for theme in ('light', 'dark'):
        check(f'scan-{theme}', scan, None, theme, roots=f'C={scanroot};D={fast}', delay=400)
    for theme in ('light', 'dark'):
        for width in (720, 480):
            check(f'scan-{theme}-{width}', scan, None, theme, size=f'{width}x640', roots=f'C={scanroot};D={fast}', delay=400)
    for r in results:
        print(r)
    return 0 if all(r['result'] == 'passed' for r in results) else 1


def main():
    for d in ('tmp', 'appdata'):
        (WORK / d).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if '--inside' in sys.argv:
        return inside()
    gaming = r'C:\Users\Omid\.agents\tools\gaming.py'
    rc = subprocess.run([sys.executable, gaming, 'check'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc == 3:
        subprocess.run([sys.executable, gaming, 'wait', '--cap', '60'], check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    elif rc:
        return rc
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (WORK / 'run.log').open('wb') as out, (WORK / 'run.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=10 * 60)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

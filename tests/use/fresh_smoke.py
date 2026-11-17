"""Just Made (Fresh Trail) on the private desktop: files written under a sandbox show up as groups; Delete moves a group's new files to the Recycle Bin, Undo brings them back.
Run on the hidden desktop (see tests/README.md); DFM_EXE and DFM_USE_WORK as in input_smoke.py. The sandbox is under the work folder (not a temp folder: those are noise on purpose)."""
import json, os, shutil, sys, time
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base
WORK = base.WORK
SB = WORK / 'sandbox'
OUT = {}

def mine(g):
    return {k[-60:]: v[1] for k, v in g.items() if 'fresh-trail' in k}

def groups(a):
    s = a.snap()
    return s, {g[0]: g for g in s['fresh']}

def wait_group(a, folder, count, seconds=12):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        a.key(0x74)   # F5
        time.sleep(.5)
        s, g = groups(a)
        if folder in g and g[folder][1] == count:
            return s, g
    return s, g

def main():
    shutil.rmtree(SB, ignore_errors=True)
    SB.mkdir(parents=True)
    a = base.App('fresh', SB, 'list', 'dark', extra=('--loc', 'fresh', '--zoom', '0'))
    try:
        s = a.snap()
        assert s['loc'] == 5 and s['fresh_running'] == 1, s['loc']
        t0 = time.monotonic()
        burst = SB / 'burst'; burst.mkdir()
        for i in range(2000): (burst / f'f{i:04d}.log').write_bytes(b'x' * 100)
        OUT['burst_write_s'] = round(time.monotonic() - t0, 2)
        s, g = wait_group(a, str(burst), 2000)
        OUT['burst'] = g.get(str(burst))
        assert str(burst) in g and g[str(burst)][1] == 2000, g
        time.sleep(32)   # groups that fill within 30 s of each other merge into their parent: keep the cases apart
        zipd = SB / 'dl'; zipd.mkdir()
        for i in range(30): (zipd / f'p{i}.png').write_bytes(b'y' * 500)
        (zipd / 'sub').mkdir(); (zipd / 'sub' / 'inner.txt').write_bytes(b'z')
        s, g = wait_group(a, str(zipd), 31)
        OUT['zip_group'] = g.get(str(zipd)); OUT['sub_group'] = g.get(str(zipd / 'sub'))
        assert str(zipd) in g and g[str(zipd)][1] == 31 and str(zipd / 'sub') not in g, (s['loc'], s['count'], s['state'], s['fresh_total'], len(g), s['fresh_missed'], mine(g))
        time.sleep(32)
        pers = SB / 'پوشهٔ تست'; pers.mkdir(); (pers / 'قرارداد.txt').write_bytes(b'p' * 10)
        (SB / 'quick.txt').write_bytes(b'q'); os.remove(SB / 'quick.txt')   # created, then deleted at once
        ad = SB / 'AppData' / 'Local'; ad.mkdir(parents=True); (ad / 'secret.bin').write_bytes(b'a')
        time.sleep(2)
        s, g = wait_group(a, str(pers), 1)
        OUT['persian'] = g.get(str(pers))
        assert str(pers) in g, sorted(g)
        OUT['appdata_groups'] = [k for k in g if 'AppData' in k]
        OUT['quick_seen'] = any(k == str(SB) for k in g)
        assert not OUT['appdata_groups'] and not OUT['quick_seen']
        time.sleep(32)
        for n in ('wt1', 'wt2', 'wt3'):
            (SB / n / '.agent-work').mkdir(parents=True)
            for i in range(5): (SB / n / '.agent-work' / f'shot{i}.png').write_bytes(b'i' * 50)
        s, g = wait_group(a, str(SB), 15)
        OUT['siblings_merged'] = g.get(str(SB))
        OUT['all'] = sorted(g)
        a.snap('fresh-groups')
        s, g = groups(a)
        # select the burst group and delete
        names = s['names']
        idx = [i for i, gg in enumerate(s['fresh']) if gg[0] == str(burst)][0]
        x, y, w, h = s['row']
        a.click(x + 60, y + (idx - s['first']) * h + h / 2)
        a.key(0x2E)   # Delete
        time.sleep(3)
        OUT['after_delete'] = bool(len(list(burst.glob('*.log'))) == 0)
        s, g = groups(a); a.snap('fresh-after-delete')
        OUT['burst_gone_from_list'] = str(burst) not in g
        # Undo
        a.key(ord('Z'), (17,))
        time.sleep(4)
        OUT['after_undo_files'] = len(list(burst.glob('*.log')))
        a.key(0x74); time.sleep(1.5)
        s, g = groups(a); a.snap('fresh-after-undo')
        OUT['after_undo_group'] = g.get(str(burst))
        OUT['missed'] = s['fresh_missed']
    finally:
        a.close()
    print(json.dumps(OUT, ensure_ascii=False, indent=1))
    (WORK / 'result.json').write_text(json.dumps(OUT, ensure_ascii=False, indent=1), encoding='utf-8')

main()

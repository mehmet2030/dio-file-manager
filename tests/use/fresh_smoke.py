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
    os.environ['DFM_TEST_FRESH_ONLY'] = str(SB)   # watch the sandbox only: other programs on E:\w would join the groups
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
        time.sleep(32)   # keep this pair separate from the preceding burst group
        bulk = SB / 'project'; bulk.mkdir()
        (bulk / 'CMakeLists.txt').write_text('# test project\n', encoding='utf-8')
        for name in ('build', 'out', 'obj', 'bin', 'CMakeFiles', 'target', 'dist', 'node_modules', '.cache', '__pycache__', '_cacache', '.git', '.agent-work'):
            d = bulk / name; d.mkdir(); (d / 'hidden.obj').write_bytes(b'x')
        (bulk / 'beside.txt').write_bytes(b'x')
        s, g = wait_group(a, str(bulk), 2)
        OUT['bulk_exclusion'] = g.get(str(bulk))
        assert str(bulk) in g and g[str(bulk)][1] == 2 and not s['fresh_missed'], g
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
        tmpd = SB / 'proj' / 'tmp'; tmpd.mkdir(parents=True)   # an agent's logs and screenshots live in tmp folders of its project: they show
        for i in range(3): (tmpd / f'shot{i}.png').write_bytes(b't' * 40)
        time.sleep(2)
        s, g = wait_group(a, str(pers), 1)
        OUT['persian'] = g.get(str(pers))
        assert str(pers) in g, sorted(g)
        s, g = wait_group(a, str(tmpd), 3)
        OUT['tmp_group'] = g.get(str(tmpd))
        assert str(tmpd) in g and g[str(tmpd)][1] == 3, mine(g)
        OUT['appdata_groups'] = [k for k in g if 'AppData' in k]
        OUT['quick_seen'] = any(k == str(SB) for k in g)
        assert not OUT['appdata_groups'] and not OUT['quick_seen']
        time.sleep(32)
        for n in ('wt1', 'wt2', 'wt3'):
            for sub in ('logs', 'shots'):
                (SB / n / sub).mkdir(parents=True, exist_ok=True)
                for i in range(3): (SB / n / sub / f'f{i}.png').write_bytes(b'i' * 50)
        s, g = wait_group(a, str(SB), 18)   # logs and shots join their worktree, the three worktrees join their folder
        OUT['siblings_merged'] = g.get(str(SB))
        OUT['all'] = sorted(g)
        a.snap('fresh-groups')
        s, g = groups(a)
        # select the unzipped folder's group and delete
        names = s['names']
        idx = [i for i, gg in enumerate(s['fresh']) if gg[0] == str(zipd)][0]
        x, y, w, h = s['row']
        a.click(x + 60, y + (idx - s['first']) * h + h / 2)
        a.key(0x2E)   # Delete
        t1 = time.monotonic()
        while time.monotonic() - t1 < 120 and [f for f in zipd.rglob('*') if f.is_file()]: time.sleep(.5)
        OUT['delete_s'] = round(time.monotonic() - t1, 1)
        OUT['after_delete'] = len([f for f in zipd.rglob('*') if f.is_file()]) == 0
        assert OUT['after_delete'], OUT
        a.key(0x74); time.sleep(1.5)
        s, g = groups(a); a.snap('fresh-after-delete')
        OUT['group_gone_from_list'] = str(zipd) not in g
        # Undo
        a.key(ord('Z'), (17,))
        t1 = time.monotonic()
        while time.monotonic() - t1 < 120 and len([f for f in zipd.rglob('*') if f.is_file()]) < 31: time.sleep(.5)
        OUT['undo_s'] = round(time.monotonic() - t1, 1)
        OUT['after_undo_files'] = len([f for f in zipd.rglob('*') if f.is_file()])
        assert OUT['after_undo_files'] == 31, OUT
        a.key(0x74); time.sleep(3)
        s, g = groups(a); a.snap('fresh-after-undo')
        # the restored files are new: they join the group of that moment, here with the nearby unzipped-worktrees group
        OUT['after_undo_group'] = max((v for k, v in g.items() if k == str(zipd) or str(zipd).startswith(k + os.sep)), key=lambda v: len(v[0]), default=None)
        assert OUT['after_undo_group'] and OUT['after_undo_group'][1] >= 31, (OUT['after_undo_group'], mine(g))
        OUT['missed'] = s['fresh_missed']
    finally:
        a.close()
    # a light-theme picture of a few groups side by side
    L = SB / 'light'
    a = base.App('light-run', SB, 'list', 'light', extra=('--loc', 'fresh', '--zoom', '0'))
    try:
        (L / 'agent-1' / 'logs').mkdir(parents=True); (L / 'agent-2' / 'work' / 'shots').mkdir(parents=True); (L / 'Downloads' / 'pack' / 'sub').mkdir(parents=True)
        for i in range(200): (L / 'agent-1' / 'logs' / f'run{i:03d}.log').write_bytes(b'l' * 3000)
        for i in range(12): (L / 'agent-2' / 'work' / 'shots' / f'shot{i}.png').write_bytes(b's' * 90000)
        for i in range(30): (L / 'Downloads' / 'pack' / f'img{i}.jpg').write_bytes(b'j' * 40000)
        (L / 'Downloads' / 'pack' / 'sub' / 'readme.txt').write_bytes(b'r')
        wait_group(a, str(L / 'Downloads' / 'pack'), 31)
        time.sleep(1.5); a.snap('fresh-light')
    finally:
        a.close()
    print(json.dumps(OUT, ensure_ascii=True, indent=1))
    (WORK / 'result.json').write_text(json.dumps(OUT, ensure_ascii=False, indent=1), encoding='utf-8')

main()

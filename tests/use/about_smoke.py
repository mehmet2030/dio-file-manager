"""About lines (the agent writes one grey line under each file name), on the shared private-desktop driver with the stand-in agent.
The stand-in (stub_agent.py) answers "About lines for the files ..." prompts with "Notes about <name>" (a Persian line for a Persian text).
Fixture and helpers come from ghost_smoke.py. Lines live in the sandbox APPDATA (dio-file-manager/aboutlines.txt), never in the folder.
Run from the repo:  python tests/use/about_smoke.py   (DFM_EXE, DFM_USE_WORK as in input_smoke.py; USE_ONLY=<prefix> runs one check;
DFM_BUDGET=1 adds the Grid and wrapped Details budget checks)"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import ghost_smoke as gs
base = gs.base

WORK, FIX, APPDATA = gs.WORK, gs.FIX, gs.APPDATA
LINES = APPDATA / 'dio-file-manager' / 'aboutlines.txt'
VK_ESC, VK_RET, VK_DOWN = 27, 13, 40
THREE = ['IMG_4821.jpg', 'IMG_4822.jpg', 'a1b2c3d4e5f6.txt']   # the .txt holds Persian text


class Ab(base.App):
    def __init__(self, name, view='grid', theme='light'):
        os.environ['DFM_TEST_AGENT'] = 'python -I "%s"' % gs.STUB
        os.environ['DFM_TEST_NO_AGENTS'] = '1'
        os.environ['DFM_STUB_MODE'] = str(gs.MODE)
        os.environ['DFM_STUB_PID'] = str(gs.PID)
        os.environ.pop('DFM_TEST_AGENT_TIMEOUT_MS', None)
        super().__init__(name, FIX, view, theme, extra=('--zoom', '3') if view == 'grid' else ('--zoom', '0'))
        self.wait_ready()

    def ab(self):
        return self.snap()['about']

    def row_xy(self, name):
        s = self.snap()
        i = s['names'].index(name)
        x, y, w, h = s['row']
        if self.view == 'list':
            return x + 80, y + sum(s['details_rows'][:i - s['first']]) + 18
        return self.cell_xy(i)

    def select_all(self):
        self.key(ord('A'), (17,))

    def suggest(self):
        self.key(ord('R'), (17, 16))

    def disk(self):
        return sorted(p.name for p in FIX.iterdir())

    def open_three(self, names=('IMG_4821.jpg', 'IMG_4822.jpg', 'IMG_4823.jpg')):
        for n in names:
            self.click(*self.row_xy(n))
            self.key(VK_RET)

    def select_names(self, names):
        for i, n in enumerate(names):
            x, y = self.row_xy(n)
            self.click(x, y, (17,) if i else ())

    def open_item_menu(self, names):
        self.select_names(names)
        item = self.row_xy(names[-1])
        self.rclick(*item)
        self.until('the item menu did not open', lambda: self.snap()['ctx'], 3)
        return item

    def highlight_menu_row(self, downs):
        for _ in range(downs):
            self.key(VK_DOWN)

    def add_by_menu(self, names, downs):
        """Select the files, then use Down to highlight Add About Lines (seven presses)."""
        self.open_item_menu(names)
        self.highlight_menu_row(downs)
        self.key(VK_RET)

    def lines_ready(self, n, seconds=20):
        self.until('lines did not arrive (%d wanted): %s' % (n, self.ab()),
                   lambda: len(self.ab()['pairs']) >= n and not self.ab()['running'], seconds)
        return self.ab()['pairs']

    def first_lines(self):
        self.add_by_menu(THREE, 7)
        return self.lines_ready(3)

    def click_rect(self, r):
        x, y, w, h = r
        assert w > 0 and h > 0, ('a button is not on screen', r)
        self.click(x + w / 2, y + h / 2)

    def view_rows(self):
        if self.snap()['popups'] == 0:
            self.click(*self.header_icon(0))
            self.until('View options did not open', lambda: self.snap()['popups'] >= 1)
            time.sleep(.5)
        return self.snap()['menu_rows']

    def pick_view_row(self, i):
        r = self.view_rows()[i]
        self.click(r[0] + r[2] / 2, r[1] + r[3] / 2)
        time.sleep(.3)

    def close_popups(self):
        while self.snap()['popups']:
            self.key(VK_ESC)
            time.sleep(.2)


def inside():
    results = []

    def check(name, fn, chosen=True, **kw):
        if os.environ.get('USE_ONLY') and not name.startswith(os.environ['USE_ONLY']):
            return
        names = gs.make_fixture()
        shutil.rmtree(APPDATA, ignore_errors=True)
        APPDATA.mkdir(parents=True)
        gs.set_mode('ok')
        if chosen:
            gs.choose()
        a = None
        try:
            a = Ab(name, **kw)
            fn(a, names)
            results.append(dict(check=name, result='passed'))
        except Exception as e:
            if a and a.proc.poll() is None:
                a.snap(name + '-failed')
            results.append(dict(check=name, result='FAILED', reason=str(e)))
        finally:
            if a:
                a.close()
        print(json.dumps(results[-1]), flush=True)

    def folder_untouched(a, names):
        extra = [n for n in a.disk() if n not in sorted(names + gs.EXTRA)]
        assert not extra, 'something new in the folder: %s' % extra
        assert a.disk() == sorted(names + gs.EXTRA), 'files changed'

    def menu_three(a, names):
        pairs = dict(map(tuple, a.first_lines()))
        assert len(pairs) == 3, pairs
        assert pairs['IMG_4821.jpg'] == 'Notes about IMG_4821.jpg', pairs
        assert 'خلاصه' in pairs['a1b2c3d4e5f6.txt'], 'the Persian text did not get a Persian line: %s' % pairs
        assert a.ab()['result'] == 'ok', a.ab()
        assert LINES.exists() and 'Notes about IMG_4821.jpg' in LINES.read_text(encoding='utf-8'), 'the lines are not in the settings file'
        folder_untouched(a, names)
        a.snap('1-grid-lines')

    def not_sent_again(a, names):
        a.first_lines()
        (FIX / 'zz-new.txt').write_text('new file', encoding='utf-8')
        a.until('the new file did not show', lambda: 'zz-new.txt' in a.snap()['names'], 10)
        a.key(ord('A'), (17,))
        a.rclick(*a.row_xy('zz-new.txt'))
        a.until('the item menu did not open', lambda: a.snap()['ctx'], 3)
        for _ in range(7):
            a.key(VK_DOWN)
        a.key(VK_RET)
        a.until('second run', lambda: a.ab()['runs'] == 2 and not a.ab()['running'], 20)
        sent = Path(str(gs.PID) + '.prompt').read_text(encoding='utf-8')
        assert 'zz-new.txt' in sent, sent
        assert 'IMG_4821.jpg' not in sent and 'a1b2c3d4e5f6.txt' not in sent, 'files that have lines were sent again:\n' + sent
        assert len(a.ab()['pairs']) == len(names) + len(gs.EXTRA) + 1, len(a.ab()['pairs'])
        (FIX / 'zz-new.txt').unlink()

    def changed_file(a, names):
        a.first_lines()
        (FIX / 'IMG_4821.jpg').write_bytes(b'x' * 100 + b'changed')
        a.until('the changed file kept its line', lambda: len(a.ab()['pairs']) == 2 and all(p[0] != 'IMG_4821.jpg' for p in a.ab()['pairs']), 10)

    def offer_not_now(a, names):
        a.open_three()
        a.until('no offer after three opened files', lambda: a.ab()['offer'] == 1)
        a.snap('2-offer-grid')
        a.click_rect(a.ab()['rects'][1])
        a.until('Not now did not hide the offer', lambda: a.ab()['offer'] == 0)
        a.open_three()
        time.sleep(.5)
        assert a.ab()['offer'] == 0, 'the offer came back in the same folder after Not now'

    def offer_esc_and_leave(a, names):
        a.open_three()
        a.until('no offer', lambda: a.ab()['offer'] == 1)
        a.key(VK_ESC)
        a.until('Esc did not hide the offer', lambda: a.ab()['offer'] == 0)
        a.path(WORK)   # another folder
        a.path(FIX)
        a.open_three()
        time.sleep(.5)
        assert a.ab()['offer'] == 0, 'Esc was Not now: no offer again this session'

    def offer_hides_when_leaving(a, names):
        a.open_three()
        a.until('no offer', lambda: a.ab()['offer'] == 1)
        a.path(WORK)
        a.until('the offer stayed in another folder', lambda: a.ab()['offer'] == 0)

    def offer_runs(a, names):
        a.open_three()
        a.until('no offer', lambda: a.ab()['offer'] == 1)
        a.click_rect(a.ab()['rects'][0])
        a.lines_ready(len(names) + len(gs.EXTRA))
        a.snap('3-offer-run-grid')
        folder_untouched(a, names)

    def first_use_picks(a, names):
        a.open_three()
        a.until('no offer', lambda: a.ab()['offer'] == 1)
        a.click_rect(a.ab()['rects'][0])
        a.until('picker did not open', lambda: a.snap()['ghost']['pop'] == 1)
        assert a.snap()['ghost']['found'] == ['test'], a.snap()['ghost']
        a.snap('4-first-use-picker')
        a.click_rect(a.snap()['ghost']['rects'][4])
        a.until('choice saved', lambda: a.snap()['ghost']['choice'] == 'Test agent \u00b7 Default')
        a.lines_ready(len(names) + len(gs.EXTRA))
        assert a.snap()['ghost']['runs'] == 0, 'Ghost names ran too'

    def cancel(a, names):
        gs.set_mode('slow')
        a.open_three()
        a.until('no offer', lambda: a.ab()['offer'] == 1)
        a.click_rect(a.ab()['rects'][0])
        a.until('running', lambda: a.ab()['running'] and gs.PID.exists())
        a.snap('5-running-bar')
        a.click_rect(a.ab()['rects'][2])
        a.until('cancelled', lambda: a.ab()['result'] == 'cancelled' and not a.ab()['running'])
        time.sleep(1)
        assert not gs.alive(int(gs.PID.read_text())), 'the agent is still running'
        assert a.ab()['pairs'] == []
        folder_untouched(a, names)

    def bg_menu(a, downs):
        """The folder's own menu (right click on empty space): New Folder, Paste, Select All, Open in Terminal, Properties, then
        About Lines and Clear About Lines of This Folder, which show only where the lines are (or to turn them on again)."""
        a.close_popups()
        a.rclick(800, 560)
        a.until('the folder menu did not open', lambda: a.snap()['ctx'], 3)
        for _ in range(downs):
            a.key(VK_DOWN)
        a.key(VK_RET)
        time.sleep(.3)

    def view_menu(a, names):
        a.first_lines()
        a.rclick(800, 560)
        a.until('the folder menu did not open', lambda: a.snap()['ctx'], 3)
        a.snap('6-folder-menu')
        a.key(VK_ESC)
        bg_menu(a, 6)             # About Lines off
        a.until('lines still shown after Off', lambda: a.ab()['off'] == 1 and a.ab()['lines'] == 0)
        assert 'Notes about IMG_4821.jpg' in LINES.read_text(encoding='utf-8'), 'Off lost the lines'
        bg_menu(a, 6)             # on again (the only About row while they are off)
        a.until('lines did not come back', lambda: a.ab()['off'] == 0 and a.ab()['lines'] == 3)
        bg_menu(a, 7)             # Clear About Lines of This Folder
        a.until('Clear left lines', lambda: a.ab()['lines'] == 0)
        assert 'Notes about' not in LINES.read_text(encoding='utf-8'), 'Clear left them in the file'
        s = a.snap('7-cleared-toast')
        a.click(s['vw'] - 110, s['vh'] - 45)   # the toast's Undo (same place as actions_smoke's toast)
        a.until('Undo did not bring the lines back', lambda: a.ab()['lines'] == 3)
        folder_untouched(a, names)

    def folder_only_selection(a, names):
        """A selection of folders only reads nothing (it never turns into the whole folder)."""
        (FIX / 'sub').mkdir()
        a.until('the new folder did not show', lambda: 'sub' in a.snap()['names'], 10)
        a.add_by_menu(['sub'], 7)
        time.sleep(1)
        assert a.ab()['runs'] == 0 and not a.ab()['running'] and a.ab()['pairs'] == [], a.ab()
        (FIX / 'sub').rmdir()

    def suggestions_waiting(a, names):
        """Suggested names waiting for Accept are dropped when About lines starts: the bar shows the run's Cancel, not Accept."""
        a.select_all(); a.suggest()
        a.until('suggestions did not arrive', lambda: a.snap()['ghost']['pairs'])
        gs.set_mode('slow')
        a.add_by_menu(['IMG_4821.jpg'], 7)
        a.until('the About run did not start', lambda: a.ab()['running'] and gs.PID.exists())
        assert a.snap()['ghost']['pairs'] == [], 'the suggestions are still waiting'
        a.snap('11-bar-after-suggestions')
        a.click_rect(a.ab()['rects'][2])
        a.until('cancelled', lambda: a.ab()['result'] == 'cancelled' and not a.ab()['running'])

    def list_view(a, names):
        from PIL import Image, ImageChops
        gs.set_mode('long-about')
        a.add_by_menu([THREE[-1]], 7)
        assert a.lines_ready(1)[0][1].endswith('the next visit.')
        s = a.snap('8-list-lines')
        x, y, _, _ = s['row']
        i = s['names'].index(THREE[-1]) - s['first']
        y += sum(s['details_rows'][:i])
        h = s['details_rows'][i]
        scale = s['chrome']['scale']
        with Image.open(WORK / '8-list-lines.png') as shot:
            # Look past the Name column, below the metadata of the first file.
            crop = tuple(round(p * scale) for p in (x + 420, y + 36, x + 670, y + h - 2))
            colors = shot.crop(crop).convert('RGB').getcolors(10000)
            assert any(r < 185 and g < 190 and b < 200 for _, (r, g, b) in colors), 'About text stopped at the Name column'
        assert base.U.SetWindowPos(a.hwnd, None, 0, 0, round(360 * scale), round(720 * scale), 0x16)
        a.until('the full text did not wrap', lambda: a.snap()['details_rows'][i] > h)
        narrow = a.snap('8-narrow-list-lines')
        assert all(height == 36 for j, height in enumerate(narrow['details_rows']) if j != i)
        x, y, _, _ = narrow['row']
        y += sum(narrow['details_rows'][:i])
        a.msg(0x200, 0, a.point(x + 80, y + 18))
        for _ in range(4):
            a.msg(0x20E, 120 << 16)
            time.sleep(.04)
        a.until('Details did not scroll right', lambda: a.snap()['row'][0] < x - 45)
        a.snap('8-narrow-list-lines-scrolled')
        ink = tuple(round(p * scale) for p in (x + 35, y + 36, x + 145, y + 55))
        with Image.open(WORK / '8-narrow-list-lines.png') as before, Image.open(WORK / '8-narrow-list-lines-scrolled.png') as after:
            assert ImageChops.difference(before.crop(ink).convert('RGB'), after.crop(ink).convert('RGB')).getbbox() is None, 'the description moved with the columns'
        next_name = narrow['names'][i + narrow['first'] + 1]
        a.click(x + 80, y + narrow['details_rows'][i] + 18)
        assert a.snap()['selection'] == [next_name], 'the plain row below the wrapped text was not selectable'

    def dark_grid(a, names):
        a.first_lines()
        time.sleep(.3)
        a.snap('9-dark-grid-lines')

    def dark_list(a, names):
        a.first_lines()
        time.sleep(.3)
        a.snap('10-dark-list-lines')

    def failed_agent(a, names):
        gs.set_mode('broken')
        a.add_by_menu(THREE, 7)
        a.until('the broken answer was not judged', lambda: a.ab()['result'] in ('none', 'failed') and not a.ab()['running'])
        assert a.ab()['pairs'] == []
        folder_untouched(a, names)

    def cpu_mean(pid, what):
        """cpu_budget.py judges each 30 s window alone, and a window shows one 15.6 ms scheduler tick as 0.05%: on a busy PC the stock main exe
        fails single windows too (measured 0.16 and 0.10 with no lines at all). The budget here: the mean of the five windows under 0.1%, no window over 0.25%."""
        import re
        r = subprocess.run([sys.executable, r'C:\Users\Omid\.agents\tools\cpu_budget.py', '--pid', str(pid), '--max', '1'], capture_output=True, text=True, creationflags=subprocess.CREATE_NO_WINDOW)
        vals = [float(v) for v in re.findall(r'Run \d+/\d+: ([0-9.]+)%', r.stdout)]
        assert len(vals) == 5, 'cpu_budget gave no five runs: ' + r.stdout[-400:]
        mean = sum(vals) / 5
        print('%s: mean %.3f%%, windows %s' % (what, mean, vals), flush=True)
        return {'mean_pct': mean, 'windows_pct': vals}

    def working_set_growth(a):
        import psutil
        process = psutil.Process(a.proc.pid)
        # Warm the ordinary menu and screenshot machinery without calling the agent.
        item = a.open_item_menu(THREE)
        a.highlight_menu_row(7)
        a.key(VK_ESC)
        if a.view == 'list':
            a.select_names(THREE)  # Escape also clears the focused Details grid's selection.
            assert set(a.snap()['selection']) == set(THREE)
        time.sleep(10)
        rss0 = process.memory_info().rss
        a.rclick(*item)
        a.highlight_menu_row(7)
        a.key(VK_RET)
        # Taking a test screenshot here would fault renderer pages into the working set.
        a.until('About lines were not saved', LINES.is_file, 20)
        time.sleep(10)   # the "lines added" notice fades in 6 s: idle starts after it
        growth = round((process.memory_info().rss - rss0) / 1048576, 2)
        assert len(LINES.read_bytes().splitlines()) == 3, 'the agent did not save three About lines'
        return growth

    def details_memory(a, names):
        gs.set_mode('long-about')
        scale = a.snap()['chrome']['scale']
        assert base.U.SetWindowPos(a.hwnd, None, 0, 0, round(360 * scale), round(720 * scale), 0x16)
        a.until('Details did not resize', lambda: a.snap()['content_w'] < 400)
        growth = working_set_growth(a)
        print(f'Wrapped Details working-set growth: {growth:.2f} MiB', flush=True)
        assert growth < 2, growth
        assert max(a.snap()['details_rows']) > 60, 'the About text did not wrap'

    def budgets(a, names):
        out = {'working_set_growth_mb': working_set_growth(a)}
        out['lines_file_bytes'] = LINES.stat().st_size
        out['idle_with_lines'] = cpu_mean(a.proc.pid, 'idle CPU with lines on screen')
        gs.set_mode('slow')
        (FIX / 'zz-new.txt').write_text('new', encoding='utf-8')
        a.until('new file', lambda: 'zz-new.txt' in a.snap()['names'], 10)
        a.rclick(*a.row_xy('zz-new.txt'))
        a.until('menu', lambda: a.snap()['ctx'], 3)
        for _ in range(7):
            a.key(VK_DOWN)
        a.key(VK_RET)
        a.until('run started', lambda: a.ab()['running'])
        time.sleep(8)
        frames = Path(str(a.base) + '.frames')
        before = len(frames.read_bytes().splitlines())
        out['idle_while_running'] = cpu_mean(a.proc.pid, 'idle CPU while a run goes')
        out['drawn_frames_while_running'] = len(frames.read_bytes().splitlines()) - before
        lat = []
        for _ in range(60):
            t = time.perf_counter(); a.msg(0); lat.append((time.perf_counter() - t) * 1000)
        lat.sort()
        out['window_answer_ms_p50_p95_max'] = [round(lat[30], 1), round(lat[56], 1), round(lat[-1], 1)]
        (WORK / 'about-budgets.json').write_text(json.dumps(out, indent=2), encoding='utf-8')
        for state in ('idle_with_lines', 'idle_while_running'):
            cpu = out[state]
            assert cpu['mean_pct'] < 0.1 and max(cpu['windows_pct']) < 0.25, (state, cpu)
        assert lat[56] < 50, 'the window answers slowly while a run goes: %s' % lat[56]
        assert out['working_set_growth_mb'] < 2, out
        assert out['lines_file_bytes'] < 1048576, out

    check('1-menu-three-files', menu_three)
    check('2-not-sent-again', not_sent_again)
    check('3-changed-file', changed_file)
    check('4-offer-not-now', offer_not_now)
    check('5-offer-esc-and-leave', offer_esc_and_leave)
    check('6-offer-hides-when-leaving', offer_hides_when_leaving)
    check('7-offer-runs', offer_runs)
    check('8-first-use-picks', first_use_picks, chosen=False)
    check('9-cancel', cancel)
    check('10-view-menu', view_menu)
    check('11-list-view', list_view, view='list')
    check('12-dark-grid', dark_grid, theme='dark')
    check('13-dark-list', dark_list, view='list', theme='dark')
    check('14-broken-answer', failed_agent)
    check('16-folder-only-selection', folder_only_selection)
    check('17-suggestions-waiting', suggestions_waiting)
    if os.environ.get('DFM_BUDGET') or (os.environ.get('USE_ONLY') or '').startswith('15'):
        check('15-budgets', budgets)
    if os.environ.get('DFM_BUDGET') or (os.environ.get('USE_ONLY') or '').startswith('18'):
        check('18-details-memory', details_memory, view='list')
    (WORK / 'about-results.json').write_text(json.dumps(results, indent=2, ensure_ascii=False), encoding='utf-8')
    return int(any(r['result'] != 'passed' for r in results))


def main():
    for d in ('tmp', 'appdata', 'final'):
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
    started = time.strftime('%H:%M:%S')
    with (WORK / 'about.log').open('wb') as out, (WORK / 'about.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=900)
        finally:
            run.close()
            with open(r'E:\w\dio-file-manager\.agent-work\feature-build-2026-11-17\test-runs.log', 'a', encoding='utf-8') as log:
                log.write('about_smoke.py | %s | %s | hidden | aboutlines\n' % (started, time.strftime('%H:%M:%S')))


if __name__ == '__main__':
    raise SystemExit(main())

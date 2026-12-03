"""Win32 overlay entrance tests on a private desktop.

DFM_EXE and DFM_USE_WORK select the executable and scratch folder.
Use --strips DIR to save six whole-window motion strips.
Use --slice-a to exercise the surfaces available before Slice B is integrated.
"""
import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time

import input_smoke as base
from clipboard_guard import preserved_clipboard


def collect(probe, message, timeout=4):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        time.sleep(.001)
    raise AssertionError(message)


class App(base.App):
    def snap(self):
        request = self.base.with_suffix('.state')
        request.touch()
        base.U.InvalidateRect(self.hwnd, None, False)
        collect(lambda: not request.exists(), 'No state-only response')
        return json.loads(self.base.with_suffix('.json').read_text(encoding='utf-8'))

    def picture(self):
        from PIL import Image
        state = super().snap()
        with Image.open(self.base.with_suffix('.png')) as image:
            return state, image.convert('RGB')

    def frame_log(self):
        lines = [line.split() for line in self.base.with_suffix('.frames').read_text().splitlines()]
        motion = {int(p[1]) for p in lines if len(p) == 2 and p[0] == 'M'}
        return [(int(p[1]), float(p[0]), int(p[1]) in motion) for p in lines if len(p) == 10 and p[0] != 'D']

    def press(self, point, right=False):
        p = self.point(*point)
        self.msg(0x200, 0, p)
        self.msg(0x204 if right else 0x201, 2 if right else 1, p)
        self.msg(0x205 if right else 0x202, 0, p)

    def tap(self, key):
        self.msg(0x100, key, 1)
        self.msg(0x101, key, 0xC0000001)


@contextmanager
def app(name, folder, theme='light', size='1080x720', **env):
    previous = {key: os.environ.get(key) for key in env}
    os.environ.update({k: str(v) for k, v in env.items()})
    try:
        window = App(name, folder, theme=theme, extra=('--size', size, '--zoom', '3'))
        try:
            yield window
        finally:
            window.close()
    finally:
        for key, value in previous.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value


def midpoint(rect):
    x, y, w, h = rect
    assert w > 0 and h > 0, rect
    return x + w / 2, y + h / 2


def wait_state(a, predicate, message):
    def check():
        state = a.snap()
        return state if predicate(state) else None
    return collect(check, message)


def opening(a, action):
    mark = a.frame_log()[-1][0]
    action()
    return collect(lambda: next((row for row in a.frame_log() if row[0] > mark and row[2]), None),
                   f'{a.name}: entrance was not recorded')


def click_first(a, trigger, point, verify):
    first = opening(a, trigger)
    assert a.frame_log()[-1][0] == first[0], f'{a.name}: missed first presented layout'
    a.press(point)
    acted = wait_state(a, verify, f'{a.name}: click at settled point {point} did not act')
    return first, acted


def quiet(a):
    time.sleep(.85)  # let the tooltip, any startup notifications and the entrance settle
    before = a.frame_log()[-1][0]
    time.sleep(.4)
    assert a.frame_log()[-1][0] == before, f'{a.name}: settled overlay still draws frames'


def view_button(s):
    bar = [r for r in s['chrome']['nodrag'] if r[1] > s['vh'] - 46 and r[2] <= 72]
    assert len(bar) == 3, bar
    return midpoint(max(bar))


def context_and_view(folder):
    with app('context', folder) as a:
        point = (720, 418)
        a.press(point, right=True)
        collect(lambda: (s := a.snap())['cascades'] and s['cascades'][0]['rows'][0]['r'][3], 'Context menu missing')
        quiet(a)
        rows = {r['label']: r['r'] for r in a.snap()['cascades'][0]['rows']}
        a.key(27)
        x, y, w, h = rows['New Folder']
        click_first(a, lambda: a.press(point, right=True), (x + w / 2, y + h - 1), lambda s: s['act'] & 1)
        a.key(27)
        x, y, w, h = rows['Select All']
        click_first(a, lambda: a.press(point, right=True), (x + w / 2, y + h - 1),
                    lambda s: not s['cascades'] and len(s['selection']) == s['count'])
        opening(a, lambda: a.press(point, right=True))
        opening(a, lambda: a.tap(27))
        opening(a, lambda: a.press(point, right=True))
        assert a.snap()['cascades'], 'Rapid reopen lost the context menu'
        a.key(27)
        quiet(a)

    with app('narrow-view', folder, size='360x280') as a:
        trigger = view_button(a.snap())
        a.click(*trigger)
        s = a.snap()
        assert len(s['menu_rows']) == 6, s['menu_rows']
        x, y, w, h = s['menu_rows'][0]
        clip = s['menu_scroll']
        point = (x + w / 2, max(y, clip[1]) + 1)
        a.key(27)
        click_first(a, lambda: a.press(trigger), point, lambda s: not s['popups'] and s['sort_key'] == 0)
        a.key(27)
        s = a.snap()
        sidebar = min(r for r in s['chrome']['nodrag'] if r[1] < 46)
        opening(a, lambda: a.press(midpoint(sidebar)))
        assert a.snap()['overlay']
        opening(a, lambda: a.tap(27))
        assert not a.snap()['overlay']


def sibling_swap(a, trigger):
    a.rclick(*trigger)
    a.menu_choose('More Options')
    collect(lambda: len((s := a.snap())['cascades']) == 2 and s['cascades'][1]['rows'][0]['label'] == 'A',
            'Shell sibling fixture did not load')
    rows = a.snap()['cascades'][1]['rows']
    first = opening(a, lambda: a.press(midpoint(rows[0]['r'])))
    last = opening(a, lambda: a.press(midpoint(rows[1]['r'])))
    assert last[1] - first[1] < .095, 'Sibling swap missed the entrance window'
    collect(lambda: len((s := a.snap())['cascades']) == 3 and s['cascades'][2]['rows'][0]['label'] == 'B loaded',
            'Sibling swap did not replace A with B')


def jobs_and_dialogs(folder):
    target = folder / 'target'
    target.mkdir(exist_ok=True)
    with app('jobs', folder, DFM_TEST_COPY_DELAY_MS=400) as a, preserved_clipboard(a.hwnd):
        index = a.snap()['names'].index('copy.txt')
        a.cell(index)
        a.key(ord('C'), (17,))
        a.path(target)

        def paste():
            a.keys((17,))
            a.tap(ord('V'))
            a.msg(0)  # give the app a chance to read the modifier before clearing it

        paste()
        almost_done = collect(lambda: (s := a.snap())['job']['total'] and s['job']['done'] == s['job']['total'] and s,
                              'Copy did not reach its last callback')
        a.keys(())
        time.sleep(.34)  # the fixture holds the last callback for 400 ms
        first = opening(a, lambda: a.press(midpoint(almost_done['job_button'])))
        done = wait_state(a, lambda s: not s['jobs'], 'Last copy never finished')
        close = next(row for row in a.frame_log() if row[0] > first[0] and row[2])
        assert close[1] - first[1] < .120 and not done['job_pop']
        assert (target / 'copy.txt').read_bytes() == (folder / 'copy.txt').read_bytes()

        paste()
        s = collect(lambda: (s := a.snap())['act'] & 8 and s['action_rects'][2][3] and s, 'Copy conflict missing')
        skip = midpoint(s['action_rects'][2])
        a.keys(())
        a.click(*skip)
        collect(lambda: not a.snap()['jobs'], 'First conflict did not resolve')
        a.keys((17,))
        click_first(a, paste, skip, lambda s: not (s['act'] & 8) and not s['jobs'])
        a.keys(())
        collect(lambda: not a.snap()['jobs'], 'Repeated conflict did not resolve during entry')


def capture_strips(folder, output):
    from PIL import Image, ImageChops
    from motion_measure import montage
    from app_icons_smoke import center_rgb, icon_center

    scenes = (
        ('01-wide-light-main', 'light', '1080x720', 'main'),
        ('02-wide-dark-main', 'dark', '1080x720', 'main'),
        ('03-narrow-bottom-view', 'light', '360x280', 'view'),
        ('04-narrow-main', 'dark', '360x280', 'main'),
        ('05-edge-cascade', 'dark', '1080x720', 'cascade'),
        ('06-reduced-motion', 'light', '360x280', 'view'),
    )
    for name, theme, size, surface in scenes:
        directory = output / name
        directory.mkdir(parents=True)
        off = name.startswith('06-')
        with app(name, folder, theme, size, DFM_TEST_STRIP=directory,
                 DFM_TEST_ANIMATIONS='off' if off else '', DFM_TEST_SHELL_MENU='fixture') as a:
            s, baseline = a.picture()
            if surface == 'cascade':
                # The child has room on the left of the right-clamped item menu.
                a.rclick(*a.cell_xy(s['names'].index('Projects')))
                s = a.snap()
                point = midpoint(next(r['r'] for r in s['cascades'][0]['rows'] if r['label'] == 'AI'))
                action = lambda: a.press(point)
            else:
                point = view_button(s) if surface == 'view' else midpoint(s['menu_button'])
                action = lambda: a.press(point)
            (directory / 'arm').touch()
            opening(a, action)
            time.sleep(.30)
            _, final = a.picture()
            first = directory / 'strip-00.png'
            collect(first.exists, f'{name}: first frame was not saved')
            with Image.open(first) as image:
                difference = ImageChops.difference(image.convert('RGB'), final).getbbox()
            assert bool(difference) != off, f'{name}: first-versus-settled pixels did not match motion policy'
            if name == '02-wide-dark-main':
                # Arm a fresh close-only capture, so the first PNG after this click is the action's own frame.
                current = sorted(directory.glob('strip-*.png'))
                s = a.snap()
                icons = max((r for r in s['menu_rows'] if 0 < r[1] < s['kb_item'][1]), key=lambda r: r[1])
                expect = center_rgb(s, baseline, 'Projects')
                px = tuple(round(v * s['chrome']['scale']) for v in icon_center(s, 'Projects'))
                a.press(midpoint(icons))
                close_files = collect(lambda: [p for p in sorted(directory.glob('strip-*.png')) if p not in current],
                                      'Show App Icons close frame missing')
                assert not a.snap()['popups']
                with Image.open(close_files[0]) as image:
                    assert image.convert('RGB').getpixel(px) == expect, 'Closed menu still covers the folder icon'
            else:
                a.key(27)
        frames = sorted(directory.glob('strip-*.png'))
        assert len(frames) >= (2 if off else 3), (name, len(frames))
        image = output / f'{name}.png'
        montage(directory, image, scale=1)
        digest = hashlib.sha256(image.read_bytes()).hexdigest()
        (output / f'{name}.sha256').write_text(f'{digest}  {image.name}\n')


def inside(args):
    base.init_idle_text_services()
    folder = base.WORK / 'fixture'
    folder.mkdir(exist_ok=True)
    (folder / 'Projects').mkdir(exist_ok=True)
    (folder / 'copy.txt').write_text('Copy and conflict fixture', encoding='utf-8')
    context_and_view(folder)
    with app('sibling-cascade', folder, DFM_TEST_SHELL_MENU='sibling-return') as a:
        sibling_swap(a, a.cell_xy(0))
    if not args.slice_a:
        jobs_and_dialogs(folder)
    if args.strips:
        capture_strips(folder, args.strips)
    print('UI motion smoke passed', flush=True)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--strips', type=lambda path: Path(path).resolve())
    parser.add_argument('--slice-a', action='store_true')
    parser.add_argument('--inside', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()
    for path in (base.WORK, base.WORK / 'tmp', base.WORK / 'appdata'):
        path.mkdir(parents=True, exist_ok=True)
    base.set_test_temp()
    if args.inside:
        return inside(args)
    gaming = r'C:\Users\Omid\.agents\tools\gaming.py'
    subprocess.run([sys.executable, gaming, 'check'], check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (base.WORK / 'ui-motion.out').open('wb') as out, (base.WORK / 'ui-motion.err').open('wb') as err:
        process = popen([sys.executable, '-B', str(Path(__file__).resolve()), '--inside', *sys.argv[1:]],
                        base.ROOT, dict(os.environ), b'', out, err)
        try:
            return process.wait(timeout=180)
        finally:
            process.close()


if __name__ == '__main__':
    sys.exit(main())

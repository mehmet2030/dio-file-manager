"""Win32 overlay entrance tests on a private desktop.

DFM_EXE and DFM_USE_WORK select the executable and scratch folder.
Use --strips DIR to save six whole-window motion strips.
Use --slice-a to exercise the surfaces available before Slice B is integrated.
"""
import argparse
from contextlib import contextmanager, nullcontext
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import struct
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


def wait_state(a, predicate, message, timeout=4):
    def check():
        state = a.snap()
        return state if predicate(state) else None
    return collect(check, message, timeout)


def opening(a, action):
    mark = a.frame_log()[-1][0]
    action()
    return collect(lambda: next((row for row in a.frame_log() if row[0] > mark and row[2]), None),
                   f'{a.name}: entrance was not recorded')


def click_first(a, trigger, point, verify):
    a.msg(0x801B, 0, a.point(*point))  # WM_DFM_TEST_FIRST_CLICK
    first = opening(a, trigger)
    assert f'I {first[0]}' in a.base.with_suffix('.frames').read_text().splitlines(), (
        f'{a.name}: click missed first presented layout')
    acted = wait_state(a, verify, f'{a.name}: click at settled point {point} did not act')
    return first, acted


def modified_key(a, key, mods):
    a.keys(mods)
    a.tap(key)
    a.msg(0)


def quiet(a, measure_cpu=False):
    from watch_smoke import cpu_seconds

    time.sleep(.85)  # let startup notifications and the entrance settle
    before = a.frame_log()[-1][0]
    if not measure_cpu:
        time.sleep(.4)
        assert a.frame_log()[-1][0] == before, f'{a.name}: settled overlay still draws frames'
        return

    # A 15.625 ms Windows CPU tick is about 0.078% in a 20 s window.
    samples = []
    for _ in range(3):
        cpu_before = cpu_seconds(a.proc.pid)
        started = time.monotonic()
        time.sleep(20)
        cpu_used = cpu_seconds(a.proc.pid) - cpu_before
        samples.append(100 * cpu_used / (time.monotonic() - started))
        assert a.frame_log()[-1][0] == before, f'{a.name}: settled overlay still draws frames'
    mean, peak = sum(samples) / len(samples), max(samples)
    print(f'{a.name}: zero extra frames in each window, idle CPU '
          f'{", ".join(f"{cpu:.6f}%" for cpu in samples)}, mean {mean:.6f}%, peak {peak:.6f}%',
          flush=True)
    assert mean < .10 and peak <= .21, (a.name, samples, mean, peak)


def view_button(s):
    bar = [r for r in s['chrome']['nodrag'] if r[1] > s['vh'] - 46 and r[2] <= 72]
    assert len(bar) == 3, bar
    return midpoint(max(bar))


def main_menu(folder):
    with app('main-open', folder, size='1280x800') as a:
        trigger = midpoint(a.snap()['menu_button'])
        a.click(*trigger)
        s = wait_state(a, lambda s: s['popups'] and s['menu_rows'][0][3], 'Main Menu missing')
        x, y, w, h = s['menu_rows'][0]
        a.key(27)
        click_first(a, lambda: a.press(trigger), (x + w / 2, y + h - 1), lambda s: not s['popups'])
        opening(a, lambda: a.press(trigger))
        s = a.snap()
        assert s['popups'] == 1
        # The trigger's CUI tooltip has its own hover timer, including on main.
        a.msg(0x200, 0, a.point(s['vw'] / 2, s['vh'] - 72))
        quiet(a, measure_cpu=True)
        assert a.snap()['popups'] == 1
        opening(a, lambda: a.tap(27))
        assert not a.snap()['popups']
        quiet(a, measure_cpu=True)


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

    settings = base.WORK / 'appdata' / 'dio-file-manager' / 'view.txt'
    settings.parent.mkdir(parents=True, exist_ok=True)
    settings.write_text('view-v2 3 3 240\nsort 1 0\n', encoding='utf-8')
    with app('narrow-view', folder, size='360x280') as a:
        assert a.snap()['sort_key'] == 1, 'Name must change the current Size sort'
        trigger = view_button(a.snap())
        a.click(*trigger)
        s = a.snap()
        assert len(s['menu_rows']) == 6, s['menu_rows']
        x, y, w, h = s['menu_rows'][0]
        clip = s['menu_scroll']
        edge = max(y, clip[1])
        assert edge + 1 < min(y + h, clip[1] + clip[3]), (s['menu_rows'][0], clip)
        point = (x + w / 2, edge + 1)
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
    x, y, w, h = rows[0]['r']
    click_first(a, lambda: a.press((x + w / 2, y + h - 1)), midpoint(rows[1]['r']),
                lambda s: len(s['cascades']) == 3 and s['cascades'][2]['rows'][0]['label'] == 'B loaded')


def jobs_and_dialogs(folder):
    target = folder / 'target'
    target.mkdir(exist_ok=True)
    with app('jobs', folder, DFM_TEST_COPY_DELAY_MS=400) as a, preserved_clipboard(a.hwnd):
        index = a.snap()['names'].index('copy.txt')
        a.cell(index)
        a.key(46, (16,))
        cancel = midpoint(wait_state(a, lambda s: s['act'] & 4 and s['action_rects'][5][3],
                                     'Permanent Delete dialog missing')['action_rects'][5])
        a.key(27)
        a.keys((16,))
        click_first(a, lambda: a.tap(46), cancel, lambda s: not (s['act'] & 4))
        a.keys(())
        assert (folder / 'copy.txt').is_file(), 'Cancel deleted the fixture'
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
    from PIL import Image, ImageChops, ImageDraw
    from app_icons_smoke import center_rgb, icon_center
    import ghost_smoke

    def metadata(path, **extra):
        with Image.open(path) as image:
            image.verify()
        with Image.open(path) as image:
            w, h = image.size
        return dict(path=path.relative_to(output).as_posix(), width=w, height=h,
                    timestamp=datetime.fromtimestamp(path.stat().st_mtime, timezone.utc).isoformat(),
                    sha256=hashlib.sha256(path.read_bytes()).hexdigest(), **extra)

    def capture(tag, group, theme, size, prepare, close=None, reduced=False, sample_ms=(40, 80), **env):
        directory = output / tag
        directory.mkdir(parents=True)
        raw_dir = base.WORK / f'{tag}-frames'
        raw_dir.mkdir()
        with app(tag, folder, theme, size, DFM_TEST_STRIP=raw_dir, DFM_TEST_STRIP_RAW='1',
                 DFM_TEST_ANIMATIONS='off' if reduced else '', **env) as a:
            with preserved_clipboard(a.hwnd) if tag == 'file-operations' else nullcontext():
                action, ready = prepare(a)
                (raw_dir / 'arm').touch()
                first = opening(a, action)
                # Run each entrance at production speed. Compare reduced motion at 160 ms.
                time.sleep(.16)
                s, settled = a.picture()
                assert ready(s), (tag, 'surface missing after entrance')
                settled_path = directory / 'settled.png'
                settled.save(settled_path)
                settled_frame = a.frame_log()[-1]
                raw = captures(a, raw_dir, directory)
                assert len(raw) >= (1 if reduced else 3), (tag, len(raw))
                first_path, first_frame = raw[0]
                assert first_frame == first[0], (tag, 'capture missed first presented frame')
                with Image.open(first_path) as image:
                    changed = ImageChops.difference(image.convert('RGB'), settled).getbbox()
                assert bool(changed) != reduced, (tag, 'first-versus-settled pixels')
                frames = {n: t for n, t, _ in a.frame_log()}
                selected = [(first_path, first_frame, 'Frame 1')]
                if not reduced:
                    pairs = [(p, q) for i, p in enumerate(raw[1:]) for q in raw[i + 2:]]
                    def timing_error(pair):
                        return sum(abs((frames[n] - first[1]) * 1000 - goal)
                                   for (_, n), goal in zip(pair, sample_ms))
                    selected.extend((p, n, 'During entry') for p, n in min(pairs, key=timing_error))
                selected.append((settled_path, settled_frame[0], '160 ms' if reduced else 'Settled'))
                if close:
                    finish = close(a, s)
                    cleared, frame = collect(lambda: captures(a, raw_dir, directory)[len(raw):],
                                             f'{tag}: close frame missing')[0]
                    finish(cleared)
                    selected.append((cleared, frame, 'Close + 1 frame'))
                frames = {n: t for n, t, _ in a.frame_log()}

                def frame_info(path, n, label):
                    info = metadata(path, label=label, frame=n, time_seconds=frames[n],
                                    elapsed_ms=round((frames[n] - first[1]) * 1000, 1))
                    expected = tuple(round(int(v) * s['chrome']['scale']) for v in size.split('x'))
                    assert (info['width'], info['height']) == expected, (tag, info, expected)
                    return info

                images = [frame_info(*frame) for frame in selected]
                used = {p for p, _, _ in selected}
                extra = [frame_info(p, n, 'Captured') for p, n in captures(a, raw_dir, directory) if p not in used]
                group.append(dict(scene=tag, theme=theme, frames=images, extra_captures=extra))
                stamp = s['build_version'].split()[-1]
                assert stamp == '+' + commit[:7], (tag, stamp, commit)
                print(f'{tag}: {[frame["elapsed_ms"] for frame in images]} ms', flush=True)

    def captures(a, raw_dir, directory):
        found = []
        for line in a.base.with_suffix('.frames').read_text().splitlines():
            parts = line.split()
            if len(parts) != 3 or parts[0] != 'P':
                continue
            name = f'strip-{int(parts[2]):02d}'
            raw, png = raw_dir / f'{name}.rgba', directory / f'{name}.png'
            if not png.exists():
                data = raw.read_bytes()
                w, h = struct.unpack_from('<ii', data)
                assert w > 0 and h > 0 and len(data) == 8 + w * h * 4, raw
                Image.frombytes('RGBA', (w, h), data[8:]).save(png)
                captured = raw.stat().st_mtime_ns
                os.utime(png, ns=(captured, captured))
            found.append((png, int(parts[1])))
        return found

    def menu(a):
        s, image = a.picture()
        baseline['state'], baseline['image'] = s, image
        return lambda: a.press(midpoint(s['menu_button'])), lambda s: s['popups'] == 1

    def close_menu(a, s):
        icons = max((r for r in s['menu_rows'] if 0 < r[1] < s['kb_item'][1]), key=lambda r: r[1])
        before, image = baseline['state'], baseline['image']
        x, y, w, h = s['menu_scroll']
        name, px = next((name, (cx, cy)) for name in before['names'] if name.startswith('Folder ')
                        for cx, cy in [icon_center(before, name)] if x < cx < x + w and y < cy < y + h)
        point = tuple(round(v * s['chrome']['scale']) for v in px)
        expected = center_rgb(before, image, name)
        _, opened = a.picture()
        assert opened.getpixel(point) != expected, 'Folder RGB probe lies outside the visible menu'
        a.press(midpoint(icons))

        def compare(path):
            with Image.open(path) as image:
                assert image.convert('RGB').getpixel(point) == expected, 'Closed menu covers folder RGB'
            state = a.snap()
            assert not state['popups'] and not state['file_icons'], 'Show App Icons did not close and toggle'
            print(f'Show App Icons: {name} RGB {expected} at {point} on {path.name}', flush=True)
        return compare

    def view(a):
        s = a.snap()
        point = view_button(s) if s['narrow'] else a.header_icon(0)
        return lambda: a.press(point), lambda s: s['popups'] == 1

    def sidebar(a):
        r = min(r for r in a.snap()['chrome']['nodrag'] if r[1] < 46)
        return lambda: a.press(midpoint(r)), lambda s: s['overlay']

    def context(a):
        s = a.snap()
        point = (s['vw'] - 35, s['vh'] - 220)
        return lambda: a.press(point, right=True), lambda s: len(s['cascades']) == 1

    def cascade_action(a, label, left=False):
        from shellmenu_smoke import highlight

        a.rclick(*a.cell_xy(a.snap()['cols'] - 1 if left else 0))
        highlight(a, label)
        return lambda: a.tap(39)

    def first_cascade(a, left=False):
        action = cascade_action(a, 'AI', left)

        def ready(s):
            levels = s['cascades']
            if len(levels) != 2:
                return False
            assert (levels[1]['rect'][0] < levels[0]['rect'][0]) == left, levels
            return True
        return action, ready

    def sibling_switch(a):
        cascade_action(a, 'More Options')()
        s = wait_state(a, lambda s: len(s['cascades']) == 2 and s['cascades'][1]['rows'][0]['label'] == 'A',
                       'Shell cascade did not load')
        rows = s['cascades'][1]['rows']
        a.click(*midpoint(rows[0]['r']))
        wait_state(a, lambda s: len(s['cascades']) == 3, 'First sibling did not open')
        time.sleep(.10)
        return lambda: a.press(midpoint(rows[1]['r'])), lambda s: (
            len(s['cascades']) == 3 and s['cascades'][2]['rows'][0]['label'] == 'B loaded')

    def job(a):
        target = folder / 'target'
        target.mkdir(exist_ok=True)
        a.cell(a.snap()['names'].index('larger-copy.txt'))
        a.key(ord('C'), (17,))
        a.path(target)
        a.key(ord('V'), (17,))
        s = wait_state(a, lambda s: s['jobs'] and s['job_button'][3], 'File Operations button missing')
        return lambda: a.press(midpoint(s['job_button'])), lambda s: s['job_pop']

    def key(a, code, ready, selected=False, mods=()):
        if selected:
            a.cell(a.snap()['names'].index('copy.txt'))
        return lambda: modified_key(a, code, mods), ready

    def close_with(a, point, ready):
        a.press(midpoint(point))
        return lambda _: wait_state(a, ready, 'Surface stayed open on close')

    def why(a):
        names = a.snap()['names']
        a.cell(names.index('copy.txt'))
        a.key(0x71)  # Explicit Rename loads the saved agent choice before passive offers.
        a.key(27)
        a.cell(names.index('cache-x'))
        wait_state(a, lambda s: s['ghost']['why']['state'] == 1, 'Why offer did not appear', timeout=8)
        time.sleep(.14)  # let the offer settle before arming for the answer
        a.keys((16,))
        return lambda: a.tap(0xBF), lambda s: s['ghost']['why']['state'] == 3

    commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=base.ROOT, text=True,
                                     creationflags=subprocess.CREATE_NO_WINDOW).strip()
    baseline = {}
    groups = [[] for _ in range(6)]
    dark, light, wide = 'dark', 'light', '1280x800'
    capture('main-menu', groups[0], dark, wide, menu, close_menu)
    capture('top-view-options', groups[0], dark, wide, view)
    capture('bottom-view-options', groups[1], light, '360x280', view)
    capture('narrow-sidebar-sheet', groups[1], light, '390x700', sidebar, sample_ms=(50, 100))
    capture('right-click', groups[2], dark, wide, context)
    shell = dict(DFM_TEST_SHELL_MENU='sibling-return')
    capture('cascade', groups[2], dark, wide, first_cascade)
    capture('sibling-switch', groups[2], dark, wide, sibling_switch, **shell)
    capture('edge-flip', groups[2], light, '360x280', lambda a: first_cascade(a, left=True))
    with (folder / 'larger-copy.txt').open('wb') as file:
        file.truncate(32 * 1024 * 1024)
    capture('file-operations', groups[3], light, wide, job, DFM_TEST_COPY_DELAY_MS=500)

    def delete(a):
        return key(a, 46, lambda s: s['act'] & 4, True, (16,))

    capture('delete', groups[3], dark, wide, delete,
            lambda a, s: close_with(a, s['action_rects'][5], lambda s: not (s['act'] & 4)))
    capture('f2-rename', groups[4], dark, wide, lambda a: key(a, 0x71, lambda s: s['act'] & 1, True))
    capture('ctrl-f-search', groups[4], dark, wide, lambda a: key(a, ord('F'), lambda s: s['search'], mods=(17,)))
    ghost_smoke.set_mode('why-safe')
    ghost_smoke.choose()
    (folder / 'cache-x').mkdir(exist_ok=True)
    capture('why-card', groups[4], dark, wide, why,
            DFM_TEST_AGENT=f'python -I "{ghost_smoke.STUB}"', DFM_TEST_NO_AGENTS='1',
            DFM_STUB_MODE=ghost_smoke.MODE, DFM_STUB_PID=ghost_smoke.PID)
    for tag, prepare in (('menu', menu), ('view', view), ('context', context),
                         ('cascade', first_cascade), ('delete', delete)):
        capture(f'reduced-{tag}', groups[5], dark, wide, prepare, reduced=True)

    strips = []
    for index, group in enumerate(groups, 1):
        gap, label_h = 8, 24
        ws = [sum(frame['width'] + gap for frame in scene['frames']) + gap for scene in group]
        hs = [max(frame['height'] for frame in scene['frames']) + label_h + gap for scene in group]
        sheet = Image.new('RGB', (max(ws), sum(hs) + gap), (37, 39, 43))
        draw = ImageDraw.Draw(sheet)
        y = gap
        for scene, h in zip(group, hs):
            x = gap
            for frame in scene['frames']:
                with Image.open(output / frame['path']) as image:
                    sheet.paste(image, (x, y + label_h))
                draw.text((x, y + 3), f"{scene['scene']}  |  {frame['label']}  |  {frame['elapsed_ms']:.1f} ms",
                          fill=(242, 243, 246))
                x += frame['width'] + gap
            y += h
        path = output / f'strip-{index}.png'
        sheet.save(path)
        strips.append(metadata(path, scenes=group))
    manifest = dict(commit=commit, exe_sha256=hashlib.sha256(base.EXE.read_bytes()).hexdigest(), strips=strips)
    (output / 'strips-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print(f'{len(strips)} whole-window strips verified', flush=True)


def inside(args):
    base.init_idle_text_services()
    folder = base.WORK / 'fixture'
    folder.mkdir(exist_ok=True)
    os.environ.setdefault('DFM_TEST_FRESH_ONLY', str(folder))
    (folder / 'Projects').mkdir(exist_ok=True)
    (folder / 'copy.txt').write_text('Copy and conflict fixture', encoding='utf-8')
    if args.strips:
        for n in range(18):
            (folder / f'Folder {n + 1:02}').mkdir(exist_ok=True)
        capture_strips(folder, args.strips)
        return 0
    context_and_view(folder)
    main_menu(folder)
    with app('sibling-cascade', folder, DFM_TEST_SHELL_MENU='sibling-return') as a:
        sibling_swap(a, a.cell_xy(0))
    if not args.slice_a:
        jobs_and_dialogs(folder)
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

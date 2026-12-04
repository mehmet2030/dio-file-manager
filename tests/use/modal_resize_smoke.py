"""Regression for the resize timer while Win32's system menu owns dispatch.

The test replays sizing notifications and changes the client width by one pixel
at a time. Windows delivers the resulting size messages. Its real border-drag
loop can move the shared pointer even on the hidden desktop, so that loop needs
a physical drag to verify. See test_pointer_safe.py.
"""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks/modal_resize'))
os.environ.setdefault('CUI_RENDERER', 'software')
import input_smoke as base
from motion_smoke import frames, grid_xy

U = base.U
WORK = base.WORK
WM_SYSCOMMAND, SC_KEYMENU = 0x112, 0xF100
WM_ENTERSIZEMOVE, WM_EXITSIZEMOVE = 0x231, 0x232
WM_CANCELMODE = 0x1F
GUI_INMOVESIZE, GUI_INMENUMODE = 0x0002, 0x0004
SWP_KEEP_POSITION = 0x001E  # NOMOVE | NOZORDER | NOREDRAW | NOACTIVATE
CAPTURES = Path(os.environ.get('DFM_MODAL_CAPTURES', WORK / 'captures'))


class GuiThreadInfo(C.Structure):
    _fields_ = [('size', W.DWORD), ('flags', W.DWORD),
                ('windows', W.HWND * 6), ('caret', W.RECT)]


U.GetGUIThreadInfo.argtypes = [W.DWORD, C.POINTER(GuiThreadInfo)]
U.GetGUIThreadInfo.restype = W.BOOL


def in_menu_loop(a):
    info = GuiThreadInfo(size=C.sizeof(GuiThreadInfo))
    assert U.GetGUIThreadInfo(a.tid, C.byref(info)), C.WinError(C.get_last_error())
    assert not info.flags & GUI_INMOVESIZE, 'Unexpected native sizing loop'
    return bool(info.flags & GUI_INMENUMODE)


def wait_menu_loop(a, wanted):
    deadline = time.monotonic() + 2
    while in_menu_loop(a) != wanted:
        assert time.monotonic() < deadline, f'GUI_INMENUMODE did not become {wanted}'
        time.sleep(.01)


def post(a, message, value=0, param=0):
    assert U.PostMessageW(a.hwnd, message, value, param), C.WinError(C.get_last_error())


def client_width(a):
    rect = W.RECT()
    assert U.GetClientRect(a.hwnd, C.byref(rect))
    return rect.right


def resize_client(a, width):
    # Change width without moving the pointer or ending the nested loop.
    rect = W.RECT()
    assert U.GetWindowRect(a.hwnd, C.byref(rect))
    outer = rect.right - rect.left + width - client_width(a)
    assert U.SetWindowPos(a.hwnd, None, 0, 0, outer, rect.bottom - rect.top, SWP_KEEP_POSITION)
    assert client_width(a) == width


def idle(a, expected_modal, label):
    assert in_menu_loop(a) == expected_modal
    start = len(frames(a))
    time.sleep(1.2)
    assert in_menu_loop(a) == expected_modal
    extra = len(frames(a)) - start
    assert extra == 0, f'{label}: {extra} extra frames over 1.2 s'
    return extra


def settled(row, initial, width, cols, narrow=False):
    assert row['cols'] == cols and row['glide'] == 0 and row['idx'] >= 0, row
    content = width - (0 if narrow else initial['sidebar_w'])
    expected = grid_xy(row['idx'], dict(content_w=content, cols=cols, cell_h=initial['cell_h']))
    assert max(abs(row['x'] - expected[0]), abs(row['y'] - expected[1])) <= .011, (row, expected)
    return dict(probe=row['idx'], xy=[row['x'], row['y']], columns=cols)


def glide(rows):
    start = next((i for i, row in enumerate(rows) if row['glide']), None)
    assert start is not None, 'No glide frame during sizing'
    end = next((i for i in range(start + 1, len(rows)) if not rows[i]['glide']), None)
    assert end is not None, 'Glide did not settle with the sizing loop held'
    intermediate = end - start - 1
    elapsed = (rows[end]['t'] - rows[start]['t']) * 1000
    assert intermediate >= 4 and elapsed <= 300, (intermediate, elapsed)
    assert not any(row['glide'] for row in rows[end:]), 'Glide restarted during the hold'
    return dict(intermediate_frames=intermediate, settle_ms=round(elapsed, 1))


def save_glide_strip(a, strip_dir, rows):
    from PIL import Image

    frames_in_hold = {row['n'] for row in rows if row['glide']}
    paths = []
    CAPTURES.mkdir(parents=True, exist_ok=True)
    for line in a.base.with_suffix('.frames').read_text(encoding='utf-8').splitlines():
        parts = line.split()
        if parts[0] != 'P' or int(parts[1]) not in frames_in_hold:
            continue
        data = (strip_dir / f'strip-{int(parts[2]):02d}.rgba').read_bytes()
        width, height = struct.unpack_from('<ii', data)
        path = CAPTURES / f'modal-replay-frame-{int(parts[1]):04d}.png'
        Image.frombytes('RGBA', (width, height), data[8:]).convert('RGB').save(path)
        paths.append(str(path))
    assert len(paths) >= 3, 'Expected a frame strip from the held size replay'
    return paths


def check(a, animated, strip_dir):
    scale = U.GetDpiForWindow(a.hwnd) / 96
    wide = round(948 * scale)
    resize_client(a, wide)
    initial = a.snap()
    assert initial['cols'] == 6 and initial['count'] == 200 and initial['docked'], initial
    time.sleep(.4)

    post(a, WM_SYSCOMMAND, SC_KEYMENU, ord(' '))
    wait_menu_loop(a, True)
    a.msg(WM_ENTERSIZEMOVE)
    time.sleep(.4)
    if animated:
        (strip_dir / 'arm').touch()
    before_px = client_width(a)
    for after_px in range(before_px - 1, round(940 * scale) - 1, -1):
        assert in_menu_loop(a)
        mark = len(frames(a))
        resize_client(a, after_px)
        # This is the frame drawn by the app's normal size handler, with no snapshot request.
        first = frames(a)[mark]
        if first['cols'] == 5:
            break
        assert first['cols'] == 6, first
        before_px = after_px
    else:
        raise AssertionError('No one-pixel step crossed the grid column threshold')
    width = after_px / scale
    assert in_menu_loop(a)
    # No input, invalidation, or app state request until the glide has settled and gone idle.
    time.sleep(.4)
    assert in_menu_loop(a) and client_width(a) == after_px
    rows = frames(a)[mark:]
    assert all(row['cols'] == 5 for row in rows), rows
    if animated:
        result = glide(rows)
        first_settled = next(row for row in rows if not row['glide'])
    else:
        assert not any(row['glide'] for row in frames(a)[mark:]), rows
        result = dict(resize_frames=len(rows))
        first_settled = rows[0]
    result.update(settled(first_settled, initial, width, 5))
    label = 'grid' if animated else 'reduced motion'
    result.update(idle_frames=idle(a, True, label), width_step_px=[before_px, after_px])
    if animated:
        result['captures'] = save_glide_strip(a, strip_dir, rows)
    print(json.dumps({label: result}), flush=True)

    if animated:
        # One WM_PAINT draws once and asks CUI to redraw once more.
        mark = len(frames(a))
        assert U.InvalidateRect(a.hwnd, None, False)
        time.sleep(.4)
        paint_frames = len(frames(a)) - mark
        assert paint_frames == 2, f'Single invalidation drew {paint_frames} frames'
        print(json.dumps(dict(paint_frames=paint_frames, paint_idle_frames=idle(a, True, 'paint'))), flush=True)

        resize_client(a, round(688 * scale))
        time.sleep(.4)
        mark = len(frames(a))
        for width_px in range(client_width(a) - 1, round(683 * scale) - 2, -1):
            assert in_menu_loop(a)
            resize_client(a, width_px)
            if width_px / scale < 683:
                break
            time.sleep(.05)
        width = client_width(a) / scale
        assert width < 683
        time.sleep(.4)
        assert in_menu_loop(a) and client_width(a) / scale == width
        rows = frames(a)[mark:]
        sidebar = [tuple(map(float, line.split()))
                   for line in Path(str(a.base) + '.sidebar').read_text(encoding='utf-8').splitlines()]
        assert len(sidebar) >= 5 and all(row[2] == 1 for row in sidebar[:-1]), sidebar
        assert sidebar[-1][1:] == (0, 0), sidebar[-1]
        assert all(left[1] >= right[1] for left, right in zip(sidebar, sidebar[1:])), sidebar
        assert (sidebar[-1][0] - sidebar[0][0]) <= .3, sidebar
        assert len({row['cols'] for row in rows}) > 1, 'Sidebar slide never changed the grid columns'
        assert any(row['t'] >= sidebar[-1][0] and row['glide'] for row in rows), 'No grid glide after the sidebar settled'
        result = settled(rows[-1], initial, width, 5, narrow=True)
        result.update(glide(rows), sidebar_frames=len(sidebar), sidebar_width=sidebar[0][1],
                      sidebar_ms=round((sidebar[-1][0] - sidebar[0][0]) * 1000, 1),
                      idle_frames=idle(a, True, 'sidebar'))
        print(json.dumps({'sidebar crawl': result}), flush=True)

    a.msg(WM_EXITSIZEMOVE)
    post(a, WM_CANCELMODE)
    wait_menu_loop(a, False)
    time.sleep(.4)
    print(json.dumps(dict(case=label, after_exit_idle_frames=idle(a, False, 'after exit'))), flush=True)


def check_caret(a):
    a.key(ord('L'), (17,))
    a.until('Address bar did not take the keyboard', lambda: a.snap()['typing'])
    post(a, WM_SYSCOMMAND, SC_KEYMENU, ord(' '))
    wait_menu_loop(a, True)
    a.msg(WM_ENTERSIZEMOVE)
    resize_client(a, client_width(a) - 3)
    time.sleep(.4)
    start = len(frames(a))
    time.sleep(2.1)
    held = len(frames(a)) - start
    assert in_menu_loop(a)

    a.msg(WM_EXITSIZEMOVE)
    post(a, WM_CANCELMODE)
    wait_menu_loop(a, False)
    time.sleep(.4)
    start = len(frames(a))
    time.sleep(2.1)
    after_exit = len(frames(a)) - start
    print(json.dumps(dict(caret_hold_frames=held, caret_after_exit_frames=after_exit)), flush=True)
    assert a.snap()['typing'], 'Address bar lost focus during the resize replay'
    assert 2 <= held <= 12 and 2 <= after_exit <= 12, f'Caret over 2.1 s: {held} frames held, {after_exit} after exit'


def inside():
    assert base.desktop(base.K.GetCurrentThreadId()).startswith('correct-hidden-')
    fixture = WORK / 'fixture'
    fixture.mkdir(exist_ok=True)
    for i in range(200):
        if i < 12:
            (fixture / f'Folder {i:02}').mkdir(exist_ok=True)
        else:
            (fixture / f'file-{i:03}.txt').touch(exist_ok=True)
    strip_dir = WORK / 'raw-strips'
    strip_dir.mkdir(exist_ok=True)
    arm = strip_dir / 'arm'
    arm.unlink(missing_ok=True)
    os.environ.update(DFM_TEST_STRIP=str(strip_dir), DFM_TEST_STRIP_RAW='1')
    for name, mode in [('animated', ''), ('reduced', 'off')]:
        os.environ['DFM_TEST_ANIMATIONS'] = mode
        a = base.App(name, fixture, extra=('--size', '948x720'))
        try:
            check(a, animated=not mode, strip_dir=strip_dir)
            if not mode:
                check_caret(a)
        finally:
            if a.proc.poll() is None and in_menu_loop(a):
                a.msg(WM_EXITSIZEMOVE)
                post(a, WM_CANCELMODE)
                wait_menu_loop(a, False)
            a.close(asynchronous=True)
        assert a.proc.returncode == 0, f'{name} shutdown returned {a.proc.returncode}'
    return 0


def main():
    (WORK / 'tmp').mkdir(parents=True, exist_ok=True)
    base.set_test_temp()
    if '--inside' in sys.argv:
        return inside()
    game = subprocess.run([sys.executable, r'C:\Users\Omid\.agents\tools\gaming.py', 'check'],
                          creationflags=subprocess.CREATE_NO_WINDOW)
    if game.returncode:
        return game.returncode
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    stdout, stderr = WORK / 'modal.out', WORK / 'modal.err'
    with stdout.open('wb') as out, stderr.open('wb') as err:
        run = popen([sys.executable, '-B', str(Path(__file__).resolve()), '--inside'],
                    ROOT, dict(os.environ), b'', out, err)
        try:
            result = run.wait(timeout=45)
        finally:
            run.close()
    print(stdout.read_text(encoding='utf-8'), end='')
    print(stderr.read_text(encoding='utf-8'), end='', file=sys.stderr)
    return result


if __name__ == '__main__':
    raise SystemExit(main())

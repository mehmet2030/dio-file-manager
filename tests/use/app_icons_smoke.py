"""Windows file icons, thumbnails, persistence, and whole-window captures on a private desktop."""
import ctypes as C
from ctypes import wintypes as W
from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time
import uuid
import zipfile

from PIL import Image, ImageChops, ImageDraw, ImageFont

import input_smoke as base
from folderview_hidden_smoke import set_hidden_attr
from watch_smoke import cpu_seconds, frames

WORK = base.WORK
FIXTURE = WORK / 'icons'
CAPTURES = Path(os.environ.get('DFM_ICON_CAPTURES', WORK / 'captures'))
ZIP, HIDDEN = 'Archive.zip', '.secret.zip'
HIGH, LOW, BLUE = 'Dio File Manager.exe', 'Ember.ico', 'Azure.ico'
LINK, PHOTO, UNKNOWN = 'Link to missing file.lnk', 'Gallery.png', 'Notes.dfmnoassoc'
LEGACY = 'Legacy.exe'
RED_RGB, BLUE_RGB, PHOTO_RGB = (242, 48, 62), (25, 167, 229), (19, 183, 118)
EDGE = (16, 16, 32, 64, 96, 144)
GAMING = Path.home() / '.agents/tools/gaming.py'


def command(*args, **kwargs):
    return subprocess.run(args, check=True, creationflags=subprocess.CREATE_NO_WINDOW, **kwargs)


def make_fixture():
    (FIXTURE / 'Projects').mkdir(parents=True, exist_ok=True)
    (FIXTURE / '.config').mkdir(exist_ok=True)
    with zipfile.ZipFile(FIXTURE / ZIP, 'w') as archive:
        archive.writestr('readme.txt', 'App icon smoke fixture')
    if not (FIXTURE / HIDDEN).exists():
        shutil.copyfile(FIXTURE / ZIP, FIXTURE / HIDDEN)
        set_hidden_attr(FIXTURE / HIDDEN)
    for name in ('Backup.rar', 'Clip.mkv', 'Manual.pdf', 'گزارش-پروژه-2026.pdf', UNKNOWN):
        (FIXTURE / name).write_bytes(b'Icon fixture')
    shutil.copyfile(base.EXE, FIXTURE / HIGH)
    for name, size, color in ((LOW, 32, RED_RGB), (BLUE, 256, BLUE_RGB)):
        icon = Image.new('RGBA', (size, size))
        inset = size // 8
        ImageDraw.Draw(icon).rounded_rectangle((inset, inset, size - inset - 1, size - inset - 1),
                                              radius=inset, fill=color)
        icon.save(FIXTURE / name, sizes=[(size, size)])
    make_legacy_exe()
    photo = Image.new('RGB', (160, 120), PHOTO_RGB)
    ImageDraw.Draw(photo).rectangle((0, 0, 159, 119), outline=(251, 180, 51), width=12)
    photo.save(FIXTURE / PHOTO)
    command('powershell', '-NoProfile', '-NonInteractive', '-Command',
            '$ErrorActionPreference = "Stop"\n'
            '$link = (New-Object -ComObject WScript.Shell).CreateShortcut($env:DFM_FIX_LINK)\n'
            '$link.TargetPath = $env:DFM_FIX_MISSING\n'
            '$link.IconLocation = "$env:DFM_FIX_BLUE,0"\n'
            '$link.Save()',
            env=dict(os.environ, DFM_FIX_LINK=str(FIXTURE / LINK),
                     DFM_FIX_MISSING=str(FIXTURE / 'target-does-not-exist.exe'),
                     DFM_FIX_BLUE=str(FIXTURE / BLUE)))
    assert not (FIXTURE / 'target-does-not-exist.exe').exists()


def api(dll, name, result, *args):
    fn = getattr(dll, name)
    fn.restype, fn.argtypes = result, args
    return fn


def make_legacy_exe():
    # Give a separate PE fixture one 32 px resource.
    path = FIXTURE / LEGACY
    shutil.copyfile(base.EXE, path)
    ico = (FIXTURE / LOW).read_bytes()
    w, h, colors, reserved, planes, depth, size, offset = struct.unpack_from('<BBBBHHII', ico, 6)
    group = struct.pack('<HHHBBBBHHIH', 0, 1, 1, w, h, colors, reserved, planes, depth, size, 1)
    begin = api(base.K, 'BeginUpdateResourceW', W.HANDLE, W.LPCWSTR, W.BOOL)
    update = api(base.K, 'UpdateResourceW', W.BOOL, W.HANDLE, C.c_void_p, C.c_void_p,
                 W.WORD, C.c_void_p, W.DWORD)
    end = api(base.K, 'EndUpdateResourceW', W.BOOL, W.HANDLE, W.BOOL)
    handle = begin(str(path), True)
    assert handle
    try:
        assert update(handle, 3, 1, 0, ico[offset:offset + size], size)
        assert update(handle, 14, 1, 0, group, len(group))
    except BaseException:
        end(handle, True)
        raise
    assert end(handle, False)


class ShellFileInfo(C.Structure):
    _fields_ = [('icon', W.HICON), ('index', C.c_int), ('attrs', W.DWORD),
                ('display', W.WCHAR * 260), ('kind', W.WCHAR * 80)]


def icon_rgba(icon, edge):
    gdi = C.WinDLL('gdi32')
    dc = api(gdi, 'CreateCompatibleDC', W.HDC, W.HDC)(None)
    # BITMAPINFOHEADER for a top-down 32-bit DIB.
    dib = (C.c_int32 * 10)(40, edge, -edge, 32 << 16 | 1)
    bits = C.c_void_p()
    bmp = api(gdi, 'CreateDIBSection', W.HBITMAP, W.HDC, C.c_void_p, W.UINT,
              C.POINTER(C.c_void_p), W.HANDLE, W.DWORD)(dc, dib, 0, C.byref(bits), None, 0)
    select = api(gdi, 'SelectObject', W.HANDLE, W.HDC, W.HANDLE)
    old = select(dc, bmp)
    try:
        draw_icon = api(base.U, 'DrawIconEx', W.BOOL, W.HDC, C.c_int, C.c_int, W.HICON,
                        C.c_int, C.c_int, W.UINT, W.HBRUSH, W.UINT)
        renders = []
        for background in (0, 255):
            C.memset(bits, background, edge * edge * 4)
            assert draw_icon(dc, 0, 0, icon, edge, edge, 0, None, 3), 'DrawIconEx failed'
            gdi.GdiFlush()
            renders.append(Image.frombytes('RGB', (edge, edge),
                                           C.string_at(bits, edge * edge * 4), 'raw', 'BGRX'))
        black, white = renders
        alpha = ImageChops.invert(ImageChops.subtract(white.getchannel('G'), black.getchannel('G')))
        rgba = Image.new('RGBA', (edge, edge))
        rgba.putdata([(min(255, r * 255 // a), min(255, g * 255 // a), min(255, b * 255 // a), a)
                      if a else (0, 0, 0, 0) for (r, g, b), a in zip(black.getdata(), alpha.getdata())])
        return rgba
    finally:
        select(dc, old)
        api(gdi, 'DeleteObject', W.BOOL, W.HANDLE)(bmp)
        api(gdi, 'DeleteDC', W.BOOL, W.HDC)(dc)


def shell_icon(path, edge, overlay=True):
    shell = C.WinDLL('shell32')
    info = ShellFileInfo()
    query = api(shell, 'SHGetFileInfoW', C.c_size_t, W.LPCWSTR, W.DWORD,
                C.POINTER(ShellFileInfo), W.UINT, W.UINT)
    flags = 0x4000 | 0x100 | 0x40  # SYSICONINDEX | ICON | OVERLAYINDEX
    if path.suffix == '.lnk' and overlay:
        flags |= 0x8000  # LINKOVERLAY
    assert query(str(path), 0, C.byref(info), C.sizeof(info), flags), path
    destroy = api(base.U, 'DestroyIcon', W.BOOL, W.HICON)
    destroy(info.icon)
    image_list = C.c_void_p()
    iid = C.create_string_buffer(uuid.UUID('46eb5926-582e-4017-9fdf-e8998daa0950').bytes_le)
    tier = {16: 1, 32: 0, 48: 2, 256: 4}[edge]
    get_list = api(shell, 'SHGetImageList', C.c_long, C.c_int, C.c_void_p, C.POINTER(C.c_void_p))
    assert get_list(tier, iid, C.byref(image_list)) == 0, edge
    methods = C.cast(image_list, C.POINTER(C.POINTER(C.c_void_p))).contents
    release = C.WINFUNCTYPE(W.ULONG, C.c_void_p)(methods[2])
    get_icon = C.WINFUNCTYPE(C.c_long, C.c_void_p, C.c_int, W.UINT,
                            C.POINTER(W.HICON))(methods[10])
    handle = W.HICON()
    try:
        index = info.index & 0xFFFFFF
        mask = ((info.index >> 24) & 255) << 8 if overlay else 0
        assert get_icon(image_list, index, 1 | mask, C.byref(handle)) == 0, path
        return icon_rgba(handle, edge)
    finally:
        if handle:
            destroy(handle)
        release(image_list)


def reference_sheet(reference):
    font = ImageFont.truetype(str(Path(os.environ['WINDIR']) / 'Fonts/segoeui.ttf'), 18)
    image = Image.new('RGB', (1080, 720), '#f6f7fa')
    draw = ImageDraw.Draw(image)
    draw.text((34, 24), 'Windows Shell icons', font=font, fill='#192334')
    for col in range(2):
        x = 34 + col * 526
        for label, offset in (('File', 0), ('16 px', 344), ('Jumbo', 408)):
            draw.text((x + offset, 58), label, font=font, fill='#39485d')
    for index, (name, sizes) in enumerate(reference.items()):
        x, y = 34 + (index // 8) * 526, 93 + (index % 8) * 76
        draw.line((x, y, x + 485, y), fill='#d4dae5')
        draw.text((x, y + 34), name, font=font, fill='#192334')
        image.paste(sizes[16], (x + 356, y + 34), sizes[16])
        large = sizes[256].resize((64, 64), Image.Resampling.LANCZOS)
        image.paste(large, (x + 410, y + 10), large)
    image.save(CAPTURES / 'explorer-reference.png')


def icon_center(s, name):
    return icon_center_at(s, s['names'].index(name))


def icon_center_at(s, i):
    x, y, w, h = s['row']
    if s['zoom'] == 0:
        return x + 20, y + (i - s['first']) * 36 + 18
    if s['zoom'] == 1:
        rows = s['column_rows']
        return x + 36 + (i // rows - s['first']) * 240, y + (i % rows) * 32 + 16
    col, row = i % s['cols'], i // s['cols'] - s['first']
    cell_w = (w - 32) / s['cols']
    if s['zoom'] == 2:
        return x + 16 + col * cell_w + 28, y + row * h + h / 2
    return x + 16 + (col + .5) * cell_w, y + row * h + 10 + s['icon_px'] / 2


def screenshot(app):
    state = app.snap()
    with Image.open(str(app.base) + '.png') as image:
        return state, image.convert('RGB')


def set_client_size(app, size):
    client = W.RECT()
    assert base.U.GetClientRect(app.hwnd, C.byref(client))
    if (client.right, client.bottom) == size:
        return
    outer = W.RECT()
    assert base.U.GetWindowRect(app.hwnd, C.byref(outer))
    # SWP_NOSENDCHANGING avoids the monitor's size clamp on the private desktop.
    assert base.U.SetWindowPos(app.hwnd, None, 0, 0,
                               outer.right - outer.left + size[0] - client.right,
                               outer.bottom - outer.top + size[1] - client.bottom, 0x416)


def capture(app, label, size=(1080, 720)):
    state, image = screenshot(app)
    if image.size != size:
        set_client_size(app, size)
        state, image = screenshot(app)
    assert image.size == size, (label, image.size, size)
    assert state['popups'] == int('-menu' in label), label
    shutil.copyfile(str(app.base) + '.png', CAPTURES / (label + '.png'))
    return state, image


def icon_match(state, image, name, reference, fit, opacity=1):
    """Compare opaque reference pixels with the real rendered tile (allow subpixel raster alignment)."""
    scale = state['chrome']['scale']
    cx, cy = [v * scale for v in icon_center(state, name)]
    edge = round(fit * scale)
    ref = reference.resize((edge, edge), Image.Resampling.BILINEAR)
    left, top = round(cx - edge / 2), round(cy - edge / 2)
    bg = image.getpixel((left - 2, round(cy))) if opacity < 1 else (0, 0, 0)
    pixels = [(i % edge, i // edge, tuple(round(b + (p - b) * opacity) for b, p in zip(bg, rgba)))
              for i, rgba in enumerate(ref.getdata()) if rgba[3] >= 245]
    assert len(pixels) >= 12, (name, fit, 'too few opaque reference pixels')
    return max(sum(max(abs(p - q) for p, q in zip(image.getpixel((left + x + dx, top + y + dy)), color)) <= 32 * opacity
                   for x, y, color in pixels) / len(pixels)
               for dx in (-1, 0, 1) for dy in (-1, 0, 1))


def center_rgb(state, image, name):
    return image.getpixel(tuple(round(v * state['chrome']['scale']) for v in icon_center(state, name)))


def near(actual, expected, tolerance=12):
    return max(abs(a - b) for a, b in zip(actual, expected)) <= tolerance


def check_icon(state, image, name, reference, fit, opacity=1):
    score = icon_match(state, image, name, reference, fit, opacity)
    assert score >= .8, (state['zoom'], name, round(score, 3), icon_center(state, name))


def fitted_icon(reference, stop, bare=None, native_limit=256):
    px = EDGE[stop]
    tier = 16 if stop < 2 else 32 if stop == 2 else 256
    native = min(tier, native_limit)
    for edge, start, end, lower in ((256, 64, 64, 48), (48, 8, 36, 32), (32, 6, 20, 16)):
        if native != edge:
            continue
        bounds = (bare or reference)[native].getbbox()
        if bounds and bounds[0] < start and bounds[1] < start and bounds[2] <= end and bounds[3] <= end:
            native = lower
    fit = px if stop < 2 else .88 * px
    if native != tier and fit > native * 1.5:
        fit = min(px * .5, native * 1.25)
    return reference[native], fit


def main_menu(app, narrow=False):
    app.click(*midpoint(app.snap()['menu_button']))
    app.until('Main Menu did not open', lambda: app.snap()['popups'] == 1)
    time.sleep(.25)
    if narrow:
        def highlight_visible(index):
            s = app.snap()
            x, y, w, h = s['menu_row']
            sx, sy, sw, sh = s['menu_view']
            return (s['menu_index'] == index and w > 0 and h > 0 and sx <= x <= sx + sw - w + 1
                    and sy <= y <= sy + sh - h + 1)

        # Up wraps to the last row. Scroll back to Show App Icons in the preferences group.
        last = len(app.snap()['menu_rows']) - 1
        app.key(38)
        app.until('Last Main Menu row did not scroll into view', lambda: highlight_visible(last))
        for _ in range(last - 4):
            app.key(38)
        app.until('Show App Icons did not scroll into view', lambda: highlight_visible(4))


def midpoint(rect):
    x, y, w, h = rect
    assert h > 0 and w > 0, rect
    return x + w / 2, y + h / 2


def toggle(app, enabled, overlap=False):
    state = app.snap()
    kb = state['kb_item']
    rows = [r for r in state['menu_rows'] if r[3] > 0 and r[1] < kb[1]]
    app.click(*midpoint(max(rows, key=lambda row: row[1])))
    clicked = time.monotonic()
    view = WORK / 'appdata/dio-file-manager/view.txt'
    assert view.read_text().splitlines()[2:] == [f'file-icons {int(enabled)}'], (
        'App icon preference was not committed when the click returned')
    if overlap:
        with window('overlapping-launch', 0) as launched:
            assert launched.snap()['file_icons'] == enabled
            print(json.dumps(dict(view=launched.name, launch_after_click_ms=round(1000 * (launched.started - clicked)),
                                  file_icons=enabled)), flush=True)
    state = app.snap()
    assert state['file_icons'] == enabled and state['popups'] == 0, state['file_icons']


@contextmanager
def window(label, stop, theme='dark', size='1080x720'):
    app = base.App(label, FIXTURE, 'saved', theme, extra=('--zoom', str(stop), '--size', size))
    try:
        state = app.snap()
        assert state['zoom'] == stop, state['zoom']
        if not state['hidden']:
            app.key(ord('H'), (17,))
        app.until('Hidden fixture not visible', lambda: HIDDEN in app.snap()['names'])
        yield app
    finally:
        app.close()


def settled(app, reference):
    t = time.monotonic()
    def ready():
        state, image = screenshot(app)
        if not state['file_icons'] or not state['icon_wakes']:
            return False
        stop = state['zoom']
        icon, fit = fitted_icon(reference[ZIP], stop)
        return icon_match(state, image, ZIP, icon, fit) >= .8 and (
            stop == 0 or near(center_rgb(state, image, PHOTO), PHOTO_RGB))
    app.until('Shell art and photo did not finish loading', ready, 5)
    state, image = screenshot(app)
    assert state['icon_wakes'] > 0
    print(json.dumps(dict(view=app.name, settle_ms=round((time.monotonic() - t) * 1000),
                          icon_wakes=state['icon_wakes'])), flush=True)
    return state, image


def check_idle(app, seconds=8, samples=1, size=None):
    def sample(flaps):
        if size:
            set_client_size(app, size)
        wakes = app.snap()['icon_wakes']
        start = len(frames(app))
        # A fixed one-second wait can consume the quiet gap after a display restore.
        for _ in range(4):
            time.sleep(.25)
            current = len(frames(app))
            if current == start:
                break
            start = current
        began = time.monotonic()
        used = cpu_seconds(app.proc.pid)
        time.sleep(seconds)
        cpu = 100 * (cpu_seconds(app.proc.pid) - used) / (time.monotonic() - began)
        end = len(frames(app))
        after = app.snap()
        interrupted = app.flaps != flaps
        print(json.dumps(dict(view=app.name, sample_seconds=seconds, frames=[start, end],
                              icon_wakes=[wakes, after['icon_wakes']], display_interrupted=interrupted,
                              idle_cpu_pct=round(cpu, 6))), flush=True)
        assert not interrupted, 'Windows minimized the test window during the idle sample'
        assert end == start, 'The settled window still drew frames'
        assert after['icon_wakes'] == wakes, 'The settled window still received icon wakes'
        return cpu

    cpu = [app.retry_on_flap(sample) for _ in range(samples)]
    if samples == 5:
        mean = sum(cpu) / samples
        print(json.dumps(dict(view=app.name, idle_cpu_samples_pct=[round(value, 6) for value in cpu],
                              idle_cpu_mean_pct=round(mean, 6))), flush=True)
        assert mean < .10 and max(cpu) <= .21, ('List idle CPU exceeded its budget', cpu)


def check_large_list(ext):
    folder = WORK / f'large-list-{ext}'
    folder.mkdir(exist_ok=True)
    count = 640
    colors = [(208 + i % 32, 24 + i // 32, 224 - 4 * (i % 40)) for i in range(count)]
    for i, rgb in enumerate(colors):
        path = folder / f'Art-{i:04d}.{ext}'
        if ext == 'ico':
            Image.new('RGBA', (16, 16), rgb + (255,)).save(path, sizes=[(16, 16)])
        else:
            Image.new('RGB', (64, 64), rgb).save(path)
    app = base.App(folder.name + '-window', folder, 'saved', 'dark', extra=('--zoom', '1', '--size', '3840x2160'))
    try:
        scale = base.U.GetDpiForWindow(app.hwnd) / 96
        size = round(3840 * scale), round(2160 * scale)
        set_client_size(app, size)
        measured = {}

        def all_art_rendered():
            state, image = screenshot(app)
            assert state['zoom'] == 1 and state['file_icons'] and state['count'] == count
            if image.size != size:
                set_client_size(app, size)
                return False
            width, height = image.size
            scale = state['chrome']['scale']
            measured.update(window_px=image.size, visible=0, rendered=0)
            for i, color in enumerate(colors):
                x, y = [round(v * scale) for v in icon_center_at(state, i)]
                if 8 <= x < width - 8 and 8 <= y < height - 8:
                    measured['visible'] += 1
                    measured['rendered'] += near(image.getpixel((x, y)), color, 5)
            return measured['visible'] == count and measured['rendered'] == count

        start = time.monotonic()
        try:
            app.until(f'The 640-file List did not render all {ext.upper()} art in view', all_art_rendered, 40)
        finally:
            print(json.dumps(dict(view=app.name, settle_ms=round((time.monotonic() - start) * 1000), **measured)), flush=True)
        check_idle(app, seconds=30, samples=5, size=size)
    finally:
        app.close()


def check_two_windows(app, reference):
    with window('peer-details', 0) as peer:
        settled(peer, reference)
        main_menu(app)
        toggle(app, False, overlap=True)
        off, image = screenshot(app)
        assert near(center_rgb(off, image, PHOTO), PHOTO_RGB), 'OFF removed List thumbnail'
        assert not near(center_rgb(off, image, LOW), RED_RGB), 'OFF left the List ICO icon'
        peer.until('Second window did not turn App Icons off', lambda: not peer.snap()['file_icons'])
        off, image = screenshot(peer)
        assert icon_match(off, image, ZIP, reference[ZIP][16], 16) < .5

        main_menu(peer)
        toggle(peer, True)
        app.until('First window did not turn App Icons on', lambda: app.snap()['file_icons'])
        settled(app, reference)
    print('Passed two-window toggle sync in both directions and List thumbnails with icons off', flush=True)


def inside():
    make_fixture()
    # Unrelated drive writes can redraw the Just Made badge during the icon idle sample.
    os.environ['DFM_TEST_FRESH_ONLY'] = str(FIXTURE)
    ole = C.WinDLL('ole32')
    assert ole.CoInitializeEx(None, 2) >= 0
    try:
        ref = {p.name: {n: shell_icon(p, n) for n in (16, 32, 48, 256)}
               for p in sorted(FIXTURE.iterdir(), key=lambda p: (not p.is_dir(), p.name.casefold()))}
        bare_link = {n: shell_icon(FIXTURE / LINK, n, overlay=False) for n in (16, 32, 48, 256)}
    finally:
        ole.CoUninitialize()
    reference_sheet(ref)

    states = ((0, 'dark'), (0, 'light'), (1, 'dark'), (2, 'dark'),
              (3, 'dark'), (3, 'light'), (4, 'light'), (5, 'dark'))
    names = ('details', 'list', 'grid-small', 'grid-medium', 'grid-large', 'grid-xl')
    for stop, theme in states:
        label = f'{names[stop]}-{theme}'
        with window(label, stop, theme) as app:
            state, image = settled(app, ref)
            px = EDGE[stop]
            fit = px if stop < 2 else .88 * px
            associated = (ZIP, 'Backup.rar', 'Clip.mkv', LINK, HIGH)
            for name in (*associated, LOW, BLUE, *((LEGACY,) if stop >= 2 else ())):
                icon, edge = fitted_icon(ref[name], stop, bare_link if name == LINK else None,
                                         32 if name in (LOW, LEGACY) else 256)
                check_icon(state, image, name, icon, edge)
            if stop < 2:
                # The overlay must be in the actual pixels, even though its target is absent.
                no_arrow = bare_link[16]
                assert ImageChops.difference(ref[LINK][16].convert('RGB'), no_arrow.convert('RGB')).getbbox()
                assert icon_match(state, image, LINK, ref[LINK][16], 16) > icon_match(state, image, LINK, no_arrow, 16)
            else:
                assert near(center_rgb(state, image, PHOTO), PHOTO_RGB)
                check_icon(state, image, HIDDEN, *fitted_icon(ref[HIDDEN], stop), opacity=.38)
            if stop == 5:
                check_icon(state, image, HIGH, ref[HIGH][256], fit)
                cx, cy = icon_center(state, LEGACY)
                assert near(center_rgb(state, image, LEGACY), RED_RGB)
                assert not near(image.getpixel((round(cx + 41), round(cy))), RED_RGB), 'Legacy icon was stretched'
                assert image.getpixel((round(cx + 41), round(cy))) != image.getpixel((round(cx + 76), round(cy))), 'Missing Halo page'
            if stop == 3 and theme == 'dark':
                check_idle(app)
                wakes = app.snap()['icon_wakes']
                app.key(0x74)  # F5
                app.until('F5 did not request fresh app icons', lambda: app.snap()['icon_wakes'] > wakes)
                settled(app, ref)
                wakes = app.snap()['icon_wakes']
                app.msg(0x8000 + 25)  # Ask the app to emit the real Shell event on the private desktop.
                app.until('Windows association change did not request fresh icons', lambda: app.snap()['icon_wakes'] > wakes)
                settled(app, ref)
                folder = center_rgb(state, image, 'Projects')
                unknown = center_rgb(state, image, UNKNOWN)
                app.click(*icon_center(state, ZIP))
                assert app.snap()['selection'] == [ZIP]
                main_menu(app)
                capture(app, label + '-on-menu')
                toggle(app, False)
                off, off_image = screenshot(app)
                assert icon_match(off, off_image, LINK, *fitted_icon(ref[LINK], stop, bare_link)) < .5, 'OFF left the Shell icon on screen'
                assert not near(center_rgb(off, off_image, LOW), RED_RGB), 'OFF left Ember.ico on screen'
                assert not near(center_rgb(off, off_image, BLUE), BLUE_RGB), 'OFF left Azure.ico on screen'
                assert center_rgb(off, off_image, 'Projects') == folder
                assert center_rgb(off, off_image, UNKNOWN) == unknown
                assert near(center_rgb(off, off_image, PHOTO), PHOTO_RGB)
                main_menu(app)
                capture(app, label + '-off-menu')
            else:
                if stop == 0 and theme == 'dark':
                    app.click(*icon_center(state, ZIP))
                    assert app.snap()['selection'] == [ZIP]
                capture(app, label + '-on')
                if stop == 1:
                    check_two_windows(app, ref)
        if stop == 3 and theme == 'dark':
            with window('restart-off', stop) as app:
                off, image = screenshot(app)
                assert not off['file_icons'] and not off['icon_wakes']
                assert icon_match(off, image, LINK, *fitted_icon(ref[LINK], stop, bare_link)) < .5
                main_menu(app)
                toggle(app, True)
                settled(app, ref)
    with window('narrow', 3, size='360x280') as app:
        main_menu(app, narrow=True)
        capture(app, 'narrow-360x280-menu-dark', (360, 280))
    for ext in ('ico', 'png'):
        check_large_list(ext)
    print('Passed app icon smoke and 11 captures', flush=True)
    return 0


def main():
    if '--inside' in sys.argv:
        base.init_idle_text_services()
        return inside()
    for d in (WORK / 'tmp', WORK / 'appdata', CAPTURES):
        d.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, DFM_USE_WORK=str(WORK))
    for key in ('TEMP', 'TMP'):
        env.setdefault(key, str(WORK / 'tmp'))
    command(sys.executable, str(GAMING), 'check')
    sys.path.insert(0, str(Path.home() / '.agents/source/correct'))
    from hidden import popen
    with (WORK / 'app-icons.log').open('wb') as out, (WORK / 'app-icons.err').open('wb') as err:
        run = popen([sys.executable, __file__, '--inside'], base.ROOT, env, b'', out, err)
        try:
            return run.wait(timeout=1200)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

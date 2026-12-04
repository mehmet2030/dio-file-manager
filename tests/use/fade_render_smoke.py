"""Pixel and visual verification for seamless fade rendering during grid reflow.

Run from the repo: python tests/use/fade_render_smoke.py
Env vars: DFM_EXE, DFM_USE_WORK, DFM_FADE_CAPTURES, DFM_FADE_RENDERERS (default: software,opengl).
Requires the shared correct/hidden.py and gaming.py.
"""
import ctypes as C
from ctypes import wintypes as W
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
os.environ.setdefault('DFM_USE_WORK', str(ROOT / '.agent-work/use-checks' / Path(__file__).stem))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import input_smoke as base

WORK = base.WORK
CAPTURES = Path(os.environ.get('DFM_FADE_CAPTURES', str(WORK / 'captures')))
GAMING = r'C:\Users\Omid\.agents\tools\gaming.py'

PSAPI = C.WinDLL('psapi', use_last_error=True)
KERNEL32 = C.WinDLL('kernel32', use_last_error=True)
KERNEL32.OpenProcess.argtypes = [W.DWORD, W.BOOL, W.DWORD]
KERNEL32.OpenProcess.restype = W.HANDLE
KERNEL32.CloseHandle.argtypes = [W.HANDLE]
KERNEL32.SetFileAttributesW.argtypes = [W.LPCWSTR, W.DWORD]
KERNEL32.SetFileAttributesW.restype = W.BOOL
PSAPI.EnumProcessModules.argtypes = [W.HANDLE, C.POINTER(W.HMODULE), W.DWORD, C.POINTER(W.DWORD)]
PSAPI.EnumProcessModules.restype = W.BOOL
PSAPI.GetModuleBaseNameW.argtypes = [W.HANDLE, W.HMODULE, W.LPWSTR, W.DWORD]
PSAPI.GetModuleBaseNameW.restype = W.DWORD

FOLDERS = [
    'agent-tools',
    'AndroidStudioProjects',
    'bin',
    'chapar-delivery-test-20261023',
    'Contacts',
    'CrossDevice',
    'Documents',
    'Downloads',
    'HiddenArchive',
    'گزارش-فروش-۱۴۰۵',
]


def prepare_fixture(folder: Path, appdata: Path, *, file_icons: bool = False):
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True, exist_ok=True)
    for name in FOLDERS:
        (folder / name).mkdir(parents=True, exist_ok=True)
    # Mark HiddenArchive with FILE_ATTRIBUTE_HIDDEN (0x2).
    assert KERNEL32.SetFileAttributesW(str(folder / 'HiddenArchive'), 0x2), 'Failed to set hidden attribute'

    (folder / 'budget.pdf').write_bytes(b'dummy pdf placeholder')
    (folder / 'notes.txt').write_text('Sample notes for fade render check.\n', encoding='utf-8')
    (folder / 'release.zip').write_bytes(b'PK\x05\x06' + b'\x00' * 18)

    from PIL import Image, ImageDraw
    # Real 160x120 photo thumbnail.
    photo = Image.new('RGB', (160, 120))
    px = photo.load()
    for y in range(120):
        for x in range(160):
            r = int(40 + 180 * (x / 159.0))
            g = int(70 + 140 * (1.0 - y / 119.0))
            b = int(190 - 110 * (y / 119.0))
            px[x, y] = (r, g, b)
    dr = ImageDraw.Draw(photo)
    dr.ellipse((100, 18, 138, 56), fill=(255, 224, 110))
    dr.polygon([(0, 120), (55, 62), (115, 120)], fill=(45, 92, 68))
    dr.polygon([(70, 120), (125, 52), (160, 120)], fill=(32, 68, 54))
    photo.save(folder / 'photo.png')

    # Low-res 16x16 ICO file to exercise low-res Shell icon framing when file-icons is enabled.
    ico = Image.new('RGBA', (16, 16), (0, 0, 0, 0))
    idr = ImageDraw.Draw(ico)
    idr.rounded_rectangle((1, 1, 14, 14), radius=3, fill=(46, 134, 222, 255))
    idr.rectangle((4, 4, 11, 11), fill=(255, 215, 64, 255))
    ico.save(folder / 'legacy.ico', format='ICO', sizes=[(16, 16)])

    cfg = appdata / 'dio-file-manager'
    cfg.mkdir(parents=True, exist_ok=True)
    for stale in ('folder-views.txt', 'view.txt', 'starred.txt'):
        (cfg / stale).unlink(missing_ok=True)
    (cfg / 'view.txt').write_text(
        f'view-v2 4.0000 4.0000 240\nsort 0 0\nfile-icons {1 if file_icons else 0}\n',
        encoding='utf-8',
    )
    (cfg / 'starred.txt').write_text(str(folder / 'Documents') + '\n', encoding='utf-8')


def detect_renderer(pid: int, requested: str) -> str:
    if requested == 'software':
        return 'software'
    h = KERNEL32.OpenProcess(0x0410, False, pid)  # PROCESS_QUERY_INFORMATION | PROCESS_VM_READ
    if not h:
        return f'{requested} (unverified)'
    try:
        mods = (W.HMODULE * 512)()
        needed = W.DWORD()
        if not PSAPI.EnumProcessModules(h, mods, C.sizeof(mods), C.byref(needed)):
            return f'{requested} (unverified)'
        n = min(needed.value // C.sizeof(W.HMODULE), 512)
        names = set()
        buf = C.create_unicode_buffer(260)
        for i in range(n):
            if PSAPI.GetModuleBaseNameW(h, mods[i], buf, 260):
                names.add(buf.value.lower())
        icd_markers = ('nvoglv64.dll', 'atio6axx.dll', 'atig6txx.dll', 'igxelpicd64.dll',
                       'ig9icd64.dll', 'ig11icd64.dll', 'ig12icd64.dll', 'opengl32sw.dll')
        for m in icd_markers:
            if m in names:
                return f'opengl ({m})'
        return 'opengl (opengl32.dll)' if 'opengl32.dll' in names else 'software (fallback)'
    finally:
        KERNEL32.CloseHandle(h)


def resize_logical(app: base.App, w: int, h: int):
    dpi = base.U.GetDpiForWindow(app.hwnd) / 96.0
    assert base.U.SetWindowPos(app.hwnd, None, 0, 0, int(round(w * dpi)), int(round(h * dpi)), 0x16)


def wait_cols(app: base.App, cols: int, timeout: float = 4.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        s = app.snap()
        if s['cols'] == cols:
            return s
        time.sleep(0.05)
    raise AssertionError(f'Did not settle at cols={cols}, last cols={app.snap()["cols"]}')


def parse_frames(path: Path):
    """Parse D (draw copies), P (strip capture), and numeric frame summary lines."""
    draws = {}
    strips = []
    for raw in path.read_text(encoding='utf-8', errors='replace').splitlines():
        parts = raw.split()
        if not parts:
            continue
        if parts[0] == 'D' and len(parts) >= 6:
            fno = int(parts[1])
            meta = dict(view_h=float(parts[2]), scroll_y=float(parts[3]),
                        view_w=float(parts[4]), content_w=float(parts[5]), copies=[])
            for tok in parts[6:]:
                kind = tok[0]
                vals = tok[1:].split(':')
                if len(vals) != 11:
                    continue
                meta['copies'].append(dict(
                    ghost=(kind == 'g'),
                    idx=int(vals[0]),
                    x=float(vals[1]),
                    y=float(vals[2]),
                    a=float(vals[3]),
                    w=float(vals[4]),
                    h=float(vals[5]),
                    lb=(float(vals[6]), float(vals[7]), float(vals[8]), float(vals[9])),
                    la=float(vals[10]),
                ))
            draws[fno] = meta
        elif parts[0] == 'P' and len(parts) == 3:
            strips.append((int(parts[1]), int(parts[2])))
    return draws, strips


def rgb_diff(a, b) -> int:
    return max(abs(a[0] - b[0]), abs(a[1] - b[1]), abs(a[2] - b[2]))


def rgb_l1(a, b) -> int:
    return abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2])


def rgb_dist(a, b) -> float:
    return math.sqrt((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2)


def sample_avg(im, x0: int, y0: int, x1: int, y1: int):
    x0 = max(0, min(im.width - 1, x0))
    x1 = max(x0 + 1, min(im.width, x1))
    y0 = max(0, min(im.height - 1, y0))
    y1 = max(y0 + 1, min(im.height, y1))
    rs = gs = bs = n = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            r, g, b = im.getpixel((x, y))[:3]
            rs += r; gs += g; bs += b; n += 1
    return (rs / n, gs / n, bs / n)


def cell_icon_geom(view_x: float, view_y: float, copy: dict, icon_px: float):
    rx = view_x + copy['x']
    ry = view_y + copy['y']
    cx = rx + copy['w'] * 0.5
    top = ry + 2.0
    box = icon_px + 16.0
    icy = top + box * 0.5
    x = cx - icon_px * 0.5
    y = icy - icon_px * 0.5
    return dict(rx=rx, ry=ry, cx=cx, icy=icy, x=x, y=y, s=icon_px, top=top, box=box)


def rects_overlap(a, b) -> bool:
    return a[0] < b[0] + b[2] and a[0] + a[2] > b[0] and a[1] < b[1] + b[3] and a[1] + a[3] > b[1]


def non_overlapping_copy(copies: list, idx: int, a_lo: float, a_hi: float):
    cand = [c for c in copies if not c['ghost'] and c['idx'] == idx and a_lo <= c['a'] <= a_hi]
    if not cand:
        return None
    c = cand[0]
    cr = (c['x'], c['y'], c['w'], c['h'])
    for o in copies:
        if o is c or o['a'] < 0.01:
            continue
        if rects_overlap(cr, (o['x'], o['y'], o['w'], o['h'])):
            return None
    return c


def measure_label_contrast(im, view_x: float, view_y: float, lb, scale: float):
    x0 = int(round((view_x + lb[0] + 1) * scale))
    y0 = int(round((view_y + lb[1] + 1) * scale))
    x1 = int(round((view_x + lb[0] + lb[2] - 1) * scale))
    y1 = int(round((view_y + lb[1] + lb[3] - 1) * scale))
    x0 = max(0, x0); y0 = max(0, y0)
    x1 = min(im.width - 1, x1); y1 = min(im.height - 1, y1)
    # Pill background: sample near left & right inner pill padding (text starts 6 px inside pill).
    pad_x = max(2, int(round(3 * scale)))
    mid_y = (y0 + y1) // 2
    pill_l = im.getpixel((min(x1, x0 + pad_x), mid_y))[:3]
    pill_r = im.getpixel((max(x0, x1 - pad_x), mid_y))[:3]
    pill = ((pill_l[0] + pill_r[0]) * 0.5, (pill_l[1] + pill_r[1]) * 0.5, (pill_l[2] + pill_r[2]) * 0.5)
    # Peak glyph contrast against the pill across the text interior.
    tx0 = min(x1, x0 + int(round(5 * scale)))
    tx1 = max(tx0 + 1, x1 - int(round(5 * scale)))
    best = 0.0
    for y in range(y0 + 1, max(y0 + 2, y1 - 1)):
        for x in range(tx0, tx1):
            p = im.getpixel((x, y))[:3]
            d = rgb_dist(p, pill)
            if d > best:
                best = d
    return best, pill


def open_strip_frame(path: Path):
    from PIL import Image

    data = path.read_bytes()
    width, height = struct.unpack_from('<ii', data)
    assert width > 0 and height > 0 and len(data) == 8 + width * height * 4, path
    return Image.frombytes('RGBA', (width, height), data[8:]).convert('RGB')


def run_case(theme: str, renderer: str, folder: Path, *, save_captures: bool):
    from PIL import Image
    strip_dir = WORK / f'strip-{theme}-{renderer}'
    shutil.rmtree(strip_dir, ignore_errors=True)
    strip_dir.mkdir(parents=True, exist_ok=True)
    prepare_fixture(folder, WORK / 'appdata', file_icons=False)

    env_overrides = {
        'CUI_RENDERER': renderer,
        'DFM_TEST_GLIDE_MS': '1200',
        'DFM_TEST_STRIP': str(strip_dir),
        # PNG encoding stalls the draw loop and can skip the mid-fade interval.
        'DFM_TEST_STRIP_RAW': '1',
        # Space the bounded strip across the glide.
        'DFM_TEST_STRIP_EVERY': '3',
    }
    saved_env = {k: os.environ.get(k) for k in env_overrides}
    os.environ.update(env_overrides)
    app = None
    try:
        app = base.App(f'fade-{theme}-{renderer}', folder, 'grid', theme,
                       extra=('--zoom', '4', '--select', 'Downloads'))
        actual_renderer = detect_renderer(app.proc.pid, renderer)
        # Enable hidden files (Ctrl+H) so HiddenArchive appears (15 items total).
        app.key(ord('H'), (17,))
        app.until('Hidden folder not shown', lambda: app.snap()['count'] == 15)
        resize_logical(app, 1080, 760)
        s_settled = wait_cols(app, 5)
        names = s_settled['names']
        idx_map = {nm: i for i, nm in enumerate(names)}
        idx_dl = idx_map['Downloads']
        idx_zip = idx_map['release.zip']
        idx_photo = idx_map['photo.png']
        # Select Downloads after Ctrl+H rebuild, then move mouse off the cell so hover does not interfere.
        app.cell(idx_dl)
        app.msg(0x200, 0, app.point(10, 10))
        app.until('Downloads not selected', lambda: app.snap()['selection'] == ['Downloads'])
        # Wait for photo thumbnail to decode & upload.
        time.sleep(0.55)
        s_settled = app.snap(f'settled-zlarge-{theme}-{renderer}')
        assert s_settled['cols'] == 5 and s_settled['count'] == 15, s_settled
        assert s_settled['selection'] == ['Downloads'], f'Expected Downloads selected: {s_settled["selection"]}'
        settled_png = Path(str(app.base) + '.png')
        im_settled = Image.open(settled_png).convert('RGB')
        scale = im_settled.width / float(s_settled['vw'])
        view_x = s_settled['row'][0]
        view_y = s_settled['row'][1]
        icon_px = s_settled['icon_px']
        assert abs(icon_px - 96.0) < 1.0, f'Expected 96px icon at Z_LARGE, got {icon_px}'

        if save_captures:
            shutil.copyfile(settled_png, CAPTURES / f'settled-zlarge-{theme}-{renderer}.png')

        # Sample SURFACE background from clean bottom-right grid area below row 2.
        surf_x = int(round((view_x + s_settled['content_w'] - 40) * scale))
        surf_y = int(round((view_y + 3 * s_settled['cell_h'] + 24) * scale))
        surface_rgb = sample_avg(im_settled, surf_x - 4, surf_y - 4, surf_x + 4, surf_y + 4)

        # Measure settled full contrast on Downloads label pill at 5 cols.
        cw5 = (s_settled['content_w'] - 32.0) / 5.0
        ch5 = s_settled['cell_h']
        dl_copy = dict(x=16.0 + (idx_dl % 5) * cw5, y=(idx_dl // 5) * ch5, w=cw5, h=ch5)
        dl_lb = (dl_copy['x'] + cw5 * 0.5 - 40, dl_copy['y'] + 2 + icon_px + 20, 80, 17)
        full_contrast, full_pill = measure_label_contrast(im_settled, view_x, view_y, dl_lb, scale)
        assert full_contrast > 60.0, f'Settled selected pill contrast too low: {full_contrast}'

        # Measure settled file icon page & fold interior colors (release.zip).
        zip_copy = dict(x=16.0 + (idx_zip % 5) * cw5, y=(idx_zip // 5) * ch5, w=cw5, h=ch5)
        zip_g = cell_icon_geom(view_x, view_y, zip_copy, icon_px)
        fw, fh, ff = icon_px * 0.68, icon_px * 0.90, icon_px * 0.24
        fx0, fy0 = zip_g['cx'] - fw * 0.5, zip_g['icy'] - fh * 0.5
        fx1, fy1 = fx0 + fw, fy0 + fh
        fold_cx_s = int(round((fx1 - 0.67 * ff) * scale))
        fold_cy_s = int(round((fy0 + 0.67 * ff) * scale))
        settled_fold_rgb = sample_avg(im_settled, fold_cx_s - 2, fold_cy_s - 2, fold_cx_s + 2, fold_cy_s + 2)
        page_cx_s = int(round((fx0 + 0.28 * fw) * scale))
        page_cy_s = int(round((fy0 + 0.16 * fh) * scale))
        settled_page_rgb = sample_avg(im_settled, page_cx_s - 3, page_cy_s - 3, page_cx_s + 3, page_cy_s + 3)

        # Verify photo.png thumbnail actually loaded (not uniform page color).
        ph_copy = dict(x=16.0 + (idx_photo % 5) * cw5, y=(idx_photo // 5) * ch5, w=cw5, h=ch5)
        ph_g = cell_icon_geom(view_x, view_y, ph_copy, icon_px)
        ph_tl = im_settled.getpixel((int(round((ph_g['cx'] - 24) * scale)), int(round((ph_g['icy'] - 16) * scale))))[:3]
        ph_br = im_settled.getpixel((int(round((ph_g['cx'] + 24) * scale)), int(round((ph_g['icy'] + 16) * scale))))[:3]
        assert rgb_dist(ph_tl, ph_br) > 30.0, f'Photo thumbnail did not render distinctly: {ph_tl} vs {ph_br}'

        # Resize to 740x760 (3 cols) and wait for glide to settle completely.
        resize_logical(app, 740, 760)
        wait_cols(app, 3)
        time.sleep(1.55)
        s3 = app.snap()
        assert s3['cols'] == 3, s3

        # Arm strip capture, then expand 740 -> 1080 (3 cols -> 5 cols).
        (strip_dir / 'arm').write_text('go', encoding='utf-8')
        resize_logical(app, 1080, 760)
        time.sleep(1.75)
        s_end = wait_cols(app, 5)
        app.snap(f'after-reflow-{theme}-{renderer}')

        draws, strips = parse_frames(Path(str(app.base) + '.frames'))
    finally:
        if app:
            app.close()
        for k, v in saved_env.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v

    # Collect paired strip frames with their draw copy lists.
    paired = []
    for fno, sn in strips:
        pfile = strip_dir / f'strip-{sn:02d}.rgba'
        if fno in draws and pfile.exists():
            meta = draws[fno]
            # Estimate progress from arrival alpha of idx 3 (chapar-delivery-test-20261023).
            m3 = [c for c in meta['copies'] if not c['ghost'] and c['idx'] == 3]
            a3 = m3[0]['a'] if m3 else 1.0
            paired.append(dict(fno=fno, sn=sn, path=pfile, meta=meta, a=a3))
    assert len(paired) >= 4, f'Too few strip frames captured ({len(paired)}) for {theme}/{renderer}'

    # Pick representative frames for each pixel check.
    mid_frames = [f for f in paired if 0.25 <= f['a'] <= 0.70]
    assert mid_frames, f'No mid-fade frames in [0.25, 0.70]; alphas={[round(f["a"], 3) for f in paired]}'
    mid = min(mid_frames, key=lambda f: abs(f['a'] - 0.45))
    im_mid = open_strip_frame(mid['path'])
    mid_copies = mid['meta']['copies']

    # 1, 2, 3: Non-overlapping mid-fade normal folder (prefer chapar-delivery-test-20261023, Contacts, or Persian folder).
    normal_folder_idxs = [idx_map[nm] for nm in ('chapar-delivery-test-20261023', 'Contacts', 'گزارش-فروش-۱۴۰۵') if nm in idx_map]
    fcopy = None
    for fi in normal_folder_idxs:
        fcopy = non_overlapping_copy(mid_copies, fi, 0.20, 0.75)
        if fcopy is not None:
            break
    assert fcopy is not None, f'No non-overlapping mid-fade folder in frame {mid["fno"]}'
    fg = cell_icon_geom(view_x, view_y, fcopy, icon_px)
    s = fg['s']
    cx_px = int(round(fg['cx'] * scale))

    # Check 1: Vertical center scanline down front pocket y = 0.38s..0.82s
    vy0 = int(round((fg['y'] + 0.38 * s) * scale))
    vy1 = int(round((fg['y'] + 0.82 * s) * scale))
    v_line = [im_mid.getpixel((cx_px, py))[:3] for py in range(vy0, vy1 + 1)]
    y48_px = int(round((fg['y'] + 0.48 * s) * scale))
    max_vstep_all = max(rgb_diff(v_line[i], v_line[i + 1]) for i in range(len(v_line) - 1))
    i48 = max(1, min(len(v_line) - 2, y48_px - vy0))
    max_vstep_48 = max(rgb_diff(v_line[i], v_line[i + 1]) for i in range(max(0, i48 - 3), min(len(v_line) - 1, i48 + 4)))
    # Check monotonicity per channel (allowing +/-1 quantization jitter).
    for ch in range(3):
        vals = [p[ch] for p in v_line]
        sgn = 1 if vals[-1] >= vals[0] else -1
        for i in range(len(vals) - 1):
            delta = (vals[i + 1] - vals[i]) * sgn
            assert delta >= -2, (
                f'{theme}/{renderer} folder vertical scanline non-monotonic ch={ch} at row {vy0 + i}: '
                f'{vals[i]} -> {vals[i + 1]} (overall {vals[0]} -> {vals[-1]})')
    assert max_vstep_48 <= 3, f'{theme}/{renderer} folder vertical step > 3 across y=0.48s: {max_vstep_48}'
    assert max_vstep_all <= 3, f'{theme}/{renderer} folder vertical step > 3 in 0.38s..0.82s: {max_vstep_all}'

    # Check 2: Horizontal scanline across folder back flap y = 0.30s across x = 0.43s
    hy_px = int(round((fg['y'] + 0.30 * s) * scale))
    hx0 = int(round((fg['x'] + 0.14 * s) * scale))
    hx1 = int(round((fg['x'] + 0.86 * s) * scale))
    x43_px = int(round((fg['x'] + 0.43 * s) * scale))
    h_line = [im_mid.getpixel((px, hy_px))[:3] for px in range(hx0, hx1 + 1)]
    i43 = max(1, min(len(h_line) - 2, x43_px - hx0))
    max_hstep_43 = max(rgb_diff(h_line[i], h_line[i + 1]) for i in range(max(0, i43 - 4), min(len(h_line) - 1, i43 + 5)))
    max_hstep_all = max(rgb_diff(h_line[i], h_line[i + 1]) for i in range(len(h_line) - 1))
    assert max_hstep_43 <= 2, f'{theme}/{renderer} folder back-flap horiz step > 2 across x=0.43s: {max_hstep_43}'

    # Check 3: Row yf_px - 1 vs yf_px (zero 1-px double-blend seam or 1-px gap)
    yf_px = int(math.floor((fg['y'] + 0.36 * s) * scale + 0.5))
    row_back_ref = im_mid.getpixel((cx_px, yf_px - 4))[:3]
    row_back_edge = im_mid.getpixel((cx_px, yf_px - 1))[:3]
    row_front_edge = im_mid.getpixel((cx_px, yf_px))[:3]
    row_front_ref = im_mid.getpixel((cx_px, yf_px + 2))[:3]
    back_seam_err = rgb_diff(row_back_edge, row_back_ref)
    front_seam_err = rgb_diff(row_front_edge, row_front_ref)
    assert back_seam_err <= 2, (
        f'{theme}/{renderer} yf_px-1 seam/gap: back_edge={row_back_edge} vs back_ref={row_back_ref} (err={back_seam_err})')
    assert front_seam_err <= 3, (
        f'{theme}/{renderer} yf_px seam/gap: front_edge={row_front_edge} vs front_ref={row_front_ref} (err={front_seam_err})')

    # Check 4: Overlapping Ghost + Arrival true translucent blending (no opaque SURFACE cutout).
    # Find any frame where a fading Ghost folder overlaps a fading Arrival folder with both visible.
    dir_idxs = {idx_map[nm] for nm in FOLDERS if nm in idx_map and nm != 'HiddenArchive'}
    ov_best = None
    for f in paired:
        cs = f['meta']['copies']
        m_ref = None
        for fi in normal_folder_idxs:
            m_ref = non_overlapping_copy(cs, fi, 0.15, 0.75)
            if m_ref is not None:
                break
        if m_ref is None:
            continue
        for g in cs:
            if not g['ghost'] or g['idx'] not in dir_idxs or g['a'] < 0.15:
                continue
            gr = (g['x'], g['y'], g['w'], g['h'])
            for m in cs:
                if m['ghost'] or m['idx'] not in dir_idxs or not (0.15 <= m['a'] <= 0.75):
                    continue
                if not rects_overlap(gr, (m['x'], m['y'], m['w'], m['h'])):
                    continue
                gg = cell_icon_geom(view_x, view_y, g, icon_px)
                mg = cell_icon_geom(view_x, view_y, m, icon_px)
                ox0 = max(gg['x'] + 0.12 * s, mg['x'] + 0.12 * s)
                ox1 = min(gg['x'] + 0.88 * s, mg['x'] + 0.88 * s)
                oy0 = max(gg['y'] + 0.45 * s, mg['y'] + 0.45 * s)
                oy1 = min(gg['y'] + 0.78 * s, mg['y'] + 0.78 * s)
                if ox1 - ox0 <= 8 or oy1 - oy0 <= 8:
                    continue
                score = min(g['a'], m['a'])
                if ov_best is None or score > ov_best[0]:
                    ov_best = (score, f, g, m, m_ref, (ox0, oy0, ox1, oy1))
    assert ov_best is not None, f'{theme}/{renderer} no frame with overlapping ghost folder + arrival folder'
    _, ov_f, g4_c, m6_c, m3_c, (ox0, oy0, ox1, oy1) = ov_best
    im_ov = open_strip_frame(ov_f['path'])
    m3_g = cell_icon_geom(view_x, view_y, m3_c, icon_px)
    ov_px = sample_avg(im_ov, int(round((ox0 + ox1) * 0.5 * scale)) - 2, int(round((oy0 + oy1) * 0.5 * scale)) - 2,
                       int(round((ox0 + ox1) * 0.5 * scale)) + 2, int(round((oy0 + oy1) * 0.5 * scale)) + 2)
    single_px = sample_avg(im_ov, int(round(m3_g['cx'] * scale)) - 2, int(round((m3_g['y'] + 0.60 * s) * scale)) - 2,
                           int(round(m3_g['cx'] * scale)) + 2, int(round((m3_g['y'] + 0.60 * s) * scale)) + 2)
    d_ov = rgb_dist(ov_px, surface_rgb)
    d_single = rgb_dist(single_px, surface_rgb)
    assert d_ov > d_single + 4.0, (
        f'{theme}/{renderer} overlapping ghost+arrival looks like opaque cutout: '
        f'ov_dist={d_ov:.1f} vs single_dist={d_single:.1f} (g_a={g4_c["a"]:.2f}, m_a={m6_c["a"]:.2f})')

    # Check 5: Built-in file icon mid-fade (release.zip, non-overlapping).
    zcopy = non_overlapping_copy(mid_copies, idx_zip, 0.20, 0.75)
    assert zcopy is not None, f'{theme}/{renderer} no non-overlapping mid-fade release.zip'
    zg = cell_icon_geom(view_x, view_y, zcopy, icon_px)
    zfx0, zfy0 = zg['cx'] - fw * 0.5, zg['icy'] - fh * 0.5
    zfx1 = zfx0 + fw
    za = zcopy['a']
    fold_mid = sample_avg(im_mid, int(round((zfx1 - 0.67 * ff) * scale)) - 2, int(round((zfy0 + 0.67 * ff) * scale)) - 2,
                          int(round((zfx1 - 0.67 * ff) * scale)) + 2, int(round((zfy0 + 0.67 * ff) * scale)) + 2)
    page_mid = sample_avg(im_mid, int(round((zfx0 + 0.28 * fw) * scale)) - 3, int(round((zfy0 + 0.16 * fh) * scale)) - 3,
                          int(round((zfx0 + 0.28 * fw) * scale)) + 3, int(round((zfy0 + 0.16 * fh) * scale)) + 3)
    exp_fold = tuple(surface_rgb[i] + za * (settled_fold_rgb[i] - surface_rgb[i]) for i in range(3))
    exp_page = tuple(surface_rgb[i] + za * (settled_page_rgb[i] - surface_rgb[i]) for i in range(3))
    fold_err = max(abs(fold_mid[i] - exp_fold[i]) for i in range(3))
    page_err = max(abs(page_mid[i] - exp_page[i]) for i in range(3))
    assert fold_err <= 5.0, (
        f'{theme}/{renderer} file fold double-blend err={fold_err:.1f}: got={fold_mid} expected={exp_fold} (a={za:.3f})')
    assert page_err <= 5.0, (
        f'{theme}/{renderer} file page shadow bleed err={page_err:.1f}: got={page_mid} expected={exp_page} (a={za:.3f})')

    # Check 6: Selected fading item label pill contrast >= 0.30 * full_contrast at alpha ~ 0.4.
    sel_cands = []
    for f in paired:
        c7 = [c for c in f['meta']['copies'] if not c['ghost'] and c['idx'] == idx_dl and 0.25 <= c['la'] <= 0.60]
        if c7:
            sel_cands.append((abs(c7[0]['la'] - 0.40), f, c7[0]))
    assert sel_cands, f'{theme}/{renderer} no mid-fade selected label frame near alpha 0.4'
    _, sel_f, sel_c = min(sel_cands, key=lambda t: t[0])
    im_sel = open_strip_frame(sel_f['path'])
    sel_contrast, sel_pill = measure_label_contrast(im_sel, view_x, view_y, sel_c['lb'], scale)
    contrast_ratio = sel_contrast / full_contrast
    min_ratio = max(0.30, 0.72 * sel_c['la']) if sel_c['la'] >= 0.38 else 0.72 * sel_c['la']
    assert contrast_ratio >= min_ratio, (
        f'{theme}/{renderer} selected pill contrast too low: {sel_contrast:.1f}/{full_contrast:.1f}='
        f'{contrast_ratio:.3f} < {min_ratio:.3f} at la={sel_c["la"]:.3f}')

    # Save 5-6 whole-window frames spanning p ~ 0.10..1.00 when requested.
    saved_paths = []
    if save_captures:
        targets = (0.15, 0.35, 0.55, 0.75, 0.92)
        chosen = []
        used = set()
        for tgt in targets:
            best = min((f for f in paired if f['sn'] not in used), key=lambda f: abs(f['a'] - tgt), default=None)
            if best:
                chosen.append(best); used.add(best['sn'])
        chosen.sort(key=lambda f: f['sn'])
        for k, f in enumerate(chosen, 1):
            dst = CAPTURES / f'reflow-{theme}-{renderer}-f{k:02d}-a{int(round(f["a"] * 100)):03d}.png'
            open_strip_frame(f['path']).save(dst)
            saved_paths.append(str(dst))
        # Append final settled 1.00 frame (whole window) to span through p = 1.00.
        dst_end = CAPTURES / f'reflow-{theme}-{renderer}-f{len(chosen) + 1:02d}-a100.png'
        shutil.copyfile(WORK / f'after-reflow-{theme}-{renderer}.png', dst_end)
        saved_paths.append(str(dst_end))

    return dict(
        theme=theme,
        requested_renderer=renderer,
        actual_renderer=actual_renderer,
        scale=round(scale, 2),
        strip_frames=len(paired),
        mid_alpha=round(mid['a'], 3),
        vstep_48=max_vstep_48,
        vstep_all=max_vstep_all,
        hstep_43=max_hstep_43,
        hstep_all=max_hstep_all,
        back_seam_err=back_seam_err,
        front_seam_err=front_seam_err,
        overlap=dict(ghost_a=round(g4_c['a'], 3), arrival_a=round(m6_c['a'], 3),
                     ov_dist=round(d_ov, 1), single_dist=round(d_single, 1)),
        file_icon=dict(alpha=round(za, 3), fold_err=round(fold_err, 2), page_err=round(page_err, 2)),
        selected_pill=dict(alpha=round(sel_c['la'], 3), mid_contrast=round(sel_contrast, 1),
                           full_contrast=round(full_contrast, 1), ratio=round(contrast_ratio, 3)),
        captures=saved_paths,
    )


def capture_zsmall_settled(theme: str, renderer: str, folder: Path):
    prepare_fixture(folder, WORK / 'appdata', file_icons=False)
    env_overrides = {'CUI_RENDERER': renderer}
    saved_env = {k: os.environ.get(k) for k in env_overrides}
    os.environ.update(env_overrides)
    app = None
    try:
        app = base.App(f'zsmall-{theme}-{renderer}', folder, 'grid', theme,
                       extra=('--zoom', '2', '--select', 'Downloads'))
        app.key(ord('H'), (17,))
        app.until('Hidden folder not shown (Z_SMALL)', lambda: app.snap()['count'] == 15)
        resize_logical(app, 1080, 760)
        time.sleep(0.35)
        s0 = app.snap()
        app.cell(s0['names'].index('Downloads'))
        app.msg(0x200, 0, app.point(10, 10))
        app.until('Downloads not selected (Z_SMALL)', lambda: app.snap()['selection'] == ['Downloads'])
        time.sleep(0.35)
        s = app.snap(f'settled-zsmall-{theme}-{renderer}')
        assert abs(s['icon_px'] - 32.0) < 1.0, f'Expected 32px icon at Z_SMALL, got {s["icon_px"]}'
        dst = CAPTURES / f'settled-zsmall-{theme}-{renderer}.png'
        shutil.copyfile(Path(str(app.base) + '.png'), dst)
        return str(dst)
    finally:
        if app:
            app.close()
        for k, v in saved_env.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


def inside(renderers):
    base.init_idle_text_services()
    base.set_test_temp()
    CAPTURES.mkdir(parents=True, exist_ok=True)
    folder = WORK / 'fixture'
    results = []
    for renderer in renderers:
        for theme in ('dark', 'light'):
            res = run_case(theme, renderer, folder, save_captures=True)
            res['zsmall_capture'] = capture_zsmall_settled(theme, renderer, folder)
            results.append(res)
            print(json.dumps(res), flush=True)
    (WORK / 'fade_results.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    return 0


def main():
    renderers = os.environ.get('DFM_FADE_RENDERERS', 'software,opengl').split(',')
    renderers = [renderer.strip() for renderer in renderers]
    for renderer in renderers:
        if renderer not in ('software', 'opengl'):
            raise ValueError(f'Unsupported fade renderer: {renderer!r}')
    (WORK / 'tmp').mkdir(parents=True, exist_ok=True)
    (WORK / 'appdata').mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if '--inside' in sys.argv:
        return inside(renderers)
    rc = subprocess.run([sys.executable, GAMING, 'check'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc == 3:
        subprocess.run([sys.executable, GAMING, 'wait', '--cap', '60'], check=True,
                       creationflags=subprocess.CREATE_NO_WINDOW)
    elif rc:
        return rc
    sys.path.insert(0, r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    log_out = WORK / 'fade_render_smoke.log'
    log_err = WORK / 'fade_render_smoke.err'
    with log_out.open('wb') as out, log_err.open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'] + sys.argv[1:],
                    ROOT, dict(os.environ), b'', out, err)
        try:
            code = run.wait(timeout=300)
        finally:
            run.close()
    sys.stdout.write(log_out.read_text(encoding='utf-8', errors='replace'))
    err_txt = log_err.read_text(encoding='utf-8', errors='replace')
    if err_txt:
        sys.stderr.write(err_txt)
    return code


if __name__ == '__main__':
    raise SystemExit(main())

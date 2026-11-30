"""Real-input checks for Persian filename bidi consistency across Grid, Details, Small icons and Disk Tree
on the private desktop. Verifies that RTL filenames keep their extension on the right, leading dot on the left,
middle-cut preserves the extension in Small icons, and Grid wrapping keeps .ext attached to its dot."""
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
import input_smoke as base
import view_smoke as vs

WORK = base.WORK

# Connected Persian behs sit at baseline height (no ascenders), while uppercase W fills full cap height.
# Under LTR base (extension on the right), top-band cap-height ink sits in the right half (> 0.60);
# under RTL base (extension flipped left), it shifts into the left half (< 0.40).
PROBE = 'بببببببب.WWWW'
HIDDEN_PROBE = '.بببببببب.WWWW'
LONG_PROBE = 'بببببببب-بببببببب-بببببببب-بببببببب-بببببببب.WWWW'
NUM_WRAP_PROBE = '2026 بببببببب-بببببببب-بببببببب.txt'
MIXED_PNG = 'عکس_جدید 2026.png'
LONG_FA = 'گزارش-خیلی-طولانی-برای-آزمایش-برش-در-نمای-گرید.txt'
NEST_DIR = 'پوشه فارسی'


def show_hidden(a):
    def step(_):
        if a.snap()['hidden'] != 1:
            a.key(72, (17,))   # Ctrl+H
        a.until('Hidden items did not turn on',
                lambda: a.snap()['hidden'] == 1 and HIDDEN_PROBE in a.snap()['names'])
    a.retry_on_flap(step)


def cap_ink_centroid_x(image, box, bg, threshold=24):
    """Normalized X centroid [0..1] of top-band (cap-height) foreground pixels inside box."""
    rgb = image.convert('RGB')
    px = rgb.load()
    x0, y0, x1, y1 = max(0, box[0]), max(0, box[1]), min(rgb.width, box[2]), min(rgb.height, box[3])
    pts = []
    for y in range(y0, y1):
        for x in range(x0, x1):
            c = px[x, y]
            d = abs(c[0] - bg[0]) + abs(c[1] - bg[1]) + abs(c[2] - bg[2])
            if d > threshold:
                pts.append((x, y, d))
    assert len(pts) >= 20, f'Too few foreground pixels ({len(pts)}) in box {box}'
    min_x = min(p[0] for p in pts)
    max_x = max(p[0] for p in pts)
    min_y = min(p[1] for p in pts)
    max_y = max(p[1] for p in pts)
    span_x = max_x - min_x
    span_y = max_y - min_y
    assert span_x >= 20 and span_y >= 5, f'Degenerate ink bbox ({min_x},{min_y})-({max_x},{max_y}) in {box}'
    top_cut = min_y + max(2, int(span_y * 0.32))
    top_pts = [p for p in pts if p[1] <= top_cut]
    assert top_pts, f'No top-band ink pixels in {box}'
    mean_x = sum(p[0] * p[2] for p in top_pts) / sum(p[2] for p in top_pts)
    return (mean_x - min_x) / span_x


def load_snap_img(a):
    from PIL import Image
    s = a.snap()
    p = Path(str(a.base) + '.png')
    assert p.stat().st_size > 1000, f'Snapshot PNG too small: {p}'
    img = Image.open(p)
    img.load()
    return s, img


def make_fixture(folder: Path):
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    sub = folder / NEST_DIR
    sub.mkdir()
    (sub / PROBE).write_bytes(b'n' * 240000)
    (folder / PROBE).write_bytes(b'p' * 260000)
    (folder / HIDDEN_PROBE).write_bytes(b'h' * 190000)
    (folder / LONG_PROBE).write_bytes(b'l' * 220000)
    (folder / NUM_WRAP_PROBE).write_bytes(b'2' * 170000)
    (folder / LONG_FA).write_bytes(b'f' * 210000)
    (folder / 'گزارش.txt').write_bytes(b'g' * 160000)
    (folder / '.مخفی.txt').write_bytes(b'm' * 150000)
    (folder / 'readme.txt').write_bytes(b'r' * 120000)
    (folder / '.env').write_bytes(b'E=1\n' * 8000)
    from PIL import Image, ImageDraw
    img = Image.new('RGB', (160, 120), (50, 140, 220))
    d = ImageDraw.Draw(img)
    d.rectangle((24, 24, 136, 96), fill=(245, 245, 245))
    d.ellipse((55, 35, 105, 85), fill=(220, 90, 60))
    img.save(folder / MIXED_PNG)


def inside():
    results = []
    fixture = WORK / 'fixture'
    make_fixture(fixture)

    def check(name, view, theme, fn):
        if os.environ.get('USE_ONLY') and not name.startswith(os.environ['USE_ONLY']):
            return
        a = None
        try:
            a = base.App(name, fixture, view, theme)
            fn(a)
            results.append(dict(check=name, result='passed', flaps=a.flaps))
        except Exception as e:
            if a and a.proc.poll() is None:
                try:
                    a.snap(name + '-failed')
                except Exception:
                    pass
            results.append(dict(check=name, result='FAILED', reason=str(e), flaps=a.flaps if a else 0))
        finally:
            if a:
                a.close()
        print(json.dumps(results[-1]), flush=True)

    def check_grid(a):
        show_hidden(a)
        vs.set_stop(a, 3)   # Medium icons
        time.sleep(0.35)
        s, img = load_snap_img(a)
        try:
            names = s['names']
            labels = s['labels']
            # Wrap check: .png stays attached to its dot; long Persian keeps .txt with middle ellipsis
            png_lines = labels[names.index(MIXED_PNG)]
            assert png_lines[-1].endswith('.png'), f'{MIXED_PNG} lost .png on last line: {png_lines}'
            assert ''.join(png_lines).replace(' ', '') == MIXED_PNG.replace(' ', ''), f'{MIXED_PNG} altered: {png_lines}'
            long_lines = labels[names.index(LONG_FA)]
            assert len(long_lines) == 2 and long_lines[-1].endswith('.txt') and '…' in long_lines[-1], f'{LONG_FA} bad wrap: {long_lines}'

            x, y, w, h = s['row']
            cols = s['cols']
            cw = (w - 32) / cols
            bg = img.convert('RGB').getpixel((int(x + 4), int(y + 4)))

            def label_box(idx):
                tx = x + 16 + (idx % cols) * cw
                ty = y + (idx // cols - s['first']) * h
                ly = ty + s['icon_px'] + 22
                return (int(tx + 4), int(ly), int(tx + cw - 4), int(ly + 17))

            for target in (PROBE, HIDDEN_PROBE):
                cx = cap_ink_centroid_x(img, label_box(names.index(target)), bg)
                assert cx > 0.60, f'Grid ({a.theme}) {target!r}: extension not on right (top-ink centroid={cx:.3f})'
            # Wrapped mixed-numeric line 1 must stay LTR (leading digits on the left, matching Details/Small)
            num_lines = labels[names.index(NUM_WRAP_PROBE)]
            assert len(num_lines) == 2 and num_lines[0].startswith('2026'), f'{NUM_WRAP_PROBE} did not wrap as expected: {num_lines}'
            ncx = cap_ink_centroid_x(img, label_box(names.index(NUM_WRAP_PROBE)), bg)
            assert ncx < 0.40, f'Grid ({a.theme}) {NUM_WRAP_PROBE!r}: leading digits flipped right on wrapped line 1 (centroid={ncx:.3f})'
        finally:
            img.close()

    def check_details(a):
        show_hidden(a)
        vs.set_stop(a, 0)   # Details
        time.sleep(0.35)
        s, img = load_snap_img(a)
        try:
            names = s['names']
            rx, ry, _, _ = s['row']
            bg = img.convert('RGB').getpixel((int(rx + 6), int(ry + 18)))

            def name_box(idx):
                y0 = ry + (idx - s['first']) * 36
                return (int(rx + 34), int(y0 + 7), int(rx + 250), int(y0 + 29))

            for target in (PROBE, HIDDEN_PROBE):
                cx = cap_ink_centroid_x(img, name_box(names.index(target)), bg)
                assert cx > 0.60, f'Details ({a.theme}) {target!r}: extension not on right (top-ink centroid={cx:.3f})'
        finally:
            img.close()

    def check_small(a):
        show_hidden(a)
        vs.set_stop(a, 2)   # Small icons (compact horizontal tile)
        time.sleep(0.35)
        s, img = load_snap_img(a)
        try:
            names = s['names']
            x, y, w, h = s['row']
            cols = s['cols']
            cw = (w - 32) / cols
            bg = img.convert('RGB').getpixel((int(x + 4), int(y + 4)))

            def compact_box(idx):
                tx = x + 16 + (idx % cols) * cw
                ty = y + (idx // cols - s['first']) * h
                cy = ty + h * 0.5
                return (int(tx + s['icon_px'] + 18), int(cy - 10), int(tx + cw - 12), int(cy + 11))

            for target in (PROBE, HIDDEN_PROBE, LONG_PROBE):
                cx = cap_ink_centroid_x(img, compact_box(names.index(target)), bg)
                assert cx > 0.60, f'Small ({a.theme}) {target!r}: extension not kept on right (top-ink centroid={cx:.3f})'
        finally:
            img.close()

    def check_tree(a):
        show_hidden(a)
        def settled():
            s = a.snap()
            t = s['tree']
            if not (s['hidden'] == 1 and t['shown'] and t['open'] == 0):
                return False
            return any(it['n'] == NEST_DIR and len(it['nr']) >= 1 for it in t['items'])
        a.until('Disk Tree did not settle', settled, 15)
        time.sleep(0.25)
        s, img = load_snap_img(a)
        try:
            t = s['tree']
            ox, oy = t['ox'], t['oy']
            rgb = img.convert('RGB')

            top = next(it for it in t['items'] if it['n'] == PROBE)
            bg_top = rgb.getpixel((int(ox + top['x'] + top['w'] - 10), int(oy + top['y'] + top['h'] - 10)))
            box_top = (int(ox + top['x'] + 4), int(oy + top['y'] + 2), int(ox + top['x'] + top['w'] - 4), int(oy + top['y'] + 20))
            cx_top = cap_ink_centroid_x(img, box_top, bg_top)
            assert cx_top > 0.60, f'Disk Tree top-level {PROBE!r}: extension not on right (top-ink centroid={cx_top:.3f})'

            nd = next(it for it in t['items'] if it['n'] == NEST_DIR)
            nr = nd['nr'][0]
            bg_nest = rgb.getpixel((int(ox + nr[0] + nr[2] - 10), int(oy + nr[1] + nr[3] - 10)))
            box_nest = (int(ox + nr[0] + 4), int(oy + nr[1] + 2), int(ox + nr[0] + nr[2] - 4), int(oy + nr[1] + 18))
            cx_nest = cap_ink_centroid_x(img, box_nest, bg_nest)
            assert cx_nest > 0.60, f'Disk Tree nested {PROBE!r}: extension not on right (top-ink centroid={cx_nest:.3f})'
        finally:
            img.close()

    check('1-bidi-grid-dark', 'grid', 'dark', check_grid)
    check('2-bidi-grid-light', 'grid', 'light', check_grid)
    check('3-bidi-details-dark', 'list', 'dark', check_details)
    check('4-bidi-details-light', 'list', 'light', check_details)
    check('5-bidi-small-dark', 'grid', 'dark', check_small)
    check('6-bidi-tree-dark', 'tree', 'dark', check_tree)

    (WORK / 'results.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    return int(any(r['result'] != 'passed' for r in results))


def main():
    for d in ('tmp', 'appdata'):
        (WORK / d).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
    if '--inside' in sys.argv:
        return inside()
    agents_dir = Path.home() / '.agents'
    gaming = str(agents_dir / 'tools' / 'gaming.py')
    rc = subprocess.run([sys.executable, gaming, 'check'],
                        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0)).returncode
    if rc == 3:
        subprocess.run([sys.executable, gaming, 'wait', '--cap', '60'], check=True,
                       creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    elif rc:
        return rc
    sys.path.insert(0, str(agents_dir / 'source' / 'correct'))
    from hidden import popen
    with (WORK / 'smoke.log').open('wb') as out, (WORK / 'smoke.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=240)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

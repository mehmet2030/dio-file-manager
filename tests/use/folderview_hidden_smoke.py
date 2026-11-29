"""Real-input checks for hidden file/folder dimming and per-folder view/sort persistence on the private desktop."""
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
FINAL = WORK / 'final'


def rect_center(r):
    return r[0] + r[2] / 2, r[1] + r[3] / 2


def navigate_via_ctrl_l(a, target_path):
    a.key(76, (17,))   # Ctrl+L
    a.until('Path bar did not focus', lambda: a.snap()['typing'])
    a.key(65, (17,))   # Ctrl+A
    for ch in str(target_path):
        a.msg(0x102, ord(ch))
        time.sleep(.004)
    a.key(13)   # Enter
    a.until(f'Did not navigate to {target_path}', lambda: a.snap()['path'].lower() == str(target_path).lower() and a.snap()['state'] == 1)
    time.sleep(.15)
    return a.snap()


def mean_bg_distance(image, box, bg):
    """Mean RGB distance from background inside box=(x0,y0,x1,y1) for foreground pixels."""
    px = image.convert('RGB').load()
    dists = []
    for y in range(max(0, box[1]), min(image.height, box[3])):
        for x in range(max(0, box[0]), min(image.width, box[2])):
            c = px[x, y]
            d = abs(c[0] - bg[0]) + abs(c[1] - bg[1]) + abs(c[2] - bg[2])
            if d > 12:
                dists.append(d)
    return (sum(dists) / len(dists)) if dists else 0.0


def set_hidden_attr(path):
    subprocess.run(['attrib', '+h', str(path)], check=True, capture_output=True,
                   creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))


def make_png(path, rgb):
    from PIL import Image, ImageDraw
    img = Image.new('RGB', (160, 120), rgb)
    d = ImageDraw.Draw(img)
    d.rectangle((20, 20, 140, 100), fill=(255, 255, 255))
    d.ellipse((50, 30, 110, 90), fill=rgb)
    img.save(path)


def clear_settings():
    cfg = WORK / 'appdata' / 'dio-file-manager'
    for name in ('view.txt', 'folder-views.txt'):
        p = cfg / name
        if p.exists():
            p.unlink()


def inside():
    from PIL import Image
    results = []

    def check(name, folder, fn, view='saved', theme='dark', extra=()):
        if os.environ.get('USE_ONLY') and not name.startswith(os.environ['USE_ONLY']):
            return
        a = None
        try:
            a = base.App(name, folder, view, theme, extra=extra)
            fn(a)
            results.append(dict(check=name, result='passed'))
        except Exception as e:
            if a and a.proc.poll() is None:
                a.snap(name + '-failed')
            results.append(dict(check=name, result='FAILED', reason=str(e)))
        finally:
            if a:
                a.close()
        print(json.dumps(results[-1]), flush=True)

    def check_hidden_grid(a):
        vs.set_stop(a, 4)   # Large icons (96 px)
        s0 = a.snap()
        assert '.git' not in s0['names'] and 'HiddenWinFolder' not in s0['names'] and '.env' not in s0['names'], s0['names']
        a.key(72, (17,))   # Ctrl+H -> show hidden
        a.until('Hidden items did not appear', lambda: a.snap()['hidden'] == 1 and '.git' in a.snap()['names'] and '.hidden-photo.png' in a.snap()['names'])
        time.sleep(.6)   # allow thumbnails to decode
        s = a.snap()
        shutil.copyfile(str(a.base) + '.png', FINAL / f'hidden-grid-{a.theme}.png')
        img = Image.open(str(a.base) + '.png')
        img.load()
        bg = img.convert('RGB').getpixel((int(s['row'][0] + 6), int(s['row'][1] + 6)))

        def tile_icon_box(idx):
            x, y, w, h = s['row']
            cols = s['cols']
            cw = (w - 32) / cols
            cx = x + 16 + (idx % cols + 0.5) * cw
            cy = y + (idx // cols - s['first']) * h + 2 + (s['icon_px'] + 16) / 2
            r = int(s['icon_px'] * 0.45)
            return (int(cx - r), int(cy - r), int(cx + r), int(cy + r))

        names = s['names']
        # Compare normal vs hidden folder, normal vs hidden thumbnail, normal vs hidden file icon
        d_norm_dir = mean_bg_distance(img, tile_icon_box(names.index('NormalFolder')), bg)
        d_hid_dir = mean_bg_distance(img, tile_icon_box(names.index('.git')), bg)
        d_win_dir = mean_bg_distance(img, tile_icon_box(names.index('HiddenWinFolder')), bg)
        d_norm_img = mean_bg_distance(img, tile_icon_box(names.index('photo.png')), bg)
        d_hid_img = mean_bg_distance(img, tile_icon_box(names.index('.hidden-photo.png')), bg)
        img.close()
        assert d_hid_dir < d_norm_dir * 0.80, f'Hidden dot folder not dimmed ({a.theme}): {d_hid_dir:.1f} vs {d_norm_dir:.1f}'
        assert d_win_dir < d_norm_dir * 0.80, f'Hidden +H folder not dimmed ({a.theme}): {d_win_dir:.1f} vs {d_norm_dir:.1f}'
        assert d_hid_img < d_norm_img * 0.80, f'Hidden thumbnail not dimmed ({a.theme}): {d_hid_img:.1f} vs {d_norm_img:.1f}'

        # Select hidden item and capture screenshot so selected pill contrast is visible too
        env_idx = names.index('.env')
        a.click(*vs.cell_xy(a, env_idx))
        a.until('Hidden file not selected', lambda: a.snap()['selection'] == ['.env'])
        a.snap()
        shutil.copyfile(str(a.base) + '.png', FINAL / f'hidden-grid-selected-{a.theme}.png')

    def check_hidden_details(a):
        vs.set_stop(a, 0)   # Details
        a.key(72, (17,))    # Ctrl+H
        a.until('Hidden items did not appear in Details', lambda: a.snap()['hidden'] == 1 and '.env' in a.snap()['names'])
        time.sleep(.2)
        s = a.snap()
        shutil.copyfile(str(a.base) + '.png', FINAL / f'hidden-details-{a.theme}.png')
        img = Image.open(str(a.base) + '.png')
        img.load()
        names = s['names']
        bg = img.convert('RGB').getpixel((int(s['row'][0] + 6), int(s['row'][1] + 18)))

        def icon_box(idx):
            rx, ry, _, _ = s['row']
            cy = ry + (idx - s['first']) * 36 + 18
            return (int(rx + 12), int(cy - 8), int(rx + 28), int(cy + 8))

        d_norm_dir = mean_bg_distance(img, icon_box(names.index('NormalFolder')), bg)
        d_hid_dir = mean_bg_distance(img, icon_box(names.index('.git')), bg)
        d_norm_txt = mean_bg_distance(img, icon_box(names.index('readme.txt')), bg)
        d_hid_txt = mean_bg_distance(img, icon_box(names.index('.env')), bg)
        img.close()
        assert d_hid_dir < d_norm_dir * 0.80, f'Details hidden folder not dimmed ({a.theme}): {d_hid_dir:.1f} vs {d_norm_dir:.1f}'
        assert d_hid_txt < d_norm_txt * 0.80, f'Details hidden file not dimmed ({a.theme}): {d_hid_txt:.1f} vs {d_norm_txt:.1f}'

        # Search consistency: hidden dotfile hidden when Ctrl+H off, found when Ctrl+H on
        a.key(72, (17,))   # hide again
        a.until('Hidden not turned off', lambda: a.snap()['hidden'] == 0)
        a.key(70, (17,))   # Ctrl+F
        for ch in 'env':
            a.msg(0x102, ord(ch)); time.sleep(.01)
        time.sleep(.6)
        assert '.env' not in a.snap()['names'], f'Dotfile leaked into search while hidden off: {a.snap()["names"]}'
        a.key(27)
        a.until('Search did not close', lambda: not a.snap()['searching'])
        a.key(72, (17,))   # show hidden
        a.until('Hidden not turned on', lambda: a.snap()['hidden'] == 1)
        a.key(70, (17,))
        for ch in 'env':
            a.msg(0x102, ord(ch)); time.sleep(.01)
        a.until('Dotfile not found in search while hidden on', lambda: '.env' in a.snap()['names'])
        a.key(27)

    def check_folder_views(a):
        pics = WORK / 'fv' / 'Pictures'
        vac = pics / 'Vacation'
        proj = WORK / 'fv' / 'Projects'
        src = proj / 'App' / 'src'
        tex = proj / 'App' / 'Textures'
        other = WORK / 'fv' / 'Other'

        # 1. Start in Pictures at default (Medium icons = 3, Name asc)
        s = a.wait_ready()
        assert s['zoom'] == 3 and s['sort_key'] == 0 and s['sort_desc'] == 0, s
        assert s['view_own'] == 0 and s['view_diff_default'] == 0, s
        # Open View Options on default folder -> neither Set as Default nor Reset shows
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        s = a.snap()
        assert s['view_default_btn'][2] == 0 and s['view_reset_btn'][2] == 0, s
        a.key(27)
        a.until('View options did not close', lambda: a.snap()['popups'] == 0)

        # 2. Set Pictures to Large icons (stop 4) -> own=1, diff=1, both buttons visible
        vs.set_stop(a, 4)
        s = a.snap()
        assert s['zoom'] == 4 and s['view_own'] == 1 and s['view_diff_default'] == 1, s
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        time.sleep(.2)
        s = a.snap()
        assert s['view_default_btn'][2] > 40 and s['view_reset_btn'][2] > 30, s
        shutil.copyfile(str(a.base) + '.png', FINAL / f'popover-custom-{a.theme}.png')
        a.key(27)
        a.until('View options did not close', lambda: a.snap()['popups'] == 0)

        # 3. Subfolder Pictures\Vacation inherits Large icons (own=0, diff=1)
        s = navigate_via_ctrl_l(a, vac)
        assert s['zoom'] == 4 and s['view_own'] == 0 and s['view_diff_default'] == 1, s
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        s = a.snap()
        assert s['view_default_btn'][2] > 40 and s['view_reset_btn'][2] == 0, f'Inherited folder should show Set as Default only: {s}'
        a.key(27)
        a.until('View options did not close', lambda: a.snap()['popups'] == 0)

        # 4. Projects is unaffected (still default Medium = 3); switch Projects to Details (Ctrl+2) + Sort by Size descending
        s = navigate_via_ctrl_l(a, proj)
        assert s['zoom'] == 3 and s['view_own'] == 0 and s['view_diff_default'] == 0, s
        a.key(50, (17,))   # Ctrl+2 -> Details
        a.until('Projects did not switch to Details', lambda: a.snap()['zoom'] == 0 and a.snap()['view'] == 1)
        # Click Size header via View Options menu (or sort via View Options arrow keys: Down to Size)
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        a.key(40); a.key(40); a.key(13)   # Name -> Size -> Enter (closes menu)
        a.until('Sort did not change to Size', lambda: a.snap()['sort_key'] == 1 and a.snap()['popups'] == 0)
        a.click(*a.header_icon(0))
        a.until('View options did not reopen', lambda: a.snap()['popups'] >= 1)
        a.key(40); a.key(40); a.key(40); a.key(40); a.key(40); a.key(13)   # Name -> Size -> Modified -> Type -> Reversed Order -> Enter
        a.until('Sort did not reverse', lambda: a.snap()['sort_desc'] == 1 and a.snap()['popups'] == 0)

        # 5. Projects\App\src inherits Details + Size descending
        s = navigate_via_ctrl_l(a, src)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1 and s['view_own'] == 0, s

        # 6. Projects\App\Textures overrides to Extra Large (stop 5) + Name ascending
        s = navigate_via_ctrl_l(a, tex)
        assert s['zoom'] == 0, s
        vs.set_stop(a, 5)
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        a.key(40); a.key(13)   # Name (closes menu)
        a.until('Textures sort did not switch to Name', lambda: a.snap()['sort_key'] == 0 and a.snap()['popups'] == 0)
        a.click(*a.header_icon(0))
        a.until('View options did not reopen', lambda: a.snap()['popups'] >= 1)
        a.key(40); a.key(40); a.key(40); a.key(40); a.key(40); a.key(13)   # Reversed Order (off)
        a.until('Textures sort did not unreverse', lambda: a.snap()['sort_desc'] == 0 and a.snap()['popups'] == 0)

        # Back to src -> Details + Size desc; to Pictures -> Large + Name asc
        s = navigate_via_ctrl_l(a, src)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1, s
        s = navigate_via_ctrl_l(a, pics)
        assert s['zoom'] == 4 and s['sort_key'] == 0 and s['sort_desc'] == 0, s

        # 7. Restart persistence (same APPDATA, view='saved')
        a.restart()
        s = a.wait_ready()
        assert s['path'].lower() == str(pics).lower() and s['zoom'] == 4 and s['sort_key'] == 0 and s['sort_desc'] == 0, s
        s = navigate_via_ctrl_l(a, src)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1, s
        s = navigate_via_ctrl_l(a, tex)
        assert s['zoom'] == 5 and s['sort_key'] == 0 and s['sort_desc'] == 0 and s['view_own'] == 1, s

        # 8. Click Reset on Textures -> falls back to Projects' Details + Size desc
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        rb = a.snap()['view_reset_btn']
        assert rb[2] > 30, f'No Reset button on overridden folder: {rb}'
        a.click(*rect_center(rb))
        a.until('Reset did not restore inherited view/sort',
                lambda: a.snap()['zoom'] == 0 and a.snap()['sort_key'] == 1 and a.snap()['sort_desc'] == 1 and a.snap()['view_own'] == 0)
        a.key(27)
        a.until('View options did not close', lambda: a.snap()['popups'] == 0)

        # 9. Click Set as Default on Projects (Details + Size desc) -> Other gets Details + Size desc, Pictures keeps Large + Name asc
        s = navigate_via_ctrl_l(a, proj)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1 and s['view_diff_default'] == 1, s
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        db = a.snap()['view_default_btn']
        assert db[2] > 40, f'No Set as Default button: {db}'
        a.click(*rect_center(db))
        a.until('Set as Default did not clear diff/own', lambda: a.snap()['view_diff_default'] == 0 and a.snap()['view_own'] == 0)
        a.key(27)
        a.until('View options did not close', lambda: a.snap()['popups'] == 0)

        s = navigate_via_ctrl_l(a, other)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1 and s['view_own'] == 0, s
        s = navigate_via_ctrl_l(a, pics)
        # Pictures overrode view only (not sort), so it keeps Large icons while inheriting the new default sort
        assert s['zoom'] == 4 and s['sort_key'] == 1 and s['sort_desc'] == 1 and s['view_own'] == 1, s

        # Verify no hidden dotfiles were dropped inside any user folder
        for folder in (pics, vac, proj, src, tex, other):
            for child in folder.iterdir():
                assert not child.name.startswith('.'), f'Unexpected dotfile created in user folder: {child}'

        # 10. S1 regression: double-clicking a subfolder from Details must NOT overwrite destination's saved sort
        dc_parent = WORK / 'fv' / 'DcParent'
        dc_child = dc_parent / 'DcChild'
        # Customize parent first (Details + Name asc), then child (Large + Modified desc) so child saves its own sort override
        s = navigate_via_ctrl_l(a, dc_parent)
        a.key(50, (17,))   # Ctrl+2 -> Details
        a.until('DcParent not Details', lambda: a.snap()['zoom'] == 0 and a.snap()['view'] == 1)
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        a.key(40); a.key(13)   # Name
        a.until('DcParent sort not Name', lambda: a.snap()['sort_key'] == 0 and a.snap()['popups'] == 0)
        if a.snap()['sort_desc'] != 0:
            a.click(*a.header_icon(0))
            a.until('View options did not reopen', lambda: a.snap()['popups'] >= 1)
            a.key(40); a.key(40); a.key(40); a.key(40); a.key(40); a.key(13)
        a.until('DcParent sort not Name asc', lambda: a.snap()['sort_key'] == 0 and a.snap()['sort_desc'] == 0)

        s = navigate_via_ctrl_l(a, dc_child)
        vs.set_stop(a, 4)
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        a.key(40); a.key(40); a.key(40); a.key(13)   # Modified
        a.until('DcChild sort not Modified', lambda: a.snap()['sort_key'] == 2 and a.snap()['popups'] == 0)
        if a.snap()['sort_desc'] != 1:
            a.click(*a.header_icon(0))
            a.until('View options did not reopen', lambda: a.snap()['popups'] >= 1)
            a.key(40); a.key(40); a.key(40); a.key(40); a.key(40); a.key(13)
        a.until('DcChild sort not Modified desc', lambda: a.snap()['sort_key'] == 2 and a.snap()['sort_desc'] == 1)

        s = navigate_via_ctrl_l(a, dc_parent)
        assert s['zoom'] == 0 and s['sort_key'] == 0 and s['sort_desc'] == 0, s

        # Double-click DcChild row (row 0) in Details view
        row = a.snap()['row']
        rx, ry = row[0] + 60, row[1] + 18
        a.click(rx, ry)
        time.sleep(.08)
        a.click(rx, ry)
        a.until('Double-click did not open DcChild',
                lambda: a.snap()['path'].lower() == str(dc_child).lower() and a.snap()['state'] == 1)
        time.sleep(.2)
        s = a.snap()
        assert s['zoom'] == 4 and s['sort_key'] == 2 and s['sort_desc'] == 1, f'Double-click from Details clobbered destination sort: {s}'
        # Navigate away and back to confirm saved sort survived on disk too
        navigate_via_ctrl_l(a, dc_parent)
        s = navigate_via_ctrl_l(a, dc_child)
        assert s['zoom'] == 4 and s['sort_key'] == 2 and s['sort_desc'] == 1, f'DcChild saved sort was lost after double-click: {s}'

    def check_hidden_tree(a):
        a.key(72, (17,))   # Ctrl+H -> show hidden
        def settled():
            s = a.snap()
            t = s['tree']
            if not (s['hidden'] == 1 and t['shown'] and t['open'] == 0):
                return False
            for it in t['items']:
                if it['n'] == 'NormalBig' and len(it['nr']) >= 2:
                    return True
            return False
        a.until('Disk Tree nested hidden items did not settle', settled, 15)
        time.sleep(.25)
        s = a.snap()
        shutil.copyfile(str(a.base) + '.png', FINAL / 'hidden-tree-dark.png')
        img = Image.open(str(a.base) + '.png')
        img.load()
        t = s['tree']
        bg = img.convert('RGB').getpixel((int(t['ox'] + 2), int(t['oy'] + 2)))

        def block_dist(rx, ry, rw, rh):
            # Sample the bottom half of the rect (away from top text label) to measure pure fill dimming
            box = (int(t['ox'] + rx + 8), int(t['oy'] + ry + rh * 0.55), int(t['ox'] + rx + rw - 8), int(t['oy'] + ry + rh - 8))
            return mean_bg_distance(img, box, bg)

        top_norm = next(it for it in t['items'] if it['n'] == 'top-normal.txt')
        top_hid = next(it for it in t['items'] if it['n'] == '.top-hidden.txt')
        d_tn = block_dist(top_norm['x'], top_norm['y'], top_norm['w'], top_norm['h'])
        d_th = block_dist(top_hid['x'], top_hid['y'], top_hid['w'], top_hid['h'])

        nb = next(it for it in t['items'] if it['n'] == 'NormalBig')
        n_vis = next(nr for nr in nb['nr'] if nr[4] == 300000)
        n_hid = next(nr for nr in nb['nr'] if nr[4] == 200000)
        d_nv = block_dist(n_vis[0], n_vis[1], n_vis[2], n_vis[3])
        d_nh = block_dist(n_hid[0], n_hid[1], n_hid[2], n_hid[3])
        img.close()
        assert d_th < d_tn * 0.80, f'Top-level hidden tree block not dimmed: {d_th:.1f} vs {d_tn:.1f}'
        assert d_nh < d_nv * 0.80, f'Nested hidden tree block not dimmed: {d_nh:.1f} vs {d_nv:.1f}'

    def check_popover_light(a):
        vs.set_stop(a, 4)
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        time.sleep(.2)
        s = a.snap()
        assert s['view_default_btn'][2] > 40 and s['view_reset_btn'][2] > 30, s
        shutil.copyfile(str(a.base) + '.png', FINAL / 'popover-custom-light.png')
        a.key(27)

    clear_settings()
    check('1-hidden-grid-dark', WORK / 'hidden', check_hidden_grid, view='grid', theme='dark')
    clear_settings()
    check('2-hidden-grid-light', WORK / 'hidden', check_hidden_grid, view='grid', theme='light')
    clear_settings()
    check('3-hidden-details-dark', WORK / 'hidden', check_hidden_details, view='list', theme='dark')
    clear_settings()
    check('4-hidden-details-light', WORK / 'hidden', check_hidden_details, view='list', theme='light')
    clear_settings()
    check('5-folder-views-flow', WORK / 'fv' / 'Pictures', check_folder_views, view='saved', theme='dark')
    clear_settings()
    check('6-popover-light', WORK / 'fv' / 'Pictures', check_popover_light, view='saved', theme='light')
    clear_settings()
    check('7-hidden-tree-dark', WORK / 'tree_hid', check_hidden_tree, view='tree', theme='dark')

    (WORK / 'results.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    return int(any(r['result'] != 'passed' for r in results))


def main():
    if '--inside' in sys.argv:
        os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))
        return inside()
    if WORK.exists():
        shutil.rmtree(WORK, ignore_errors=True)
    for d in ('tmp', 'appdata', 'final',
              'hidden/NormalFolder', 'hidden/.git', 'hidden/HiddenWinFolder',
              'fv/Pictures/Vacation', 'fv/Projects/App/src', 'fv/Projects/App/Textures', 'fv/Other',
              'fv/DcParent/DcChild', 'tree_hid/NormalBig'):
        (WORK / d).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(WORK / 'tmp'), TMP=str(WORK / 'tmp'))

    agents_dir = Path.home() / '.agents'
    gaming = str(agents_dir / 'tools' / 'gaming.py')
    rc = subprocess.run([sys.executable, gaming, 'check'],
                        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0)).returncode
    if rc == 3:
        subprocess.run([sys.executable, gaming, 'wait', '--cap', '60'], check=True,
                       creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    elif rc:
        return rc

    hid = WORK / 'hidden'
    (hid / 'readme.txt').write_text('hello\n', encoding='utf-8')
    (hid / '.env').write_text('SECRET=1\n', encoding='utf-8')
    (hid / 'secret.txt').write_text('win hidden\n', encoding='utf-8')
    (hid / 'گزارش.txt').write_text('normal persian\n', encoding='utf-8')
    (hid / '.مخفی.txt').write_text('hidden persian\n', encoding='utf-8')
    make_png(hid / 'photo.png', (40, 140, 230))
    make_png(hid / '.hidden-photo.png', (40, 140, 230))
    set_hidden_attr(hid / 'HiddenWinFolder')
    set_hidden_attr(hid / 'secret.txt')

    fv = WORK / 'fv'
    make_png(fv / 'Pictures' / 'sunset.png', (230, 110, 60))
    make_png(fv / 'Pictures' / 'Vacation' / 'beach.png', (40, 180, 190))
    (fv / 'Projects' / 'main.c').write_text('int main(void){return 0;}\n', encoding='utf-8')
    (fv / 'Projects' / 'README.md').write_text('# readme\n' * 80, encoding='utf-8')
    (fv / 'Projects' / 'App' / 'src' / 'core.c').write_text('void core(void){}\n', encoding='utf-8')
    (fv / 'Projects' / 'App' / 'src' / 'big.c').write_text('x' * 4000, encoding='utf-8')
    make_png(fv / 'Projects' / 'App' / 'Textures' / 'stone.png', (120, 130, 140))
    (fv / 'Other' / 'a.txt').write_text('a', encoding='utf-8')
    (fv / 'Other' / 'b.txt').write_text('b' * 2000, encoding='utf-8')
    (fv / 'DcParent' / 'DcChild' / 'one.txt').write_text('1', encoding='utf-8')
    (fv / 'DcParent' / 'DcChild' / 'two.txt').write_text('2' * 2000, encoding='utf-8')

    th = WORK / 'tree_hid'
    (th / 'top-normal.txt').write_bytes(b'n' * 350000)
    (th / '.top-hidden.txt').write_bytes(b'h' * 250000)
    (th / 'NormalBig' / 'visible-big.txt').write_bytes(b'v' * 300000)
    (th / 'NormalBig' / '.hidden-big.txt').write_bytes(b's' * 200000)

    sys.path.insert(0, str(agents_dir / 'source' / 'correct'))
    from hidden import popen
    with (WORK / 'smoke.log').open('wb') as out, (WORK / 'smoke.err').open('wb') as err:
        run = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], ROOT, dict(os.environ), b'', out, err)
        try:
            return run.wait(timeout=360)
        finally:
            run.close()


if __name__ == '__main__':
    raise SystemExit(main())

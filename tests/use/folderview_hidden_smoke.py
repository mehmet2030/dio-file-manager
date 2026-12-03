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


EXPECTED_PNGS = (
    'hidden-grid-dark.png',
    'hidden-grid-selected-dark.png',
    'hidden-grid-light.png',
    'hidden-grid-selected-light.png',
    'hidden-details-dark.png',
    'hidden-details-light.png',
    'popover-custom-dark.png',
    'popover-custom-light.png',
    'hidden-tree-dark.png',
)


FlapInterrupted = base.FlapInterrupted


def rect_center(r):
    return r[0] + r[2] / 2, r[1] + r[3] / 2


def run_on_flap(a, fn, *, cleanup=None, attempts=3):
    return a.retry_on_flap(fn, cleanup=cleanup, attempts=attempts)


def close_view_options(a):
    def step(_):
        if a.snap()['popups'] > 0:
            a.key(27)
        a.until('View options did not close', lambda: a.snap()['popups'] == 0)
    run_on_flap(a, step)


def inspect_view_options(a, check_fn, save_dest=None):
    def step(flaps0):
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        if save_dest:
            time.sleep(.2)
        s = a.snap()
        if a.flaps != flaps0:
            raise FlapInterrupted()
        check_fn(s)
        if save_dest:
            save_png(a, save_dest, snap_state=s)
        return s
    s = run_on_flap(a, step, cleanup=lambda: close_view_options(a))
    close_view_options(a)
    return s


def pick_view_option(a, downs, what, cond):
    def step(flaps0):
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        if a.flaps != flaps0:
            raise FlapInterrupted()
        for _ in range(downs):
            if a.is_minimized() or a.flaps != flaps0:
                a.wait_unminimized()
                raise FlapInterrupted()
            a.key(40)
        if a.is_minimized() or a.flaps != flaps0:
            a.wait_unminimized()
            raise FlapInterrupted()
        a.key(13)
        a.until(what, cond)
    run_on_flap(a, step, cleanup=lambda: close_view_options(a))


def click_view_button(a, btn_key, min_w, what, cond):
    def step(flaps0):
        a.click(*a.header_icon(0))
        a.until('View options did not open', lambda: a.snap()['popups'] >= 1)
        s = a.snap()
        if a.flaps != flaps0:
            raise FlapInterrupted()
        btn = s[btn_key]
        assert btn[2] > min_w, f'No {btn_key} button: {btn}'
        a.click(*rect_center(btn))
        a.until(what, cond)
    run_on_flap(a, step, cleanup=lambda: close_view_options(a))
    close_view_options(a)


def set_hidden(a, want, what):
    def step(_):
        if a.snap()['hidden'] != want:
            a.key(72, (17,))   # Ctrl+H
        a.until(what, lambda: a.snap()['hidden'] == want)
    run_on_flap(a, step)


def save_png(a, dest, snap_state=None):
    from PIL import Image
    s = a.snap() if snap_state is None else snap_state
    shutil.copyfile(str(a.base) + '.png', dest)
    size = dest.stat().st_size
    assert size > 1000, f'Saved PNG too small ({size} B): {dest.name}'
    with Image.open(dest) as im:
        assert im.width > 0 and im.height > 0, f'Zero-dimension PNG ({im.size}): {dest.name}'
    return s


def navigate_via_ctrl_l(a, target_path):
    def step(flaps0):
        a.key(76, (17,))   # Ctrl+L
        a.until('Path bar did not focus', lambda: a.snap()['typing'])
        if a.flaps != flaps0:
            raise FlapInterrupted()
        a.key(65, (17,))   # Ctrl+A
        for ch in str(target_path):
            if a.is_minimized():
                a.wait_unminimized()
                raise FlapInterrupted()
            a.msg(0x102, ord(ch))
            time.sleep(.004)
        if a.flaps != flaps0:
            raise FlapInterrupted()
        a.key(13)   # Enter
        a.until(f'Did not navigate to {target_path}',
                lambda: (s := a.snap())['path'].lower() == str(target_path).lower() and s['state'] == 1)
        time.sleep(.15)
        return a.snap()

    def clean():
        if a.snap()['typing']:
            a.key(27)
            a.until('Path bar did not close', lambda: not a.snap()['typing'])

    return run_on_flap(a, step, cleanup=clean)


def run_search(a, query, what, cond):
    def step(flaps0):
        a.key(70, (17,))   # Ctrl+F
        a.until('Search box did not open', lambda: a.snap()['search'] == 1 and a.snap()['typing'])
        if a.flaps != flaps0:
            raise FlapInterrupted()
        for ch in query:
            if a.is_minimized():
                a.wait_unminimized()
                raise FlapInterrupted()
            a.msg(0x102, ord(ch))
            time.sleep(.01)
        if a.flaps != flaps0:
            raise FlapInterrupted()
        a.until(what, cond, 8)
        return a.snap()

    def clean():
        s = a.snap()
        if s['search'] or s['searching'] or s['typing']:
            a.key(27)
            a.until('Search did not close', lambda: not a.snap()['search'] and not a.snap()['searching'])

    return run_on_flap(a, step, cleanup=clean)


def close_search(a):
    def step(_):
        if a.snap()['search'] or a.snap()['searching']:
            a.key(27)
        a.until('Search did not close', lambda: not a.snap()['search'] and not a.snap()['searching'])
    run_on_flap(a, step)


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

    def check_hidden_grid(a):
        vs.set_stop(a, 4)   # Large icons (96 px)
        s0 = a.snap()
        assert '.git' not in s0['names'] and 'HiddenWinFolder' not in s0['names'] and '.env' not in s0['names'], s0['names']
        set_hidden(a, 1, 'Hidden items did not turn on')
        a.until('Hidden items did not appear', lambda: (s := a.snap())['hidden'] == 1 and '.git' in s['names'] and '.hidden-photo.png' in s['names'])
        time.sleep(.6)   # allow thumbnails to decode
        s = save_png(a, FINAL / f'hidden-grid-{a.theme}.png')
        img = Image.open(str(FINAL / f'hidden-grid-{a.theme}.png'))
        img.load()
        bg = img.convert('RGB').getpixel((int(s['row'][0] + 6), int(s['row'][1] + 6)))

        def tile_center(idx):
            x, y, w, h = s['row']
            cols = s['cols']
            cw = (w - 32) / cols
            cx = x + 16 + (idx % cols + 0.5) * cw
            cy = y + (idx // cols - s['first']) * h + 2 + (s['icon_px'] + 16) / 2
            return cx, cy

        def tile_icon_box(idx):
            cx, cy = tile_center(idx)
            r = int(s['icon_px'] * 0.45)
            return (int(cx - r), int(cy - r), int(cx + r), int(cy + r))

        def assert_folder_no_seams(image, idx, tag):
            cx, cy = tile_center(idx)
            sz = s['icon_px']
            rgb = image.convert('RGB')
            # Tab strip (0.20s) vs former tab/back-body overlap band (0.30s) must match flatly
            p_tab = rgb.getpixel((int(cx - sz * 0.26), int(cy - sz * 0.30)))
            p_ovl = rgb.getpixel((int(cx - sz * 0.26), int(cy - sz * 0.20)))
            d_tab = sum(abs(a - b) for a, b in zip(p_tab, p_ovl))
            assert d_tab <= 6, f'Folder tab overlap seam ({tag}): tab={p_tab} overlap={p_ovl} dist={d_tab}'
            # Front flap lower body (0.72s) vs bottom lip (0.83s) must stay a smooth gradient with no alpha step
            p_mid = rgb.getpixel((int(cx), int(cy + sz * 0.22)))
            p_bot = rgb.getpixel((int(cx), int(cy + sz * 0.33)))
            d_lip = sum(abs(a - b) for a, b in zip(p_mid, p_bot))
            assert d_lip <= 18, f'Folder bottom lip seam ({tag}): mid={p_mid} bot={p_bot} dist={d_lip}'

        names = s['names']
        # Compare normal vs hidden folder, normal vs hidden thumbnail, normal vs hidden file icon
        d_norm_dir = mean_bg_distance(img, tile_icon_box(names.index('NormalFolder')), bg)
        d_hid_dir = mean_bg_distance(img, tile_icon_box(names.index('.git')), bg)
        d_win_dir = mean_bg_distance(img, tile_icon_box(names.index('HiddenWinFolder')), bg)
        d_norm_img = mean_bg_distance(img, tile_icon_box(names.index('photo.png')), bg)
        d_hid_img = mean_bg_distance(img, tile_icon_box(names.index('.hidden-photo.png')), bg)
        assert_folder_no_seams(img, names.index('.git'), f'unselected-{a.theme}')
        assert_folder_no_seams(img, names.index('HiddenWinFolder'), f'win-hidden-{a.theme}')
        # Verify hidden folder tab matches exact 38% per-channel RGB composite of normal folder tab over bg
        rgb_img = img.convert('RGB')
        sz = s['icon_px']
        ncx, ncy = tile_center(names.index('NormalFolder'))
        hcx, hcy = tile_center(names.index('.git'))
        p_norm = rgb_img.getpixel((int(ncx - sz * 0.26), int(ncy - sz * 0.30)))
        p_hid = rgb_img.getpixel((int(hcx - sz * 0.26), int(hcy - sz * 0.30)))
        expected = tuple(round(bg[c] + (p_norm[c] - bg[c]) * 0.38) for c in range(3))
        max_err = max(abs(p_hid[c] - expected[c]) for c in range(3))
        assert max_err <= 4, f'Hidden folder tab RGB composite mismatch ({a.theme}): got {p_hid}, expected {expected} (norm={p_norm}, bg={bg})'
        img.close()
        assert d_hid_dir < d_norm_dir * 0.55, f'Hidden dot folder not dimmed enough ({a.theme}): {d_hid_dir:.1f} vs {d_norm_dir:.1f}'
        assert d_win_dir < d_norm_dir * 0.55, f'Hidden +H folder not dimmed enough ({a.theme}): {d_win_dir:.1f} vs {d_norm_dir:.1f}'
        assert d_hid_img < d_norm_img * 0.55, f'Hidden thumbnail not dimmed enough ({a.theme}): {d_hid_img:.1f} vs {d_norm_img:.1f}'

        # Select hidden folder first to verify zero seams over the active tile surface, then select hidden file
        git_idx = names.index('.git')
        def select_git(_):
            a.click(*vs.cell_xy(a, git_idx))
            a.until('Hidden folder not selected', lambda: a.snap()['selection'] == ['.git'])
        run_on_flap(a, select_git)
        s = a.snap()
        with Image.open(str(a.base) + '.png') as simg:
            assert_folder_no_seams(simg, git_idx, f'selected-{a.theme}')

        env_idx = names.index('.env')
        def select_env(_):
            a.click(*vs.cell_xy(a, env_idx))
            a.until('Hidden file not selected', lambda: a.snap()['selection'] == ['.env'])
        run_on_flap(a, select_env)
        save_png(a, FINAL / f'hidden-grid-selected-{a.theme}.png')

    def check_hidden_details(a):
        vs.set_stop(a, 0)   # Details
        set_hidden(a, 1, 'Hidden items did not turn on in Details')
        a.until('Hidden items did not appear in Details', lambda: (s := a.snap())['hidden'] == 1 and '.env' in s['names'])
        time.sleep(.2)
        s = save_png(a, FINAL / f'hidden-details-{a.theme}.png')
        img = Image.open(str(FINAL / f'hidden-details-{a.theme}.png'))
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
        d_hid_txt = mean_bg_distance(img, icon_box(names.index('secret.txt')), bg)
        d_plain = mean_bg_distance(img, icon_box(names.index('plain')), bg)
        d_dotfile = mean_bg_distance(img, icon_box(names.index('.env')), bg)
        img.close()
        assert d_hid_dir < d_norm_dir * 0.80, f'Details hidden folder not dimmed ({a.theme}): {d_hid_dir:.1f} vs {d_norm_dir:.1f}'
        assert d_hid_txt < d_norm_txt * 0.80, f'Details hidden file not dimmed ({a.theme}): {d_hid_txt:.1f} vs {d_norm_txt:.1f}'
        assert d_dotfile < d_plain * 0.80, f'Details dotfile not dimmed ({a.theme}): {d_dotfile:.1f} vs {d_plain:.1f}'

        # Search consistency: hidden dotfile hidden when Ctrl+H off, found when Ctrl+H on
        set_hidden(a, 0, 'Hidden not turned off')
        run_search(a, 'env', 'Search did not run while hidden off',
                   lambda: (s := a.snap())['searching'] and s['query'] == 'env' and s['state'] != 0)
        time.sleep(.3)
        s_off = a.snap()
        assert s_off['searching'] and '.env' not in s_off['names'], f'Dotfile leaked into search while hidden off: {s_off["names"]}'
        close_search(a)
        set_hidden(a, 1, 'Hidden not turned on')
        run_search(a, 'env', 'Dotfile not found in search while hidden on',
                   lambda: (s := a.snap())['searching'] and s['query'] == 'env' and '.env' in s['names'])
        close_search(a)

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
        def assert_no_buttons(sv):
            assert sv['view_default_btn'][2] == 0 and sv['view_reset_btn'][2] == 0, sv
        inspect_view_options(a, assert_no_buttons)

        # 2. Set Pictures to Large icons (stop 4) -> own=1, diff=1, both buttons visible
        vs.set_stop(a, 4)
        s = a.snap()
        assert s['zoom'] == 4 and s['view_own'] == 1 and s['view_diff_default'] == 1, s
        def assert_both_buttons(sv):
            assert sv['view_default_btn'][2] > 40 and sv['view_reset_btn'][2] > 30, sv
        inspect_view_options(a, assert_both_buttons, save_dest=FINAL / f'popover-custom-{a.theme}.png')

        # 3. Subfolder Pictures\Vacation inherits Large icons (own=0, diff=1)
        s = navigate_via_ctrl_l(a, vac)
        assert s['zoom'] == 4 and s['view_own'] == 0 and s['view_diff_default'] == 1, s
        def assert_default_only(sv):
            assert sv['view_default_btn'][2] > 40 and sv['view_reset_btn'][2] == 0, f'Inherited folder should show Set as Default only: {sv}'
        inspect_view_options(a, assert_default_only)

        # 4. Projects is unaffected (still default Medium = 3); switch Projects to Details (Ctrl+2) + Sort by Size descending
        s = navigate_via_ctrl_l(a, proj)
        assert s['zoom'] == 3 and s['view_own'] == 0 and s['view_diff_default'] == 0, s
        run_on_flap(a, lambda _: (a.key(50, (17,)), a.until('Projects did not switch to Details', lambda: a.snap()['zoom'] == 0 and a.snap()['view'] == 1)))
        # Sort by Size descending via View Options menu
        pick_view_option(a, 2, 'Sort did not change to Size', lambda: a.snap()['sort_key'] == 1 and a.snap()['popups'] == 0)
        pick_view_option(a, 5, 'Sort did not reverse', lambda: a.snap()['sort_desc'] == 1 and a.snap()['popups'] == 0)

        # 5. Projects\App\src inherits Details + Size descending
        s = navigate_via_ctrl_l(a, src)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1 and s['view_own'] == 0, s

        # 6. Projects\App\Textures overrides to Extra Large (stop 5) + Name ascending
        s = navigate_via_ctrl_l(a, tex)
        assert s['zoom'] == 0, s
        vs.set_stop(a, 5)
        pick_view_option(a, 1, 'Textures sort did not switch to Name', lambda: a.snap()['sort_key'] == 0 and a.snap()['popups'] == 0)
        pick_view_option(a, 5, 'Textures sort did not unreverse', lambda: a.snap()['sort_desc'] == 0 and a.snap()['popups'] == 0)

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
        click_view_button(
            a, 'view_reset_btn', 30, 'Reset did not restore inherited view/sort',
            lambda: (sv := a.snap())['zoom'] == 0 and sv['sort_key'] == 1 and sv['sort_desc'] == 1 and sv['view_own'] == 0,
        )

        # 9. Click Set as Default on Projects (Details + Size desc) -> Other gets Details + Size desc, Pictures keeps Large + Name asc
        s = navigate_via_ctrl_l(a, proj)
        assert s['zoom'] == 0 and s['sort_key'] == 1 and s['sort_desc'] == 1 and s['view_diff_default'] == 1, s
        click_view_button(
            a, 'view_default_btn', 40, 'Set as Default did not clear diff/own',
            lambda: (sv := a.snap())['view_diff_default'] == 0 and sv['view_own'] == 0,
        )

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
        run_on_flap(a, lambda _: (a.key(50, (17,)), a.until('DcParent not Details', lambda: a.snap()['zoom'] == 0 and a.snap()['view'] == 1)))
        pick_view_option(a, 1, 'DcParent sort not Name', lambda: a.snap()['sort_key'] == 0 and a.snap()['popups'] == 0)
        if a.snap()['sort_desc'] != 0:
            pick_view_option(a, 5, 'DcParent sort not ascending', lambda: a.snap()['sort_desc'] == 0 and a.snap()['popups'] == 0)
        a.until('DcParent sort not Name asc', lambda: a.snap()['sort_key'] == 0 and a.snap()['sort_desc'] == 0)

        s = navigate_via_ctrl_l(a, dc_child)
        vs.set_stop(a, 4)
        pick_view_option(a, 3, 'DcChild sort not Modified', lambda: a.snap()['sort_key'] == 2 and a.snap()['popups'] == 0)
        if a.snap()['sort_desc'] != 1:
            pick_view_option(a, 5, 'DcChild sort not descending', lambda: a.snap()['sort_desc'] == 1 and a.snap()['popups'] == 0)
        a.until('DcChild sort not Modified desc', lambda: a.snap()['sort_key'] == 2 and a.snap()['sort_desc'] == 1)

        s = navigate_via_ctrl_l(a, dc_parent)
        assert s['zoom'] == 0 and s['sort_key'] == 0 and s['sort_desc'] == 0, s

        # Double-click DcChild row (row 0) in Details view
        def dblclick_child(_):
            row = a.snap()['row']
            rx, ry = row[0] + 60, row[1] + 18
            a.click(rx, ry)
            time.sleep(.08)
            a.click(rx, ry)
            a.until('Double-click did not open DcChild',
                    lambda: (sv := a.snap())['path'].lower() == str(dc_child).lower() and sv['state'] == 1)
        run_on_flap(a, dblclick_child)
        time.sleep(.2)
        s = a.snap()
        assert s['zoom'] == 4 and s['sort_key'] == 2 and s['sort_desc'] == 1, f'Double-click from Details clobbered destination sort: {s}'
        # Navigate away and back to confirm saved sort survived on disk too
        navigate_via_ctrl_l(a, dc_parent)
        s = navigate_via_ctrl_l(a, dc_child)
        assert s['zoom'] == 4 and s['sort_key'] == 2 and s['sort_desc'] == 1, f'DcChild saved sort was lost after double-click: {s}'

    def check_hidden_tree(a):
        set_hidden(a, 1, 'Hidden items did not turn on in Disk Tree')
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
        s = save_png(a, FINAL / 'hidden-tree-dark.png')
        img = Image.open(str(FINAL / 'hidden-tree-dark.png'))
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
        def assert_both_buttons(sv):
            assert sv['view_default_btn'][2] > 40 and sv['view_reset_btn'][2] > 30, sv
        inspect_view_options(a, assert_both_buttons, save_dest=FINAL / 'popover-custom-light.png')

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

    # Verify every saved screenshot in FINAL is valid and non-empty (> 1000 B, non-zero dimensions)
    saved_pngs = sorted(FINAL.glob('*.png'))
    png_errors = []
    if not os.environ.get('USE_ONLY'):
        for name in EXPECTED_PNGS:
            if not (FINAL / name).exists():
                png_errors.append(f'Missing {name}')
    for p in saved_pngs:
        sz = p.stat().st_size
        if sz <= 1000:
            png_errors.append(f'{p.name}: too small ({sz} B)')
            continue
        with Image.open(p) as im:
            if im.width <= 0 or im.height <= 0:
                png_errors.append(f'{p.name}: zero size ({im.size})')
    if png_errors:
        results.append(dict(check='final-pngs', result='FAILED', reason='; '.join(png_errors)))
        print(json.dumps(results[-1]), flush=True)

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
    (hid / 'plain').write_text('SECRET=1\n', encoding='utf-8')
    (hid / 'secret.txt').write_text('hello\n', encoding='utf-8')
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

"""Menu lifetime and crash recovery regressions, entirely on a private desktop."""
import ctypes as C
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import time
import input_smoke as base

WORK = base.WORK

def menu_pick(a, downs=0):
    assert a.snap()['ctx']
    for _ in range(downs): a.key(40)
    a.key(13)

def centre(r):
    assert r[2] > 0 and r[3] > 0, r
    return r[0]+r[2]/2, r[1]+r[3]/2

def sidebar(a, name):
    row = next(r for r in a.snap()['sbrows'] if r['key'] == name)
    a.click(*centre(row['r']))
    return a.wait_ready()

def sibling_menus(folder):
    from shortcut_smoke import make_links
    recent = WORK/'recent-links'; recent.mkdir(exist_ok=True)
    target = folder/'a-folder'/'inside.txt'
    make_links([(recent/'inside.lnk', target)])
    os.environ['DFM_TEST_RECENT'] = str(recent)
    a = base.App('recent-location', folder, extra=('--loc','recent'))
    try:
        assert a.snap()['names'] == ['inside.txt']
        a.rclick(*a.cell_xy(0)); menu_pick(a,3)
        a.until('Recent location did not open', lambda: Path(a.snap()['path']) == target.parent and a.snap()['selection'] == [target.name])
    finally: a.close()
    a = base.App('search-location', folder)
    try:
        a.key(ord('F'),(17,))
        for ch in 'inside': a.msg(0x102,ord(ch))
        a.until('Search result missing', lambda: a.snap()['searching'] and a.snap()['names'] == [target.name], 12)
        a.rclick(*a.cell_xy(0)); menu_pick(a,3)
        a.until('Search location did not open', lambda: Path(a.snap()['path']) == target.parent and a.snap()['selection'] == [target.name] and not a.snap()['searching'])
    finally: a.close()
    a = base.App('star-unstar', folder)
    try:
        a.rclick(*a.cell_xy(1))
        for _ in range(3): a.key(38)
        a.key(13); sidebar(a,'starred')
        assert a.snap()['names'] == ['note-0.txt']
        a.rclick(*a.cell_xy(0))
        for _ in range(3): a.key(38)
        a.key(13)
        a.until('Unstar did not remove the item', lambda: a.snap()['count'] == 0)
    finally: a.close()
    fresh = WORK/'fresh-files'; fresh.mkdir(exist_ok=True)
    os.environ['DFM_TEST_FRESH_ONLY'] = str(fresh)
    a = base.App('fresh-open', fresh, extra=('--loc','fresh'))
    try:
        child = fresh/'new-folder'; child.mkdir(exist_ok=True)
        (child/'new.txt').write_text('fresh fixture')
        a.until('Fresh group missing', lambda: any(Path(g[0]) == child for g in a.snap()['fresh']), 15)
        index = next(i for i,g in enumerate(a.snap()['fresh']) if Path(g[0]) == child)
        x,y,w,h = a.snap()['row']
        a.rclick(x+100,y+(index+.5)*h); menu_pick(a,1)
        a.until('Fresh Open Folder did not navigate', lambda: a.snap()['loc'] == 0 and Path(a.snap()['path']) == child)
    finally: a.close()
    a = base.App('trash-and-sidebar', folder)
    victim = folder/'unique-crash-menu-trash.txt'; victim.write_text('restore me')
    try:
        a.key(0x74); a.until('Trash fixture missing', lambda: victim.name in a.snap()['names'])
        a.cell(a.snap()['names'].index(victim.name)); a.key(46)
        a.until('Trash job did not finish', lambda: not victim.exists() and not a.snap()['act'] & 2)
        sidebar(a,'trash')
        a.key(36)
        for _ in range(a.snap()['count']):
            if a.snap()['selection'] == [victim.name]: break
            a.key(39)
        else: raise AssertionError('Own Trash fixture missing')
        a.rclick(*a.cell_xy(a.snap()['cursor'])); a.key(27)
        a.rclick(a.snap()['vw']-40,a.snap()['vh']-160)
        assert a.snap()['ctx']
        # Click the second row; only open confirmation, never empty the real Recycle Bin.
        a.click(a.snap()['vw']-100,a.snap()['vh']-106)
        assert a.snap()['views'] & 2
        a.key(27)
        a.key(36)
        for _ in range(a.snap()['count']):
            if a.snap()['selection'] == [victim.name]: break
            a.key(39)
        else: raise AssertionError('Own Trash fixture missing after background menu')
        x,y = a.cell_xy(a.snap()['cursor'])
        a.rclick(x,y); a.click(x+40,y+18)
        a.until('Trash item menu did not restore', victim.exists, 10)
        a.close(); a = base.App('sidebar-remove',folder)
        a.key(ord('D'),(17,))
        row=next(r for r in a.snap()['sbrows'] if r['key'] == str(folder))
        a.rclick(*centre(row['r'])); a.click(*centre(a.snap()['sbmenu']['remove']))
        assert not any(r['key'] == str(folder) for r in a.snap()['sbrows'])
    finally: a.close()
    parent=WORK/'path-menu'; parent.mkdir(exist_ok=True)
    for name in ('a','b'): (parent/name).mkdir(exist_ok=True)
    a = base.App('path-submenu', parent/'b')
    try:
        a.click(*centre(a.snap()['path_submenu']))
        a.key(40); a.key(13)
        a.until('Path submenu did not navigate', lambda: Path(a.snap()['path']) == parent/'a')
        a.click(*centre(a.snap()['path_submenu'])); a.key(27)
    finally: a.close()
    print('PASS Recent/Search location, Unstar, Fresh Open Folder, Trash item/background, sidebar Remove, path submenu', flush=True)

def menu_regressions():
    folder = WORK / 'menu-files'
    folder.mkdir(exist_ok=True)
    child = folder / 'a-folder'
    child.mkdir(exist_ok=True)
    (child/'inside.txt').write_text('x'*1024)
    for i in range(12): (folder / f'note-{i}.txt').write_text('fixture')
    for view, extra in [('grid', ()), ('list', ()), ('tree', ())]:
        for keyboard in (False, True):
            a = base.App(f'open-{view}-{bool(extra)}-{keyboard}', folder, view=view, extra=extra)
            try:
                s = a.snap()
                if view == 'tree':
                    a.until('Tree not ready', lambda: bool(a.snap()['tree']['items']))
                    t = a.snap()['tree']
                    r = next(i for i in t['items'] if i['n'] == child.name)
                    x,y = t['ox']+r['x']+r['w']/2,t['oy']+r['y']+14
                elif view == 'list': x,y = s['row'][0]+100, s['row'][1]+18
                else: x,y = a.cell_xy(0)
                a.rclick(x,y)
                if keyboard: menu_pick(a, 1)
                else:
                    a.click(x+40,y+18)
                a.until('Open did not navigate', lambda: Path(a.snap()['path']) == child)
                assert a.snap()['selected'] == 0
                a.rclick(a.snap()['vw']-40, a.snap()['vh']-50)
                assert a.snap()['ctx']
                a.key(27)
            finally: a.close()
    a = base.App('queued-selection', folder)
    try:
        with base.preserved_clipboard(a.hwnd):
            a.cell(1)
            a.keys((17,))
            for k in (65,67):
                base.U.PostMessageW(a.hwnd, 0x100, k, 1)
                base.U.PostMessageW(a.hwnd, 0x101, k, 0xC0000001)
            time.sleep(.5); a.keys(())
            assert a.snap()['selected'] == 13
            assert base.U.OpenClipboard(a.hwnd)
            try:
                base.U.GetClipboardData.restype = C.c_void_p
                h = base.U.GetClipboardData(15)
                shell = C.WinDLL('shell32')
                shell.DragQueryFileW.argtypes = [C.c_void_p,C.c_uint,C.c_wchar_p,C.c_uint]
                assert h and shell.DragQueryFileW(h,0xffffffff,None,0) == 13
            finally: base.U.CloseClipboard()
    finally: a.close()
    sibling_menus(folder)
    print('PASS menu Open and queued selection', flush=True)


def rect_click(a, key):
    r = a.snap()['crash'][key]
    assert r[2] > 0 and r[3] > 0, (key, r)
    a.click(r[0]+r[2]/2,r[1]+r[3]/2)

def main_menu(a):
    r = a.snap()['menu_button']
    a.click(r[0]+r[2]/2,r[1]+r[3]/2)

def open_report(a):
    main_menu(a)
    a.key(38); a.key(38); a.key(13)
    a.until('Crash dialog missing', lambda: a.snap()['crash']['open'])

def toast_report(a):
    s = a.snap()
    assert s['crash']['toast']
    x,y,w,h = s['toast_rect']
    a.click(x+w-84,y+h/2)
    a.until('Report toast action did not open dialog', lambda: a.snap()['crash']['open'])

def recovery_claim(path, saved, folder):
    path.write_bytes(saved)
    a = base.App('claim-first',folder)
    claimed = path.with_name(f'last-crash-view.{a.proc.pid}.txt')
    try:
        a.until('First window did not claim report', lambda: a.snap()['crash']['toast'])
        assert not path.exists() and claimed.read_bytes() == saved
        b = base.App('claim-second',folder)
        try:
            assert not b.snap()['crash']['available'] and not b.snap()['crash']['toast']
            main_menu(b); assert len(b.snap()['menu_rows']) == 7
            assert not path.with_name(f'last-crash-view.{b.proc.pid}.txt').exists()
        finally: b.close()
        assert claimed.read_bytes() == saved and a.snap()['crash']['available']
        toast_report(a); rect_click(a,'dismiss')
        assert not claimed.exists()
    finally: a.close()
    print('PASS two-window claim isolation and arrival Report action',flush=True)

def update_deferral(path, saved, folder):
    from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
    import threading
    tag = 'v99.0.0'
    class Feed(BaseHTTPRequestHandler):
        def log_message(self, *_): pass
        def do_GET(self):
            data = json.dumps({'tag_name':tag,'draft':False,'prerelease':False,
                'html_url':'https://github.com/omid3098/dio-file-manager/releases/tag/'+tag,
                'assets':[{'name':'dio-file-manager.exe','size':base.EXE.stat().st_size,
                'digest':'sha256:'+'0'*64,'browser_download_url':origin+'/asset'}]}).encode()
            self.send_response(200); self.send_header('Content-Length',str(len(data)))
            self.end_headers(); self.wfile.write(data)
    server = ThreadingHTTPServer(('127.0.0.1',0),Feed)
    origin = f'http://127.0.0.1:{server.server_port}'
    thread = threading.Thread(target=server.serve_forever,daemon=True); thread.start()
    os.environ['DFM_TEST_UPDATE_FEED'] = origin+'/releases/latest'
    path.write_bytes(saved)
    a = None
    state = path.with_name('update.txt')
    try:
        a = base.App('update-deferral',folder)
        a.until('Crash notice missing',lambda: a.snap()['crash']['toast'])
        a.until('Update did not arrive behind crash notice',lambda: a.snap()['update']['state'] == 2,12)
        def deferred():
            s = a.snap()
            assert s['update_notice'] and s['update_offered'] == '' and not s['update_toast'], s
            assert not state.exists() or f'notified {tag}' not in state.read_text()
        assert a.snap()['crash']['toast']
        deferred(); toast_report(a); deferred()
        a.key(27)
        a.until('Deferred update toast was consumed',lambda: a.snap()['update_toast'])
        assert a.snap()['update_offered'] == tag
        a.until('Update notice was not persisted after delivery',lambda: state.exists() and f'notified {tag}' in state.read_text())
    finally:
        if a: a.close()
        os.environ.pop('DFM_TEST_UPDATE_FEED',None)
        server.shutdown(); server.server_close(); thread.join()
    print('PASS update toast deferral preserves offered/notified until crash notice closes',flush=True)

def recovery():
    import shutil
    profile = WORK/'appdata'
    canary = WORK/'private_ascii_canary_99'/'\u067e\u0648\u0634\u0647_\u0645\u062d\u0631\u0645\u0627\u0646\u0647_canary_99'
    canary.mkdir(parents=True,exist_ok=True)
    (canary/'secret.txt').write_text('private content')
    path = profile/'dio-file-manager/last-crash.txt'
    probe = base.App('version-probe',canary)
    version = probe.snap()['build_version']; probe.close()
    reports = []
    for kind in ('ui','worker'):
        proc = subprocess.Popen([str(base.EXE),'--path',str(canary),'--test-state',str(WORK/('crash-'+kind))],cwd=base.ROOT,env=dict(os.environ,APPDATA=str(profile),DFM_TEST_CRASH=kind),creationflags=subprocess.CREATE_NO_WINDOW)
        assert proc.wait(timeout=15) & 0xffffffff == 0xC0000005
        text = path.read_text(encoding='ascii')
        assert f'version={version}\n' in text and 'exception=0xC0000005' in text
        assert f'thread={kind}' in text
        assert 'pdb_guid=' in text and 'crumb=' in text and 'fault_ip=dio-file-manager.exe+0x' in text
        for token in ('private_ascii_canary_99','canary_99','secret.txt',str(canary),os.environ.get('USERNAME','NO_USER')): assert token not in text, token
        captured = WORK/f'captured-{kind}.txt'; captured.write_text(text,encoding='ascii'); reports.append(captured)
        result = subprocess.run([sys.executable,str(base.ROOT/'tools/symbolize.py'),str(captured),str(base.EXE.with_suffix('.pdb'))],capture_output=True,text=True,creationflags=subprocess.CREATE_NO_WINDOW)
        (WORK/f'symbolize-{kind}.txt').write_text(result.stdout+result.stderr,encoding='utf-8')
        fault_line = next(i for i,line in enumerate((base.ROOT/'src/crash.c').read_text().splitlines(),1) if '*p = 1; return 0;' in line)
        assert result.returncode == 0 and re.search(r'fault_ip: .* test_crash_av \(.*[\\/]crash\.c:'+str(fault_line)+r'\)',result.stdout), result.stdout+result.stderr
    saved = reports[-1].read_bytes()
    recovery_claim(path,saved,canary)
    update_deferral(path,saved,canary)
    shots = Path(os.environ.get('DFM_CRASH_SHOTS',WORK/'shots')); shots.mkdir(parents=True,exist_ok=True)
    for theme in ('light','dark'):
        for size in ('1280x800','360x280'):
            path.write_bytes(saved)
            a = base.App(f'recover-{theme}-{size}',canary,theme=theme,extra=('--size',size))
            try:
                a.until('Arrival toast missing',lambda: a.snap()['crash']['toast'])
                def picture(name):
                    time.sleep(.35); a.snap(); shutil.copyfile(str(a.base)+'.png',shots/f'{name}-{theme}-{size}.png')
                zv0 = a.snap()['zv']
                picture('arrival'); main_menu(a); a.key(38); a.key(38)
                opened = Path(str(a.base)+'.opened')
                assert a.snap()['selected'] == 0 and not opened.exists()
                a.msg(0x102,ord('x')); a.key(46)
                a.keys((17,)); a.msg(0x20A,(120<<16)|8); a.keys(())
                assert a.snap()['query'] == '' and a.snap()['selected'] == 0 and (canary/'secret.txt').exists()
                picture('menu'); a.key(13)
                a.until('Crash dialog missing',lambda: a.snap()['crash']['open']); time.sleep(.45); picture('dialog')
                assert a.snap()['selected'] == 0 and not opened.exists()
                state = a.snap()
                for key in ('copy','open_file','dismiss'):
                    x,y,w,h = state['crash'][key]
                    assert w > 0 and h > 0 and x >= 0 and y >= 0 and x+w <= state['vw']+1 and y+h <= state['vh']+1, (size,key,state['crash'])
                a.key(27); time.sleep(.15)
                assert abs(a.snap()['zv'] - zv0) < 0.01, ('Ctrl+wheel leaked past open menu', zv0, a.snap()['zv'])
                a.cell(0)
                assert a.snap()['selected'] == 1 and a.snap()['selection'] == ['secret.txt']
                open_report(a); a.key(46); a.msg(0x102,ord('x'))
                assert (canary/'secret.txt').exists() and a.snap()['query'] == ''
                rect_click(a,'open_file'); assert 'last-crash-view.' in Path(str(a.base)+'.opened').read_text(encoding='utf-8')
                with base.preserved_clipboard(a.hwnd):
                    assert base.U.OpenClipboard(None)
                    try:
                        rect_click(a,'copy'); assert a.snap()['crash']['open'] and a.snap()['crash']['available']
                    finally: base.U.CloseClipboard()
                    rect_click(a,'copy'); assert not a.snap()['crash']['available']
                    base.U.GetClipboardData.restype = C.c_void_p
                    assert base.U.OpenClipboard(a.hwnd)
                    try:
                        h = base.U.GetClipboardData(13)
                        base.K.GlobalLock.argtypes=[C.c_void_p]; base.K.GlobalLock.restype=C.c_void_p
                        ptr=base.K.GlobalLock(h); assert C.wstring_at(ptr) == saved.decode('ascii')
                        base.K.GlobalUnlock.argtypes=[C.c_void_p]; base.K.GlobalUnlock(h)
                    finally: base.U.CloseClipboard()
            finally: a.close()
    path.write_bytes(saved); a = base.App('dismiss-report',canary)
    try:
        open_report(a); rect_click(a,'dismiss'); assert not a.snap()['crash']['available']
    finally: a.close()
    a = base.App('silent-second-launch',canary)
    try:
        assert not a.snap()['crash']['available'] and not a.snap()['crash']['toast']
        main_menu(a); assert len(a.snap()['menu_rows']) == 7
    finally: a.close()
    blocked = WORK/'unwritable-profile'; blocked.mkdir(exist_ok=True)
    (blocked/'dio-file-manager').write_text('directory deliberately blocked')
    proc = subprocess.Popen([str(base.EXE),'--path',str(canary),'--test-state',str(WORK/'blocked')],cwd=base.ROOT,env=dict(os.environ,APPDATA=str(blocked),DFM_TEST_CRASH='ui'),creationflags=subprocess.CREATE_NO_WINDOW)
    assert proc.wait(timeout=15) & 0xffffffff == 0xC0000005
    print('PASS UI/worker AV, privacy, symbols, recovery, clipboard retry, dismiss, quiet launch, unwritable destination',flush=True)

def inside():
    menu_regressions()
    recovery()
    return 0

def main():
    WORK.mkdir(parents=True,exist_ok=True)
    (WORK/'appdata').mkdir(exist_ok=True)
    if '--inside' in sys.argv: return inside()
    code = subprocess.run([sys.executable,r'C:\Users\Omid\.agents\tools\gaming.py','check'],creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if code: return code
    sys.path.insert(0,r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (WORK/'crash.log').open('wb') as out, (WORK/'crash.err').open('wb') as err:
        run = popen([sys.executable,str(Path(__file__).resolve()),'--inside'],base.ROOT,dict(os.environ),b'',out,err)
        try: return run.wait(timeout=600)
        finally: run.close()

if __name__ == '__main__': raise SystemExit(main())


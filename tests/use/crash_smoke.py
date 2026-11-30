"""Menu lifetime and crash recovery regressions, entirely on a private desktop."""
import ctypes as C
import json
import os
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
        assert result.returncode == 0 and 'test_crash_av' in result.stdout and 'crash.c:' in result.stdout, result.stdout+result.stderr
    saved = reports[-1].read_bytes()
    shots = Path(os.environ.get('DFM_CRASH_SHOTS',WORK/'shots')); shots.mkdir(parents=True,exist_ok=True)
    for theme in ('light','dark'):
        for size in ('1280x800','360x280'):
            path.write_bytes(saved)
            a = base.App(f'recover-{theme}-{size}',canary,theme=theme,extra=('--size',size))
            try:
                a.until('Arrival toast missing',lambda: a.snap()['crash']['toast'])
                def picture(name):
                    time.sleep(.35); a.snap(); shutil.copyfile(str(a.base)+'.png',shots/f'{name}-{theme}-{size}.png')
                picture('arrival'); main_menu(a); picture('menu')
                a.key(38); a.key(38); a.key(13)
                a.until('Crash dialog missing',lambda: a.snap()['crash']['open']); picture('dialog')
                state = a.snap()
                for key in ('copy','open_file','dismiss'):
                    x,y,w,h = state['crash'][key]
                    assert w > 0 and h > 0 and x >= 0 and y >= 0 and x+w <= state['vw']+1 and y+h <= state['vh']+1, (size,key,state['crash'])
                a.key(46); a.msg(0x102,ord('x'))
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


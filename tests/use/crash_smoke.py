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

def inside():
    menu_regressions()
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


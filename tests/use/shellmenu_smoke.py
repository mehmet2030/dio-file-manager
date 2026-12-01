"""Shell extension cascades, real Win32 input and real archives on a private desktop."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import zipfile
sys.stdout.reconfigure(encoding='utf-8',errors='backslashreplace')
sys.stderr.reconfigure(encoding='utf-8',errors='backslashreplace')

os.environ.setdefault('DFM_USE_WORK', str(Path(__file__).resolve().parents[2]/'.agent-work/shellmenu'))
from input_smoke import App, ROOT, WORK, U, K
from actions_smoke import Probe, windows, desktop, close_native

SHOTS = Path(os.environ.get('DFM_SHELL_SHOTS', WORK/'shots'))
RESULTS = []

def snap(a):
    return a.snap()['cascades']

def highlight(a, label, depth=0):
    for _ in range(132):
        levels = snap(a)
        assert len(levels) > depth, (label,levels)
        level = levels[depth]
        if level['highlight'] >= 0 and level['rows'][level['highlight']]['label'] == label:
            return level['rows'][level['highlight']]
        a.key(40)
    raise AssertionError(('Row missing',label,levels))

def hover(a, label, depth=0):
    row = highlight(a,label,depth)
    x,y,w,h = row['r']
    a.msg(0x200,0,a.point(x+w/2,y+h/2))
    time.sleep(.28)

def capture(a, name):
    a.snap()
    dest=SHOTS/(name+'.png'); dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(str(a.base)+'.png',dest)
    return str(dest)

def ready_shell(a, depth):
    def ready():
        levels=snap(a)
        return len(levels)>depth and levels[depth]['rows'] and levels[depth]['rows'][0]['label'] != 'Loading…'
    a.until('Shell menu did not arrive',ready,8)

def more(a):
    highlight(a,'More Options'); a.key(39); ready_shell(a,1)

def shift_click(a, index=0):
    a.keys((16,)); a.rclick(*a.cell_xy(index)); a.keys(())
    ready_shell(a,0)

def deterministic(theme,size):
    os.environ['DFM_TEST_SHELL_MENU']='fixture'
    a=App(f'fixture-{theme}-{size}',WORK/'sandbox',theme=theme,extra=('--size',size))
    shots=[]
    try:
        a.wait_ready(); a.rclick(*a.cell_xy(0)); more(a)
        shots.append(capture(a,f'{theme}-{size}-more'))
        hover(a,'7-Zip',1); ready_shell(a,2)
        hover(a,'CRC SHA',2); ready_shell(a,3)
        shots.append(capture(a,f'{theme}-{size}-cascade'))
        # Deepest arrows skip disabled and separator rows, then restore one parent at a time.
        a.key(40); levels=snap(a); assert levels[3]['highlight'] in (0,2),levels
        a.key(40); assert snap(a)[3]['highlight'] in (2,3),snap(a)
        highlight(a,'More checks',3); a.key(13); ready_shell(a,4)
        assert len(snap(a)[4]['rows'])>20
        for _ in range(25):a.key(40)
        level=snap(a)[4]; row=level['rows'][level['highlight']]['r']; view=level['view']
        assert row[1]>=view[1]-1 and row[1]+row[3]<=view[1]+view[3]+1,(row,view)
        shots.append(capture(a,f'{theme}-{size}-scroll-persian'))
        a.key(37);assert len(snap(a))==4
        a.key(37); assert len(snap(a))==3
        a.key(27); assert len(snap(a))==2
        a.key(37); assert len(snap(a))==1
        a.key(27); assert not a.snap()['ctx']
        a.rclick(*a.cell_xy(0)); hover(a,'AI')
        a.until('AI hover did not open',lambda:len(snap(a))==2)
        shots.append(capture(a,f'{theme}-{size}-ai'))
        a.key(27); a.key(27)
        shift_click(a,1); assert a.snap()['selection']==['b-folder'],a.snap()['selection']
        shots.append(capture(a,f'{theme}-{size}-shift'))
        a.key(27)
        a.rclick(330 if size=='360x280' else 900,200 if size=='360x280' else 600); more(a)
        shots.append(capture(a,f'{theme}-{size}-background'))
        for _ in range(5): a.key(27)
        # An idle window should draw no frames and use no CPU once menu animations finish.
        time.sleep(1)
        frames=Path(str(a.base)+'.frames'); before=len(frames.read_bytes().splitlines())
        def cpu():
            values=(W.FILETIME*4)(); K.GetProcessTimes.argtypes=[W.HANDLE]+[C.POINTER(W.FILETIME)]*4
            assert K.GetProcessTimes(int(a.proc._handle),*[C.byref(values[i]) for i in range(4)])
            return sum((values[i].dwHighDateTime<<32)+values[i].dwLowDateTime for i in (2,3))
        c0=cpu(); time.sleep(1); c1=cpu(); after=len(frames.read_bytes().splitlines())
        assert after==before and c1==c0,(after-before,c1-c0)
        return dict(shots=shots,idle_frames=after-before,idle_cpu_percent=(c1-c0)/100000)
    finally:a.close()

def run_case(name,fn):
    started=time.monotonic()
    try:
        result=fn() or {}; RESULTS.append(dict(name=name,result='passed',seconds=round(time.monotonic()-started,2),**result))
        print('PASS',name,flush=True)
    except Exception as e:
        import traceback
        traceback.print_exc();RESULTS.append(dict(name=name,result='FAILED',error=str(e)));print('FAIL',name,e,flush=True)

def inside():
    for theme in ('light','dark'):
        for size in ('1280x800','360x280'):
            run_case(f'fixture-{theme}-{size}',lambda t=theme,s=size:deterministic(t,s))
    (WORK/'results.json').write_text(json.dumps(RESULTS,ensure_ascii=False,indent=2),encoding='utf-8')
    return int(any(r['result']!='passed' for r in RESULTS))

def main():
    for name in ('tmp','sandbox/a-folder','sandbox/b-folder','appdata'):(WORK/name).mkdir(parents=True,exist_ok=True)
    (WORK/'sandbox/a-folder/inside.txt').write_text('archive evidence',encoding='utf-8')
    os.environ.update(TEMP=str(WORK/'tmp'),TMP=str(WORK/'tmp'))
    if '--inside' in sys.argv:return inside()
    subprocess.run([sys.executable,r'C:\Users\Omid\.agents\tools\gaming.py','check'],check=True,creationflags=subprocess.CREATE_NO_WINDOW)
    sys.path.insert(0,r'C:\Users\Omid\.agents\source\correct')
    from hidden import popen
    with (WORK/'shellmenu.log').open('wb') as out,(WORK/'shellmenu.err').open('wb') as err:
        run=popen([sys.executable,str(Path(__file__).resolve()),'--inside'],ROOT,dict(os.environ),b'',out,err)
        try:return run.wait(timeout=1200)
        finally:run.close()

if __name__=='__main__':raise SystemExit(main())

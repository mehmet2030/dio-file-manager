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
from actions_smoke import Probe, windows, desktop, close_native, native_window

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
    rows=snap(a)[depth]['rows']
    assert all(r['label'] != 'Could not load options' for r in rows),rows
    assert all(bool(r['icon_gutter'])==any(x['icon'] for x in rows) for r in rows),rows

def more(a):
    highlight(a,'More Options'); a.key(39); ready_shell(a,1)

def shift_click(a, index=0):
    a.keys((16,)); a.rclick(*a.cell_xy(index)); a.keys(())
    ready_shell(a,0)

def real_shell(theme, size='1280x800'):
    os.environ.pop('DFM_TEST_SHELL_MENU',None)
    folder=WORK/f'real-{theme}-{size}'; folder.mkdir(exist_ok=True)
    for name in ('ascii-folder','پوشه تست','sendto-folder'):
        (folder/name).mkdir(exist_ok=True)
        (folder/name/'inside.txt').write_text('archive evidence',encoding='utf-8')
    a=App(f'real-{theme}-{size}',folder,theme=theme,extra=('--size',size))
    shots=[]; menus={}
    try:
        assert desktop(a.tid).startswith('correct-hidden-')
        a.rclick(*a.cell_xy(0)); more(a)
        menus['root']=[r['label'] for r in snap(a)[1]['rows']]
        shots.append(capture(a,f'real-{theme}-{size}-more'))
        highlight(a,'7-Zip',1); a.key(39); ready_shell(a,2)
        menus['7zip']=[r['label'] for r in snap(a)[2]['rows']]
        shots.append(capture(a,f'real-{theme}-{size}-7zip'))
        crc=next((r['label'] for r in snap(a)[2]['rows'] if 'CRC' in r['label'] and r['submenu']),None)
        if crc:
            highlight(a,crc,2); a.key(39); ready_shell(a,3)
        else:
            a.key(37); crc=next(r['label'] for r in snap(a)[1]['rows'] if 'CRC' in r['label'] and r['submenu'])
            highlight(a,crc,1); a.key(39); ready_shell(a,2)
        shots.append(capture(a,f'real-{theme}-{size}-crc'))
        for _ in range(6):a.key(27)
        if size=='1280x800':
            for name in ('ascii-folder','پوشه تست'):
                archive=folder/(name+'.zip');assert not archive.exists(),'Use a fresh DFM_USE_WORK for archive checks'
                a.rclick(*a.cell_xy(a.snap()['names'].index(name))); more(a)
                highlight(a,'7-Zip',1);a.key(39);ready_shell(a,2)
                label=next(r['label'] for r in snap(a)[2]['rows'] if '.zip"' in r['label'] and not r['label'].startswith('Compress and'))
                highlight(a,label,2);a.key(13)
                a.until('Real archive not created',archive.exists,20)
                def valid_archive():
                    try:
                        with zipfile.ZipFile(archive) as z:
                            return any(n.endswith('/inside.txt') or n=='inside.txt' for n in z.namelist()) and any(z.read(n)==b'archive evidence' for n in z.namelist() if n.endswith('inside.txt'))
                    except (OSError,zipfile.BadZipFile):return False
                a.until('Archive contents missing',valid_archive,20)
                a.until('Live watch did not show archive',lambda:archive.name in a.snap()['names'],15)
                shots.append(capture(a,f'real-{theme}-'+('persian' if name.startswith('پ') else 'ascii')+'-zip'))
            a.rclick(900,600);more(a)
            menus['background']=[r['label'] for r in snap(a)[1]['rows']]
            assert any(r.startswith('New') for r in menus['background']),menus
            shots.append(capture(a,f'real-{theme}-background'))
            new=next(r for r in menus['background'] if r.startswith('New'))
            highlight(a,new,1);a.key(39);ready_shell(a,2)
            levels=snap(a)
            root,left,new_menu=(l['rect'] for l in levels)
            assert left[0]+left[2]<root[0] and new_menu[0]+new_menu[2]<left[0],levels
            shots.append(capture(a,f'real-{theme}-background-new'))
            for _ in range(4):a.key(27)
        return dict(shots=shots,menus=menus)
    finally:a.close()

def real_shift_views():
    os.environ.pop('DFM_TEST_SHELL_MENU',None)
    evidence=[]
    for view,extra in (('grid',('--zoom','3')),('grid',('--zoom','1')),('list',('--zoom','0')),('tree',())):
        a=App('shift-'+str(len(evidence)),WORK/'sandbox',view=view,extra=extra)
        try:
            if view=='tree':
                a.until('Tree rectangles missing',lambda:len(a.snap()['tree']['items'])>=2,15)
                s=a.snap();item=next(r for r in s['tree']['items'] if r['n']=='b-folder')
                point=(s['tree']['ox']+item['x']+item['w']/2,s['tree']['oy']+item['y']+item['h']/2)
            elif view=='list' or extra==('--zoom','1'):
                x,y,w,h=a.snap()['row'];point=(x+100,y+1.5*h)
            else:point=a.cell_xy(1)
            a.key(36);a.keys((16,));a.rclick(*point);a.keys(());ready_shell(a,0)
            assert a.snap()['selection']==['b-folder'],a.snap()['selection']
            assert any(r['label']=='7-Zip' for r in snap(a)[0]['rows'])
            evidence.append(dict(view=view,extra=extra,tree=a.snap().get('tree'),shot=capture(a,'real-shift-'+str(len(evidence)))))
        finally:a.close()
    return dict(views=evidence)

def real_dialog_sendto():
    os.environ.pop('DFM_TEST_SHELL_MENU',None)
    folder=WORK/'real-dialog';folder.mkdir(exist_ok=True)
    for name in ('dialog-folder','sendto-folder'):
        (folder/name).mkdir(exist_ok=True);(folder/name/'inside.txt').write_text('archive evidence')
    a=App('real-dialog',folder)
    try:
        a.rclick(*a.cell_xy(0));more(a);highlight(a,'7-Zip',1);a.key(39);ready_shell(a,2)
        highlight(a,'Add to archive...',2);a.key(13)
        h,title,cls=native_window(a,lambda r:'Add to Archive' in r[1])
        assert desktop(U.GetWindowThreadProcessId(h,None))==desktop(a.tid)
        class GUI(C.Structure):
            _fields_=[('size',W.DWORD),('flags',W.DWORD),('active',W.HWND),('focus',W.HWND),('capture',W.HWND),('menu',W.HWND),('move',W.HWND),('caret',W.HWND),('rect',W.RECT)]
        info=GUI();info.size=C.sizeof(info)
        a.until('7-Zip dialog did not activate',lambda:U.GetGUIThreadInfo(U.GetWindowThreadProcessId(h,None),C.byref(info)) and info.active==h and bool(info.focus))
        a.rclick(*a.cell_xy(1));more(a)
        assert any(r['label']=='7-Zip' for r in snap(a)[1]['rows'])
        shot=capture(a,'real-dialog-new-menu')
        close_native(a,h)
        for _ in range(3):a.key(27)
        a.rclick(*a.cell_xy(a.snap()['names'].index('sendto-folder')));more(a)
        highlight(a,'Send to',1);a.key(39);ready_shell(a,2)
        send=[r['label'] for r in snap(a)[2]['rows']]
        compressed=next((x for x in send if 'zipped' in x.lower() or 'komprimiert' in x.lower()),None)
        if not compressed:return dict(dialog=title,dialog_active=True,desktop=desktop(a.tid),shot=shot,sendto='Compressed folder not present',sendto_rows=send)
        highlight(a,compressed,2);a.key(13)
        archive=folder/'sendto-folder.zip';a.until('SendTo ZIP missing',archive.exists,20)
        def contents():
            try:
                with zipfile.ZipFile(archive) as z:return any(n.endswith('inside.txt') for n in z.namelist())
            except (OSError,zipfile.BadZipFile):return False
        a.until('SendTo contents missing',contents,20)
        a.until('SendTo live watch missing',lambda:archive.name in a.snap()['names'],15)
        a.key(27)
        return dict(dialog=title,dialog_active=True,desktop=desktop(a.tid),shot=shot,sendto='passed',sendto_rows=send,zip_shot=capture(a,'real-sendto-zip'))
    finally:
        for h,title,cls in windows():
            if 'Add to Archive' in title:close_native(a,h)
        a.close()

def deterministic(theme,size):
    os.environ['DFM_TEST_SHELL_MENU']='fixture'
    a=App(f'fixture-{theme}-{size}',WORK/'sandbox',theme=theme,extra=('--size',size))
    shots=[]
    try:
        a.wait_ready(); a.rclick(*a.cell_xy(0)); more(a)
        shots.append(capture(a,f'{theme}-{size}-more'))
        hover(a,'7-Zip',1); ready_shell(a,2)
        if size=='1280x800':
            parent=snap(a)[1];child=snap(a)[2];r=parent['rows'][0]['r'];cr=child['rect']
            edge=r[0]+r[2]-52 if cr[0]>r[0] else r[0]+52
            a.msg(0x200,0,a.point(edge,r[1]+r[3]/2))
            a.msg(0x200,0,a.point(edge+(28 if cr[0]>r[0] else -28),r[1]+r[3]+3))
            time.sleep(.16)
            assert len(snap(a))==3 and snap(a)[1]['highlight']==0,'Diagonal grace closed child'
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
        # Sample after the full cascade closes, before the unrelated 30-second Trash badge refresh.
        a.msg(0x200,0,a.point(4,48));time.sleep(1)
        frames=Path(str(a.base)+'.frames'); before=len(frames.read_bytes().splitlines())
        def cpu(handle):
            values=(W.FILETIME*4)(); K.GetProcessTimes.argtypes=[W.HANDLE]+[C.POINTER(W.FILETIME)]*4
            assert K.GetProcessTimes(handle,*[C.byref(values[i]) for i in range(4)])
            return sum((values[i].dwHighDateTime<<32)+values[i].dwLowDateTime for i in (2,3))
        import psutil
        K.OpenProcess.argtypes=[W.DWORD,W.BOOL,W.DWORD]; K.OpenProcess.restype=W.HANDLE
        K.CloseHandle.argtypes=[W.HANDLE]
        helpers=[p for p in psutil.Process(a.proc.pid).children() if '--shell-menu' in p.cmdline()]
        assert helpers,'Shell helper missing before idle measurement'
        handles=[]
        try:
            for p in helpers:
                h=K.OpenProcess(0x1000,False,p.pid); assert h,C.get_last_error()
                handles.append((p.pid,h,cpu(h)))
            # Unrelated file-watch work is quantized to 15.625 ms; measure one core over five seconds.
            c0=cpu(int(a.proc._handle)); started=time.monotonic(); time.sleep(5)
            c1=cpu(int(a.proc._handle)); elapsed=time.monotonic()-started
            helper_ticks={pid:cpu(h)-ticks for pid,h,ticks in handles}
        finally:
            for _,h,_ in handles: K.CloseHandle(h)
        after=len(frames.read_bytes().splitlines()); percent=(c1-c0)/100000/elapsed
        assert after==before and percent<.5,(after-before,percent)
        assert all(ticks==0 for ticks in helper_ticks.values()),helper_ticks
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
        assert not a.snap()['ctx'],'Background menu remained open'
        return dict(shots=shots,idle_frames=after-before,idle_cpu_percent=percent,
                    idle_cpu_filetime=c1-c0,idle_seconds=elapsed,idle_helper_filetime=helper_ticks)
    finally:a.close()

def asynchronous():
    os.environ['DFM_TEST_SHELL_MENU']='slow'
    a=App('slow-helper',WORK/'sandbox')
    try:
        point=a.cell_xy(0)
        with Probe(a.hwnd) as probe:
            # PNG test-state capture runs on the UI thread; measure real input without capturing it.
            a.rclick(*point);time.sleep(1)
        assert probe.longest<.05,probe.longest
        more(a)
        for _ in range(3):
            a.key(27);a.key(27);a.rclick(*point);old=a.snap()['shell_session'];a.key(27)
            a.rclick(*a.cell_xy(1));assert a.snap()['shell_session']!=old
            more(a);assert a.snap()['selection']==['b-folder']
        a.path(WORK/'sandbox/a-folder');time.sleep(1)
        assert not a.snap()['ctx'] and not snap(a),'Navigation accepted stale shell result'
        return dict(wm_null_max_ms=probe.longest*1000,probes=probe.count)
    finally:a.close()

def starred_shell():
    import psutil
    os.environ.pop('DFM_TEST_SHELL_MENU',None)
    folder=WORK/'real-starred';folder.mkdir(exist_ok=True)
    (folder/'starred.txt').write_text('shell options from a virtual folder')
    a=App('real-starred',folder)
    def helpers():
        return {(p.pid,p.create_time()) for p in psutil.Process(a.proc.pid).children() if '--shell-menu' in p.cmdline()}
    try:
        a.rclick(*a.cell_xy(0));a.menu_choose('Star')
        row=next(r for r in a.snap()['sbrows'] if r['key']=='starred')['r']
        a.click(row[0]+row[2]/2,row[1]+row[3]/2);a.wait_ready()
        assert a.snap()['path']=='' and a.snap()['names']==['starred.txt'],a.snap()
        before=helpers();assert len(before)==1,before
        a.rclick(*a.cell_xy(0));more(a)
        assert any(r['label']=='7-Zip' for r in snap(a)[1]['rows'])
        shot=capture(a,'real-starred-more')
        a.key(27);a.key(27)
        shift_click(a)
        assert any(r['label']=='7-Zip' for r in snap(a)[0]['rows'])
        assert helpers()==before,'Virtual item failed or restarted the shell helper'
        direct=capture(a,'real-starred-shift')
        a.key(27);a.rclick(*a.cell_xy(0));a.menu_choose('Unstar')
        return dict(more='passed',shift='passed',helper_restarts=0,shots=[shot,direct])
    finally:a.close()

def leaf_hover():
    os.environ['DFM_TEST_SHELL_MENU']='fixture'
    a=App('leaf-hover',WORK/'sandbox')
    try:
        a.rclick(*a.cell_xy(0))
        copy=next(r for r in snap(a)[0]['rows'] if r['label']=='Copy')['r']
        highlight(a,'AI');a.key(39);assert len(snap(a))==2
        time.sleep(1)
        frames=Path(str(a.base)+'.frames');before=frames.read_text().splitlines()
        time.sleep(.25)
        assert frames.read_text().splitlines()==before,'Springs have not settled'
        x,y,w,h=copy
        a.msg(0x200,0,a.point(x+w/2,y+h/2))
        # No snapshots, redraws, WM_NULL, keyboard or further pointer events during dwell.
        time.sleep(.65)
        natural=frames.read_text().splitlines()[len(before):]
        ticks=[float(line.split()[0]) for line in natural]
        assert len(ticks)>=2 and .10<=ticks[-1]-ticks[0]<.5,('Missing autonomous dwell frame',ticks)
        assert len(snap(a))==1,'Stationary Copy hover left AI open'
        evidence=dict(stationary_close='passed',natural_frames=len(ticks),dwell_seconds=ticks[-1]-ticks[0],shot=capture(a,'leaf-hover-closed'))
        # Keep keyboard ownership until Right, then move inside the grace triangle.
        rows=snap(a)[0]['rows'];ai=next(r['r'] for r in rows if r['label']=='AI')
        below=next(r['r'] for r in rows if r['label']=='Move to Trash')
        apex=(ai[0]+20,ai[1]+ai[3]/2)
        a.msg(0x200,0,a.point(*apex));a.key(38);highlight(a,'AI')
        started=time.monotonic();a.msg(0x100,39,1);a.msg(0x101,39,0xC0000001)
        levels=snap(a);assert len(levels)==2
        child=levels[1]['rect'];x,y,w,h=below;point=(x+w-24,y+2)
        edge=child[0] if child[0]>apex[0] else child[0]+child[2]
        fraction=(point[0]-apex[0])/(edge-apex[0])
        assert 0<fraction<1 and apex[1]+fraction*(child[1]-8-apex[1])<point[1]<apex[1]+fraction*(child[1]+child[3]+8-apex[1]),(apex,point,child)
        before=frames.read_text().splitlines();a.msg(0x200,0,a.point(*point))
        entered=time.monotonic()-started;assert entered<.25,('Missed grace window',entered)
        time.sleep(.65)
        ticks=[float(line.split()[0]) for line in frames.read_text().splitlines()[len(before):]]
        assert len(ticks)>=3 and .10<=ticks[-1]-ticks[0]<.5,('Missing grace expiry frame',ticks)
        assert len(snap(a))==1,'Keyboard-open in-triangle stationary hover left AI open'
        evidence.update(keyboard_grace_close='passed',keyboard_grace_entry_seconds=entered,keyboard_grace_frames=ticks,keyboard_grace_shot=capture(a,'leaf-hover-keyboard-grace-closed'))
        # A lower leaf is visited after AI was already added to the closing frame.
        x,y,w,h=copy;a.msg(0x200,0,a.point(x+w/2,y+h/2));time.sleep(.05)
        highlight(a,'AI');a.key(39);assert len(snap(a))==2
        time.sleep(1)
        below=next(r for r in snap(a)[0]['rows'] if r['label']=='Move to Trash')['r']
        time.sleep(.5);before=frames.read_text().splitlines();time.sleep(.25)
        assert frames.read_text().splitlines()==before,'Springs have not settled'
        x,y,w,h=below;a.msg(0x200,0,a.point(x+w/2,y+h/2))
        time.sleep(.65)
        ticks=[float(line.split()[0]) for line in frames.read_text().splitlines()[len(before):]]
        assert len(ticks)>=3 and .10<=ticks[-2]-ticks[0]<.5 and ticks[-1]-ticks[-2]<.05,('Missing clean follow-up frame',ticks)
        assert len(snap(a))==1,'Stationary lower leaf left AI open'
        evidence.update(below_close='passed',below_frames=ticks,below_shot=capture(a,'leaf-hover-below-closed'))
        return evidence
    finally:a.close()

def sibling_return():
    os.environ['DFM_TEST_SHELL_MENU']='sibling-return'
    log=WORK/'sibling-return-expansions.txt';assert not log.exists()
    os.environ['DFM_TEST_SHELL_LOG']=str(log)
    a=App('sibling-return',WORK/'sandbox')
    try:
        shift_click(a);highlight(a,'A');a.key(39);ready_shell(a,1)
        highlight(a,'X',1);a.key(39)
        a.until('Slow X never started',lambda:log.exists() and 'expand 3' in log.read_text())
        a.key(37);highlight(a,'Y',1);a.key(39)
        assert snap(a)[2]['rows'][0]['label']=='Loading…'
        a.key(37);a.key(37);highlight(a,'B');a.key(39);ready_shell(a,1)
        assert snap(a)[1]['rows'][0]['label']=='B loaded'
        assert log.read_text().splitlines()==['expand 1','expand 3','expand 2'],'Y was not coalesced out of the pending queue'
        a.key(37);highlight(a,'A');a.key(39);ready_shell(a,1)
        highlight(a,'Y',1);a.key(39);ready_shell(a,2)
        assert snap(a)[2]['rows'][0]['label']=='Y loaded'
        first=list(log.read_text().splitlines())
        shot=capture(a,'slow-sibling-return-y-loaded')
        # Closing and reopening an unfulfilled child also permits a fresh request.
        a.key(37);highlight(a,'X',1);a.key(39);a.key(37)
        highlight(a,'X',1);a.key(39);ready_shell(a,2)
        assert snap(a)[2]['rows'][0]['label']=='X loaded'
        return dict(returned_y='Y loaded',expansions=first,reopened_pending_x='X loaded',shot=shot)
    finally:
        a.close();os.environ.pop('DFM_TEST_SHELL_LOG',None)

def disabled_rows():
    os.environ['DFM_TEST_SHELL_MENU']='disabled'
    a=App('disabled-submenu',WORK/'sandbox')
    try:
        shift_click(a);highlight(a,'7-Zip');a.key(39);ready_shell(a,1)
        rows=snap(a)[1]['rows']
        assert [r['label'] for r in rows]==['CRC SHA','Disabled','پوشه تست و یک نام فارسی خیلی طولانی برای بررسی نمایش منو','Option 5'],rows
        assert all(r['flags']&2 for r in rows if r['label']),rows
        return dict(named_disabled='passed',shot=capture(a,'named-disabled-submenu'))
    finally:a.close()

def reuse_and_limits():
    os.environ['DFM_TEST_SHELL_MENU']='changing'
    a=App('popup-reuse',WORK/'sandbox');labels=set();ids=set();slots=0
    try:
        for _ in range(36):
            shift_click(a);row=snap(a)[0]['rows'][0];labels.add(row['label']);ids.add(row['id'])
            highlight(a,row['label']);a.key(39);ready_shell(a,1);slots=max(slots,a.snap()['popup_slots'])
            a.key(27);a.key(27)
        assert len(labels)==36 and len(ids)==36 and slots<32,(labels,ids,slots)
    finally:a.close()
    os.environ['DFM_TEST_SHELL_MENU']='depth'
    a=App('depth-limit',WORK/'sandbox')
    try:
        shift_click(a);highlight(a,'7-Zip')
        for depth in range(1,6):a.key(39);ready_shell(a,depth)
        assert snap(a)[5]['rows'][0]['flags']&2
        r=snap(a)[5]['rows'][0]['r'];a.click(r[0]+r[2]/2,r[1]+r[3]/2)
        a.key(39);assert len(snap(a))==6,'Depth-limit container was invoked'
    finally:a.close()
    os.environ['DFM_TEST_SHELL_MENU']='empty'
    a=App('empty-refresh',WORK/'sandbox')
    try:
        shift_click(a);highlight(a,'7-Zip');a.key(39)
        a.until('Empty dynamic submenu never refreshed',lambda:len(snap(a))>1 and snap(a)[1]['rows'][0]['label']=='CRC SHA',5)
    finally:a.close()
    os.environ['DFM_TEST_SHELL_MENU']='lost-ack'
    log=WORK/'lost-ack-actions.txt';assert not log.exists()
    os.environ['DFM_TEST_SHELL_LOG']=str(log)
    a=App('lost-ack',WORK/'sandbox')
    try:
        shift_click(a);highlight(a,'Option 5');a.key(13)
        a.until('Lost ACK action was not invoked',log.exists)
        shift_click(a);time.sleep(.4)
        assert log.read_text()=='invoke\n','Lost ACK retried the action'
    finally:
        a.close();os.environ.pop('DFM_TEST_SHELL_LOG',None)
    return dict(distinct_labels=len(labels),distinct_widget_ids=len(ids),popup_slots=slots,depth_limit='passed',empty_refresh='passed',lost_ack='passed')

def run_case(name,fn):
    started=time.monotonic()
    try:
        result=fn() or {}; RESULTS.append(dict(name=name,result='passed',seconds=round(time.monotonic()-started,2),**result))
        print('PASS',name,flush=True)
    except Exception as e:
        import traceback
        traceback.print_exc();RESULTS.append(dict(name=name,result='FAILED',error=str(e)));print('FAIL',name,e,flush=True)

def inside():
    selected=os.environ.get('DFM_SHELL_CASES','fixture,real,shift,dialog,async,reuse,starred,leaf,disabled,sibling').split(',')
    for theme in ('light','dark'):
        for size in ('1280x800','360x280'):
            if 'fixture' in selected:run_case(f'fixture-{theme}-{size}',lambda t=theme,s=size:deterministic(t,s))
            if 'real' in selected:run_case(f'real-{theme}-{size}',lambda t=theme,s=size:real_shell(t,s))
    if 'shift' in selected:run_case('real-shift-views',real_shift_views)
    if 'dialog' in selected:run_case('real-dialog-sendto',real_dialog_sendto)
    if 'async' in selected:run_case('slow-helper-stale-responsiveness',asynchronous)
    if 'reuse' in selected:run_case('popup-reuse-depth-empty',reuse_and_limits)
    if 'starred' in selected:run_case('real-starred-shell',starred_shell)
    if 'leaf' in selected:run_case('stationary-leaf-hover',leaf_hover)
    if 'sibling' in selected:run_case('slow-sibling-switch-return',sibling_return)
    if 'disabled' in selected:run_case('named-disabled-submenu',disabled_rows)
    (WORK/'results.json').write_text(json.dumps(RESULTS,ensure_ascii=False,indent=2),encoding='utf-8')
    return int(any(r['result']!='passed' for r in RESULTS))

def main():
    for name in ('tmp','sandbox/a-folder','sandbox/b-folder','appdata'):(WORK/name).mkdir(parents=True,exist_ok=True)
    for name in ('a-folder','b-folder'):(WORK/'sandbox'/name/'inside.txt').write_text('archive evidence',encoding='utf-8')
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

"""Before first AI use, browsing and selection must not read AI settings or offer work.
No agent commands are configured. Only the empty picker is exercised after the idle check.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import time

os.environ.setdefault('DFM_USE_WORK', str(Path(__file__).resolve().parents[2] / '.agent-work/ai-idle'))
import input_smoke as base


def inside():
    fixture = base.WORK / 'fixture'
    fixture.mkdir(parents=True, exist_ok=True)
    (fixture / 'notes.txt').write_text('idle fixture', encoding='utf-8')
    (base.WORK / 'appdata/dio-file-manager').mkdir(parents=True, exist_ok=True)
    (base.WORK / 'appdata/dio-file-manager/agent.txt').write_text('agent=claude\nmodel=sonnet\n')
    os.environ.update(DFM_TEST_NO_AGENTS='1', DFM_TEST_FRESH_ONLY=str(fixture), DFM_TEST_GROWTH_ROOTS='')
    app = base.App('idle', fixture, view='list')
    try:
        initial = app.snap()['ghost']
        x, y, w, h = app.snap()['row']
        app.click(x + 80, y + h / 2)
        assert app.snap()['cursor'] == 0, 'fixture was not selected'
        time.sleep(5)
        selected = app.snap()['ghost']
        observed = {'initial': initial, 'selected': selected}
        (base.WORK / 'before-use.json').write_text(json.dumps(observed, indent=2), encoding='utf-8')
        assert not initial['loaded'] and not selected['loaded'], 'AI settings read before use'
        assert selected['why']['state'] == 0 and selected['runs'] == 0, 'AI offer or run before use'
        app.key(ord('R'), (17, 16))
        app.until('explicit AI request did not open picker', lambda: app.snap()['ghost']['pop'] == 1)
        after = app.snap()['ghost']
        assert after['loaded'] and after['found'] == [] and after['runs'] == 0, after
        print('PASS: no AI settings, offer or run before use; explicit request opens empty picker')
    finally:
        app.close(asynchronous=True)


def main():
    base.WORK.mkdir(parents=True, exist_ok=True)
    (base.WORK / 'tmp').mkdir(exist_ok=True)
    os.environ.update(TEMP=str(base.WORK / 'tmp'), TMP=str(base.WORK / 'tmp'))
    if '--inside' in sys.argv:
        inside()
        return 0
    gaming = r'C:\Users\Omid\.agents\tools\gaming.py'
    rc = subprocess.run([sys.executable, gaming, 'check'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc == 3:
        rc = subprocess.run([sys.executable, gaming, 'wait', '--cap', '60'], creationflags=subprocess.CREATE_NO_WINDOW).returncode
    if rc:
        return rc
    sys.path.insert(0, r'C:\Users\Omid\.agents\skills\correct')
    from hidden import popen
    with (base.WORK / 'out.log').open('wb') as out, (base.WORK / 'err.log').open('wb') as err:
        proc = popen([sys.executable, str(Path(__file__).resolve()), '--inside'], base.WORK, dict(os.environ), b'', out, err)
        try:
            return proc.wait(timeout=30)
        finally:
            proc.close()


if __name__ == '__main__':
    raise SystemExit(main())

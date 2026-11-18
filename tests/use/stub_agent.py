"""A stand-in agent for the checks: reads the prompt on stdin, answers like a real agent in the mode named in the file
DFM_STUB_MODE (ok, broken, slow, collide, illegal). It writes its pid to DFM_STUB_PID so a check can see that Cancel
and the timeout really ended it."""
import json
import os
import re
import sys
import time

prompt = sys.stdin.buffer.read().decode('utf-8', 'replace')
pid_file = os.environ.get('DFM_STUB_PID')
if pid_file:
    open(pid_file, 'w').write(str(os.getpid()))
if pid_file:
    open(pid_file + '.prompt', 'wb').write(prompt.encode('utf-8'))
mode_file = os.environ.get('DFM_STUB_MODE')
mode = open(mode_file).read().strip() if mode_file and os.path.exists(mode_file) else 'ok'
if prompt.startswith('What is this:'):
    if mode == 'slow':
        time.sleep(600)
    if mode == 'broken':
        sys.stdout.write('{"description":"cut')
        sys.exit(0)
    if mode == 'fail':
        sys.exit(1)
    text = ('گزارش فروش ماه گذشته است. آمار فروش و نتیجه‌های ماه رو نگه می‌داره.' if 'گزارش' in prompt
            else 'A folder of source code for the file manager. It contains the files used to build the app.' if 'the folder' in prompt.splitlines()[0]
            else 'A text document with notes about this project. It explains how to build and use the app.')
    sys.stdout.buffer.write(json.dumps({'description': text}, ensure_ascii=False).encode('utf-8'))
    sys.exit(0)
if prompt.startswith('The owner of this PC found'):   # Why is this here: modes why-safe (also ok), why-careful, why-keep, broken, slow
    if mode == 'slow':
        time.sleep(600)
    if mode == 'broken':
        sys.stdout.write('{"made_by":"The sample')
        sys.exit(0)
    verdict = 'keep' if mode == 'why-keep' else 'careful' if mode == 'why-careful' else 'safe'
    sys.stdout.write(json.dumps({'made_by': 'Made by the Sample build tool.', 'used': 'Nothing in this folder uses it any more.', 'trash': verdict}))
    sys.exit(0)
files = []   # (name, snippet)
for m in re.finditer(r'^\d+\. (.+)\n(?:   the file starts with: (.*)\n)?', prompt, re.M):
    files.append((m.group(1), m.group(2) or ''))
if mode == 'slow':
    time.sleep(600)
if mode == 'broken':
    sys.stdout.write('Here you go: {"names":[{"old":"' + (files[0][0] if files else 'x') + '","new":"Beach')
    sys.exit(0)
out = []
for i, (name, snip) in enumerate(files):
    stem, dot, ext = name.rpartition('.')
    ext = dot + ext if dot else ''
    if re.search(r'[؀-ۿ]', snip):
        new = 'خلاصه گزارش فروش' + ext
    elif mode == 'collide':
        new = 'existing' + ext   # a name taken on disk (existing.jpg), and the same name asked for many files
    elif mode == 'illegal':
        new = '..\evil/dir\Trip: "Rome" <1> | what?*' + ext if i == 0 else 'CON' + ext if i == 1 else 'Holiday ' + str(i) + ' . ' + ext
    else:
        new = 'Sample %d' % (i + 1) + ext
    out.append({'old': name, 'new': new})
sys.stdout.buffer.write(('```json\n' + json.dumps({'names': out}, ensure_ascii=False) + '\n```\n').encode('utf-8'))

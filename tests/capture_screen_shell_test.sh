#!/bin/bash
# The power key over a capture, in the running shell with PacketShark and the
# real helper on synthetic traffic (ui/shell/app.h screen_off and screen_on,
# ui/shell/shell.c on_power_short(); ADR-016 rule 14 and amendment 10, rule
# 64):
#
#   - an ordinary capture never goes on behind a dark panel: the key leaves
#     the screen on, running and on hold, and a notice says why, once; once
#     it is stopped the key puts the screen out as it always did;
#   - a recording goes on under a screen the owner put out, and the first
#     thing said when it wakes is that it runs; the notice, tapped, opens
#     nothing; leaving PacketShark still ends it, also under a dark screen.
#
# Requires: SHELL_BIN (the CMake-built simulator, pocketos-shell), make's
# tools/capture/pos-capture, python3. Run from the repository root.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
cd "$(dirname "$0")/.." || exit 1
HELPER=$(pwd)/tools/capture/pos-capture
[ -x "$HELPER" ] || { echo "FAIL build the helper first: make tools/capture/pos-capture"; exit 1; }
if ! grep -aq '/usr/bin/pos-capture' "$SHELL_BIN"; then
    echo "SKIP $SHELL_BIN was configured with -DPOCKETOS_WITH_PACKETSHARK=OFF"
    exit 0
fi
mkdir -p out
WORK=$(mktemp -d "$(pwd)/out/capture-screen-XXXXXX") # a recording's folder may not be in /tmp
trap 'rm -rf "$WORK"' EXIT

python3 - "$SHELL_BIN" "$HELPER" "$WORK" <<'PY'
import json, os, re, socket, struct, subprocess, sys, time

shell, helper, work = sys.argv[1:4]
checks = failed = 0


def check(what, ok):
    global checks, failed
    checks += 1
    failed += not ok
    print(('ok   ' if ok else 'FAIL ') + what)


fifo = os.path.join(work, 'pwrkey')
os.mkfifo(fifo)
key = os.open(fifo, os.O_RDWR | os.O_NONBLOCK)
dirs = {d: os.path.join(work, d) for d in ('run', 'log', 'state', 'cfg', 'captures')}
for d in dirs.values():
    os.makedirs(d, 0o700)
env = dict(os.environ, SDL_VIDEODRIVER='dummy', POCKETOS_RUNTIME_DIR=dirs['run'], POCKETOS_LOG_DIR=dirs['log'],
           POCKETOS_CONFIG_DIR=dirs['cfg'], POCKETOS_STATE_DIR=dirs['state'], HOME=os.path.join(dirs['state'], 'home'),
           POCKETOS_CAPTURES_DIR=dirs['captures'], POCKETOS_CAPTURE_SOURCE='synth:400:4', POCKETOS_CAPTURE_HELPER=helper,
           POCKETOS_POWER_KEY_DEVICE=fifo, POCKETOS_BACK_KEY_DEVICE='none')
p = subprocess.Popen([shell, '--no-lock'], env=env, stdout=open(os.path.join(work, 'out'), 'w'), stderr=subprocess.STDOUT)
sock = os.path.join(dirs['run'], 'shell.sock')


def call(method, params=None):
    body = json.dumps({'id': 1, 'method': method, **({'params': params} if params is not None else {})}).encode()
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(10)
    s.connect(sock)
    s.sendall(struct.pack('>I', len(body)) + body)

    def rd(n):
        b = b''
        while len(b) < n:
            c = s.recv(n - len(b))
            if not c:
                raise RuntimeError('closed')
            b += c
        return b
    r = json.loads(rd(struct.unpack('>I', rd(4))[0]))
    s.close()
    return r


def press():
    for v in (1, 0):
        t = time.time()
        for ev in ((1, 116, v), (0, 0, 0)):
            os.write(key, struct.pack('qqHHi', int(t), int((t % 1) * 1e6), *ev))
        time.sleep(0.15)
    time.sleep(0.3)


info = lambda: call('shell.info')['result']
lit = lambda: info()['power']['screen'] == 'on'
notice = lambda: info()['notice']
status = lambda: call('capture.status')['result']
tap = lambda text: 'result' in call('shell.tap', {'text': text})


def wait(want, seconds=8):
    for _ in range(int(seconds * 10)):
        if want():
            return True
        time.sleep(0.1)
    return False


def up():
    try:
        return 'result' in call('shell.info')
    except (OSError, RuntimeError, ValueError):
        return False


def recordings():
    return [d for d in os.listdir(dirs['captures']) if re.fullmatch(r'recording-\d{8}-\d{6}(-\d+)?', d)]


if not wait(up, 15):
    print('FAIL the shell did not start')
    sys.exit(1)
call('shell.open', {'id': 'packetshark'})
time.sleep(0.6)

# ---- nothing captured: as in any app ----
press()
check('PacketShark with no capture: the key puts the screen out', not lit())
press()
check('and wakes it, with nothing to say', lit() and notice()['posted'] == 0)

# ---- an ordinary capture ----
check('START CAPTURE', tap('START CAPTURE') and wait(lambda: status()['state'] == 'capturing'))
press()
n = notice()
check('a capture runs: the screen stays on', lit() and info()['power']['screen_offs'] == 1)
check('and a notice says why and what to do', n['visible'] and n['title'] == 'The screen stays on' and
      n['body'] == 'A capture is running. Stop it to turn the screen off.')
press()
check('pressed again: still on, said once', lit() and notice()['posted'] == 1)
seen = status()['seen']
check('the notice tapped opens nothing: the same capture goes on', tap('The screen stays on') and
      (time.sleep(1.0) or status()['state'] == 'capturing') and status()['seen'] > seen)
time.sleep(0.6)
call('capture.hold', {'on': True})
wait(lambda: status()['state'] == 'hold')
press()
check('on hold it is still a capture: the screen stays on, and says so', lit() and 'on hold' in notice()['body'])
call('capture.stop')
wait(lambda: status()['state'] == 'stopped')
press()
check('stopped: the key puts the screen out', not lit())
press()
posted = notice()['posted']
check('and nothing is said of a recording there was not', lit() and posted == 2)
call('shell.home')
time.sleep(0.6)
tap('LEAVE')
wait(lambda: info()['current'] == 'home')

# ---- a recording ----
call('shell.open', {'id': 'packetshark'})
time.sleep(0.6)
check('Record to the card, TURN ON, START RECORDING',
      tap('Record to the card') and (time.sleep(0.4) or tap('TURN ON')) and (time.sleep(0.4) or tap('START RECORDING')) and
      wait(lambda: status()['state'] == 'capturing') and wait(lambda: len(recordings()) == 1))
time.sleep(1.0)
press()
check('a recording runs: the key puts the screen out', not lit() and notice()['posted'] == posted)
seen = status()['seen']
time.sleep(2.5)
check('it goes on under the dark screen', not lit() and status()['state'] == 'capturing' and status()['seen'] > seen + 400)
press()
n = notice()
check('the screen back on: the first thing said is that it runs, and for how long',
      lit() and n['visible'] and n['posted'] == posted + 1 and re.match(r'Recording \S+ 00:\d\d OF 8 H$', n['title']) and
      'Leaving PacketShark ends it' in n['body'])
seen = status()['seen']
check('tapped, it opens nothing: the recording goes on', tap(n['title']) and (time.sleep(1.0) or status()['state'] == 'capturing') and
      status()['seen'] > seen and len(recordings()) == 1)
time.sleep(0.6)
press()
check('dark again', not lit())
r = call('shell.home')
time.sleep(0.8)
check('PacketShark asked to be left from outside: the question is on a lit screen, or it was left',
      lit() or info()['current'] == 'home')
if info()['current'] != 'home':
    tap('LEAVE')
check('left: the recording ends with it, no helper stays',
      wait(lambda: info()['current'] == 'home') and
      wait(lambda: subprocess.run(['pgrep', '-f', helper + ' session'], capture_output=True).returncode == 1))
d = os.path.join(dirs['captures'], recordings()[0])
check('and what it had is closed on the card', os.path.exists(os.path.join(d, 'journal.psj')) and
      any(f.startswith('seg-') for f in os.listdir(d)) and not any(f.endswith('.part') for f in os.listdir(d)))

p.terminate()
check('the shell ends cleanly', p.wait(15) in (0, -15))
print('capture_screen_shell_test.sh: %d checks, %d failure(s)' % (checks, failed))
sys.exit(1 if failed else 0)
PY

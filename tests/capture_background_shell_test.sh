#!/bin/bash
# A capture behind another screen, in the running shell with PacketShark and
# the real helper on synthetic traffic (ADR-016 amendment 11; apps/packetshark/
# psk_bg.c, ui/shell/shell_live.c):
#
#   - without the choice, leaving ends the capture and nothing is marked;
#   - with it: one helper, going on over the launcher, every registered app,
#     Controls, the lock and a dark screen, the mark on top of each; the
#     screen's return says that it runs; opened again it is the same capture;
#   - STOP from the mark, under the lock too, where nothing else is offered;
#   - a turn of the display waits for it, and an app that would turn it asks;
#   - the shell stopped, or killed at any moment, a capture or a recording:
#     no helper and no writer is left, and nothing starts when it is back.
#
# SHOTS=<dir> keeps screenshots. Requires: SHELL_BIN (the CMake-built
# simulator, pocketos-shell), make's tools/capture/pos-capture, python3. Run
# from the repository root.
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
WORK=$(mktemp -d "$(pwd)/out/capture-bg-XXXXXX") # a recording's folder may not be in /tmp
trap 'rm -rf "$WORK"' EXIT

python3 - "$SHELL_BIN" "$HELPER" "$WORK" "${SHOTS:-}" <<'PY'
import json, os, random, shutil, signal, socket, struct, subprocess, sys, time

shell, helper, work, shots = sys.argv[1:5]
checks = failed = 0


def check(what, ok):
    global checks, failed
    checks += 1
    failed += not ok
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)


# A copy of its own, so that only this run's helpers are counted.
mine = os.path.join(work, 'pos-capture')
shutil.copy2(helper, mine)


def helpers():
    r = subprocess.run(['pgrep', '-f', mine + ' session'], capture_output=True, text=True)
    return [int(x) for x in r.stdout.split()]


def wait(want, seconds=8):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if want():
                return True
        except (OSError, RuntimeError, ValueError, KeyError):
            pass
        time.sleep(0.05)
    return False


class Shell:
    n = 0

    def __init__(self, keyboard=None):
        Shell.n += 1
        self.root = os.path.join(work, 's%d' % Shell.n)
        self.dirs = {d: os.path.join(self.root, d) for d in ('run', 'log', 'state', 'cfg')}
        self.dirs['captures'] = os.path.join(self.root, 'captures')
        for d in self.dirs.values():
            os.makedirs(d, 0o700)
        fifo = os.path.join(self.root, 'pwrkey')
        os.mkfifo(fifo)
        self.key = os.open(fifo, os.O_RDWR | os.O_NONBLOCK)
        d = self.dirs
        self.env = dict(os.environ, SDL_VIDEODRIVER='dummy', POCKETOS_RUNTIME_DIR=d['run'], POCKETOS_LOG_DIR=d['log'],
                        POCKETOS_CONFIG_DIR=d['cfg'], POCKETOS_STATE_DIR=d['state'], HOME=os.path.join(d['state'], 'home'),
                        POCKETOS_CAPTURES_DIR=d['captures'], POCKETOS_CAPTURE_SOURCE='synth:400:4', POCKETOS_CAPTURE_HELPER=mine,
                        POCKETOS_POWER_KEY_DEVICE=fifo, POCKETOS_BACK_KEY_DEVICE='none')
        if keyboard:
            self.kbd = os.path.join(self.root, 'keyboard')
            self.keyboard(keyboard)
            self.env['POCKETOS_TEST_KEYBOARD_FILE'] = self.kbd
        self.start()

    def keyboard(self, state):
        # attached or not decides the orientation in Automatic
        with open(self.kbd, 'w') as f:
            f.write(state + '\n')

    def start(self):
        self.p = subprocess.Popen([shell, '--no-lock'], env=self.env,
                                  stdout=open(os.path.join(self.root, 'out'), 'a'), stderr=subprocess.STDOUT)
        self.up = wait(lambda: 'result' in self.call('shell.info'), 20)

    def call(self, method, params=None):
        body = json.dumps({'id': 1, 'method': method, **({'params': params} if params is not None else {})}).encode()
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(20)
        s.connect(os.path.join(self.dirs['run'], 'shell.sock'))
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

    def info(self):
        return self.call('shell.info')['result']

    def live(self):
        return self.info()['live']

    def status(self):
        return self.call('capture.status')['result']

    def tap(self, text):
        return 'result' in self.call('shell.tap', {'text': text})

    def press(self):
        for v in (1, 0):
            t = time.time()
            for ev in ((1, 116, v), (0, 0, 0)):
                os.write(self.key, struct.pack('qqHHi', int(t), int((t % 1) * 1e6), *ev))
            time.sleep(0.15)
        time.sleep(0.3)

    def shot(self, name):
        if shots:
            self.call('shell.screenshot', {'path': os.path.join(shots, name + '.png')})

    def capture(self, stay=True, record=False):
        self.call('shell.open', {'id': 'packetshark'})
        time.sleep(0.6)
        ok = True
        if record:
            ok = self.tap('Record to the card') and (time.sleep(0.4) or self.tap('TURN ON'))
            time.sleep(0.4)
        if stay:
            ok = self.tap('Keep running when I leave') and ok
            time.sleep(0.4) # the finger is up again
        ok = self.tap('START RECORDING' if record else 'START CAPTURE') and ok
        return ok and wait(lambda: self.status()['state'] == 'capturing')

    def end(self):
        self.p.terminate()
        return self.p.wait(15) in (0, -15)


part = os.environ.get('PART', '')

if part in ('', 'life'):
    s = Shell()
    check('the shell is up', s.up)

    # ---- without the choice ----
    check('a capture without the choice', s.capture(stay=False) and len(helpers()) == 1)
    s.call('shell.home')
    time.sleep(0.4)
    s.tap('LEAVE')
    check('left: it ends, and nothing is marked',
          wait(lambda: s.info()['current'] == 'home' and not helpers()) and not s.live()['mark'] and
          s.status() == {'available': False})

    # ---- with it, over everything ----
    check('a capture with KEEP RUNNING WHEN I LEAVE', s.capture())
    seen0 = s.status()['seen']
    one = helpers()
    s.call('shell.home')
    check('Home, with no question asked: the same helper, and the mark', wait(lambda: s.info()['current'] == 'home') and
          helpers() == one and s.live() == {'label': 'CAPTURE', 'running': True, 'mark': True, 'sheet': False})
    s.shot('bg-home')
    check('capture.status says that it runs behind another screen',
          s.status() == {'available': False, 'background': True, 'state': 'capturing'})
    check('HOLD, STOP and a start request from elsewhere are refused',
          all('error' in s.call(m, q) for m, q in (('capture.hold', {'on': True}), ('capture.stop', None),
                                                   ('capture.request_start', {'iface': 'eth0', 'limit_s': 300}))))
    apps = [a['id'] for a in s.info()['apps'] if a['id'] != 'packetshark']
    missing = []
    for a in apps:
        s.call('shell.open', {'id': a})
        time.sleep(0.35)
        i = s.info()
        if i['current'] != a or not i['live']['mark'] or helpers() != one:
            missing.append(a)
        if a in ('settings', 'browser', 'g2048', '2048', 'clock'):
            s.shot('bg-' + a)
    check('the mark over every registered app (%d), one helper throughout%s' %
          (len(apps), ': not ' + ', '.join(missing) if missing else ''), len(apps) > 10 and not missing)
    s.call('shell.home')
    time.sleep(0.3)
    s.tap('Controls')
    time.sleep(0.6)
    check('Controls has it as a row, and a tap opens the sheet', s.tap('Capturing on synth0') and
          wait(lambda: s.live()['sheet']))
    s.shot('bg-sheet')
    s.tap('Close')
    time.sleep(0.4)
    s.shot('bg-controls')
    s.call('shell.home')
    time.sleep(0.4)
    s.call('shell.open', {'id': 'settings'})
    time.sleep(0.8)
    was = s.info()['current']
    opened = s.tap('CAPTURE') and wait(lambda: s.live()['sheet'])
    s.call('shell.action', {'action': 'back'})
    check('Back closes the sheet and nothing under it', opened and wait(lambda: not s.live()['sheet']) and
          s.info()['current'] == was and helpers() == one)
    w = 1232 if s.info()['display']['orientation'] == 'landscape' else 568
    hits = {}
    for y in (2, 34, 44, 50):  # its target ends 40 px down: below it is the app's
        s.call('shell.tap', {'x': w // 2, 'y': y})
        time.sleep(0.6)
        hits[y] = s.live()['sheet']
        if hits[y]:
            s.call('shell.action', {'action': 'back'})
            time.sleep(0.4)
    check('a tap at the edge is the mark\'s, one below it the app\'s (%s)' % hits, hits == {2: True, 34: True, 44: False, 50: False})
    if s.info()['current'] != was:
        s.call('shell.open', {'id': was})
    s.call('shell.home')
    time.sleep(0.4)

    # ---- the dark screen ----
    posted = s.info()['notice']['posted']
    s.press()
    check('the power key puts the screen out over it', s.info()['power']['screen'] == 'off')
    time.sleep(1.0)
    s.press()
    n = s.info()['notice']
    check('and what is said first when it is back is that it runs, for how long and what ends it',
          n['posted'] == posted + 1 and n['title'].startswith('Capturing on ') and 'so far' in n['body'] and
          'by itself after' in n['body'] and helpers() == one)
    s.shot('bg-woke')

    # ---- back in front ----
    s.call('shell.open', {'id': 'packetshark'})
    check('opened again: the same helper, its packets risen, the mark gone',
          wait(lambda: s.status().get('state') == 'capturing') and helpers() == one and s.status()['seen'] > seen0 and
          not s.live()['mark'])
    s.press()
    check('in front with the choice: the power key puts the screen out too (rule 78)', s.info()['power']['screen'] == 'off')
    s.press()

    # ---- the lock, and STOP ----
    s.call('shell.home')
    time.sleep(0.4)
    s.call('shell.lock')
    time.sleep(0.5)
    check('the lock: the mark is on it', s.live()['mark'])
    s.shot('bg-lock')
    check('a tap on it: STOP, and nothing to open', s.tap('CAPTURE') and wait(lambda: s.live()['sheet']) and (time.sleep(0.4) or not s.tap('Open')) and
          not s.tap('Discard'))
    s.shot('bg-lock-sheet')
    check('STOP under the lock stops it', s.tap('Stop') and wait(lambda: s.live()['label'] == 'CAPTURE STOPPED') and
          not s.live()['running'])
    s.call('shell.open', {'id': 'packetshark'})
    check('its packets are there when it is opened', wait(lambda: s.status().get('state') == 'stopped') and helpers() == one)
    s.call('shell.home')
    time.sleep(0.4)
    check('left again: still in hand', s.live()['label'] == 'CAPTURE STOPPED')
    s.tap('CAPTURE STOPPED')
    time.sleep(0.4)
    s.shot('bg-stopped-sheet')
    check('DISCARD asks for a second tap', s.tap('Discard') and (time.sleep(0.4) or helpers() == one) and s.tap('Tap again to discard') and
          wait(lambda: not helpers() and not s.live()['mark']))

    # ---- the shell stops ----
    check('another capture, left', s.capture() and (s.call('shell.home') or True) and wait(lambda: s.live()['mark']))
    check('the shell stopped: it ends cleanly and no helper is left', s.end() and wait(lambda: not helpers(), 2))

if part in ('', 'turn'):
    s = Shell('present')
    check('landscape: the shell is up', s.up and wait(lambda: s.info()['display']['orientation'] == 'landscape', 15))
    check('landscape: a capture, left', s.capture() and (s.shot('bg-live-wide') or s.call('shell.home') or True) and
          wait(lambda: s.live()['mark']))
    one = helpers()
    s.call('shell.open', {'id': 'timber'})
    check('an app that runs in portrait only: asked first, nothing opened or ended',
          wait(lambda: s.live()['sheet']) and s.info()['current'] == 'home' and helpers() == one)
    s.shot('bg-turn-sheet')
    check('KEEP IT RUNNING: so it does', s.tap('Keep it running') and wait(lambda: not s.live()['sheet']) and helpers() == one)
    s.keyboard('absent')
    check('the keyboard taken off: the turn waits, the capture goes on, and it is said',
          wait(lambda: s.info()['display'].get('turn_waiting') is True, 8) and helpers() == one and
          s.info()['notice']['title'] == 'The screen turns later')
    s.keyboard('present')
    check('and put back: nothing waits any more', wait(lambda: s.info()['display'].get('turn_waiting') is False, 8) and
          helpers() == one)
    s.call('shell.open', {'id': 'timber'})
    wait(lambda: s.live()['sheet'])
    check('OPEN AND END IT: the capture ends, the display turns and the app opens',
          s.tap('Open and end it') and wait(lambda: not helpers(), 3) and wait(lambda: s.info()['current'] == 'timber', 20) and
          not s.live()['mark'])
    s.end()

if part in ('', 'kill'):
    # The shell killed outright, at any moment, during a capture and during a
    # recording (H-BG-1's host half).
    for what in ('capture', 'recording'):
        s = Shell()
        left = began = 0
        for i in range(5):
            if not s.capture(record=what == 'recording'):
                print('     round %d: no capture' % i)
                left += 1
            s.call('shell.home')
            wait(lambda: s.live()['mark'])
            time.sleep(random.random())
            s.p.send_signal(signal.SIGKILL)
            s.p.wait()
            if not wait(lambda: not helpers(), 2):
                left += 1
                for h in helpers():
                    os.kill(h, signal.SIGKILL)
            s.start()
            time.sleep(0.5)
            began += bool(helpers()) or s.live()['mark']
        check('the shell killed five times during a %s: no helper or writer after 2 s' % what, left == 0)
        check('and nothing starts when it is back', began == 0)
        s.end()

print('capture_background_shell_test.sh: %d checks, %d failure(s)' % (checks, failed))
sys.exit(1 if failed else 0)
PY

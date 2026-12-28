#!/bin/bash
# doors capture live, end to end: the command, the running shell with
# PacketShark, a tap on its sheet and the real helper on synthetic traffic
# (ADR-016 amendment 13; tools/pos/pos_live.c, apps/packetshark/psk_app.c):
#
#   - it asks, and nothing is captured or sent before START is tapped;
#   - START: a whole pcapng on standard output, and nothing else on it;
#   - refused, withdrawn, a locked unit, an interface that is not there, a
#     capture already on the unit: said, with no pipe and no helper left;
#   - the reader gone (Wireshark closed): the capture stops, its packets stay;
#   - it goes on behind another screen, marked SENDING;
#   - the shell killed: the command ends;
#   - the gateway does not know the method.
#
# SHOTS=<dir> keeps screenshots. Requires: SHELL_BIN, make's
# tools/capture/pos-capture and tools/pos/pos, python3.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
cd "$(dirname "$0")/.." || exit 1
for f in tools/capture/pos-capture tools/pos/pos; do
    [ -x "$f" ] || { echo "FAIL build it first: make $f"; exit 1; }
done
mkdir -p out
WORK=$(mktemp -d "$(pwd)/out/capture-live-XXXXXX")
trap 'rm -rf "$WORK"' EXIT
if grep -rq 'request_live\|live_status\|live_cancel' services/gatewayd; then
    echo "FAIL the gateway does not know the live methods"
    exit 1
fi
echo "ok   the gateway does not know the live methods"

python3 - "$SHELL_BIN" "$(pwd)/tools/capture/pos-capture" "$(pwd)/tools/pos/pos" "$WORK" "${SHOTS:-}" <<'PY'
import json, os, shutil, signal, socket, struct, subprocess, sys, time

shell, helper, pos, work, shots = sys.argv[1:6]
failed = 0


def check(what, ok):
    global failed
    failed += not ok
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)


mine = os.path.join(work, 'pos-capture')
shutil.copy2(helper, mine)
doors = os.path.join(work, 'doors')
shutil.copy2(pos, doors)
dirs = {d: os.path.join(work, d) for d in ('run', 'log', 'state', 'cfg', 'captures')}
for d in dirs.values():
    os.makedirs(d, 0o700)
env = dict(os.environ, SDL_VIDEODRIVER='dummy', POCKETOS_RUNTIME_DIR=dirs['run'], POCKETOS_LOG_DIR=dirs['log'],
           POCKETOS_CONFIG_DIR=dirs['cfg'], POCKETOS_STATE_DIR=dirs['state'], HOME=dirs['state'],
           POCKETOS_CAPTURES_DIR=dirs['captures'], POCKETOS_CAPTURE_SOURCE='synth:400:4', POCKETOS_CAPTURE_HELPER=mine,
           POCKETOS_POWER_KEY_DEVICE='none', POCKETOS_BACK_KEY_DEVICE='none')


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


def call(method, params=None):
    body = json.dumps({'id': 1, 'method': method, **({'params': params} if params is not None else {})}).encode()
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(20)
    s.connect(os.path.join(dirs['run'], 'shell.sock'))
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


def start():
    p = subprocess.Popen([shell, '--no-lock'], env=env, stdout=open(os.path.join(work, 'out'), 'a'), stderr=subprocess.STDOUT)
    return p if wait(lambda: 'result' in call('shell.info'), 20) else None


def tap(text):
    time.sleep(0.4)
    return 'result' in call('shell.tap', {'text': text})


def state():
    return call('capture.status')['result'].get('state')


def helpers():
    return subprocess.run(['pgrep', '-f', mine + ' session'], capture_output=True, text=True).stdout.split()


def pipes():
    return [f for f in os.listdir(dirs['run']) if f.startswith('live-')]


def shot(name):
    if shots:
        call('shell.screenshot', {'path': os.path.join(shots, name + '.png')})


class Live:
    n = 0

    def __init__(self, *args, ssh='192.0.2.7 51000 192.0.2.44 22', keep=True):
        Live.n += 1
        self.out = os.path.join(work, 'out%d' % Live.n)
        self.err = self.out + '.err'
        e = dict(env)
        e.pop('SSH_CONNECTION', None)
        if ssh:
            e['SSH_CONNECTION'] = ssh
        self.p = subprocess.Popen([doors, 'capture', 'live', '--iface', 'synth0', *args], env=e,
                                  stdout=open(self.out, 'wb') if keep else subprocess.PIPE, stderr=open(self.err, 'w'))

    def said(self):
        with open(self.err) as f:
            return f.read()

    def rc(self, seconds=10):
        try:
            return self.p.wait(seconds)
        except subprocess.TimeoutExpired:
            self.p.kill()
            return 'late'


def packets(path):
    with open(path, 'rb') as f:
        b = f.read()
    at = n = 0
    kinds = []
    while at < len(b):
        kind, size = struct.unpack_from('<II', b, at)
        if size < 12 or at + size > len(b) or struct.unpack_from('<I', b, at + size - 4)[0] != size:
            return None, None
        n += kind == 6
        kinds.append(kind)
        at += size
    return n, kinds


def leave():
    """The capture on the unit is closed: setup again."""
    call('shell.home')
    time.sleep(0.8)


sh = start()
check('the shell is up', sh is not None)

# asked, then START
l = Live()
check('it asks, and says what to do', wait(lambda: 'tap START on the unit' in l.said()))
call('shell.tap', {'text': 'START'})
time.sleep(0.3)
check('a tap in the first moment is not an answer', helpers() == [])
shot('live-sheet')
check('nothing runs and nothing is sent before the tap', helpers() == [] and os.path.getsize(l.out) == 0 and state() == 'idle')
time.sleep(1.6)
check('START', tap('START') and wait(lambda: state() == 'capturing'))
check('the pipe has no name any more, or loses it with the command', len(pipes()) <= 1)
time.sleep(2.0)
shot('live-sending')
check('packets come while it runs', os.path.getsize(l.out) > 10000 and 'capturing' in l.said())
call('capture.stop')
rc = l.rc()
n, kinds = packets(l.out)
check('STOP on the unit ends the command: a whole pcapng, its statistics last (%s packets)' % n,
      rc == 0 and n and n > 400 and kinds[0] == 0x0A0D0D0A and kinds[-1] == 5)
check('and it says how many: %r' % l.said().strip().split('\n')[-1], '%d packets sent, 0 not sent' % n in l.said())
check('no pipe is left', pipes() == [])
with open(os.path.join(dirs['log'], 'pos-capture.log')) as f:
    log = f.read()
check('the log names no address and no pipe', '192.0.2' not in log and 'live-' not in log)
again = Live()
check('a capture on the unit is never joined', again.rc() == 1 and 'never joined' in again.said() and pipes() == [])
leave()

# FULL, behind another screen, and the reader gone
l = Live('--full', '--minutes', '5', keep=False)
wait(lambda: 'tap START' in l.said())
time.sleep(1.9)
shot('live-sheet-full')
check('FULL is asked for by name', tap('START FULL') and wait(lambda: state() == 'capturing') and
      call('capture.status')['result'].get('keep') == 'full')
l.p.stdout.read(1000)
tap('Keep running when I leave')
time.sleep(0.4)
call('shell.home')
time.sleep(1.0)
live = call('shell.info')['result'].get('live')
check('behind another screen it is marked (%s)' % live, bool(live) and 'SENDING' in json.dumps(live))
shot('live-mark')
l.p.stdout.close()
check('Wireshark closed: the command ends', l.rc() == 0)
call('shell.open', {'id': 'packetshark'})
check('and the capture stops, its packets still on the unit', wait(lambda: state() == 'stopped') and len(helpers()) == 1)
time.sleep(0.5)
shot('live-gone')
sh.terminate()
sh.wait(10)
check('the shell stopped: no helper is left', wait(lambda: helpers() == []))
sh = start()

# refused, withdrawn, locked, not there
l = Live()
wait(lambda: 'tap START' in l.said())
check('REFUSE', tap('REFUSE') and l.rc() == 1 and 'refused on the unit' in l.said() and pipes() == [] and helpers() == [])
l = Live()
wait(lambda: 'tap START' in l.said())
l.p.send_signal(signal.SIGINT)
check('Ctrl-C takes the question back', l.rc() == 0 and pipes() == [] and not tap('REFUSE') and helpers() == [])
l = Live()
wait(lambda: 'tap START' in l.said())
call('shell.lock')
check('the unit locked: over', l.rc() == 1 and pipes() == [])
l = Live()
check('a locked unit is not asked (%r)' % l.said().strip(), l.rc() == 1 and pipes() == [] and helpers() == [])
call('shell.unlock')
sh.terminate()
sh.wait(10)
sh = start()
for args, want in ((('--iface', 'eth9'), 'not offered'), (('--minutes', '7'), 'usage'), (('--iface', '../x'), 'not offered')):
    l = Live(*args)
    check('refused: %s (%r)' % (' '.join(args), l.rc()), l.p.returncode in (1, 2) and want in l.said() and pipes() == [])
r = call('capture.request_live', {'request': '../../etc/passwd', 'iface': 'synth0', 'limit_s': 300})
check('a request whose name is no name', r.get('error', {}).get('code') == 2)
leave()

# no SSH that says so, and the shell killed
l = Live(ssh=None)
wait(lambda: 'tap START' in l.said())
check('without a connection it says that all of port 22 is left out', 'all of TCP port 22 is left out' in l.said())
time.sleep(1.8)
tap('START')
wait(lambda: state() == 'capturing')
time.sleep(0.6)
sh.kill()
sh.wait(10)
check('the shell killed: the command ends, no helper is left', l.rc() == 0 and wait(lambda: helpers() == [], 4) and pipes() == [])

print('capture_live_shell_test: %d failure(s)' % failed)
sys.exit(1 if failed else 0)
PY

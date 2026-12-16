#!/usr/bin/env python3
"""A recording read without any of PacketShark's code (RECORDER;
docs/apps/packetshark/RECORDER.md 2, 3): its journal record by record, its
files block by block, and the one against the other. For
tests/pos_capture_rec_test.sh.

  read.py check FOLDER            what it holds, as key=value lines, and the sums
  read.py same FOLDER FILE        the files' packets are FILE's, from a number on
  read.py window FOLDER FILE FROM TO [SEQ]
                                  FILE (an export of a stretch) has the files'
                                  packets of [FROM, TO) ms, in order
  read.py hist HELPER_OUTPUT      the answers to hist, hevents and hflows, for a
                                  comparison: the request's number left out

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import re
import struct
import sys
import zlib

SESSION, BUCKET, EVENT, FLOWS, MARK, SEG_OPEN, SEG_CLOSE, SEG_GONE, NOTE, END, RECOVERED = range(1, 12)
WHY = ['none', 'user', 'limit', 'budget', 'nospace', 'io', 'link', 'left', 'helper', 'source', 'interrupted']
NOTES = ['none', 'clock_step', 'hold_on', 'hold_off', 'shed_on', 'shed_off', 'unwritten', 'protect_full', 'lead',
         'loss_unknown']


class Take:
    """A record's payload, field by field."""

    def __init__(self, b):
        self.b = b
        self.at = 0

    def n(self, fmt):
        v = struct.unpack_from('<' + fmt, self.b, self.at)
        self.at += struct.calcsize('<' + fmt)
        return v if len(v) > 1 else v[0]

    def text(self):
        n = self.n('B')
        v = self.b[self.at:self.at + n]
        self.at += n
        return v.decode('ascii')


def record(kind, p):
    t = Take(p)
    r = {'kind': kind}
    if kind == SESSION:
        r['start'], r['budget'], r['limit'], r['lead'], r['proto'] = t.n('QQIIH')
        r['roll'], r['cfilter'], r['live'], r['wireless'] = t.n('4B')
        r['iface'], r['version'] = t.text(), t.text()
    elif kind == BUCKET:
        r['index'], r['frames'], r['bytes'] = t.n('IIQ')
        r['cls'] = t.n('8I')
        (r['peak_bytes'], r['peak_frames'], r['written'], r['unwritten'], r['shed'], r['held'], r['kdrop'],
         r['ifdrop']) = t.n('8I')
        r['findings'] = t.n('6H')
        r['active'], r['new'], r['flags'] = t.n('HHB')
    elif kind == EVENT:
        r['id'], r['t'], r['first'], r['count'], r['seq'], r['seq2'] = t.n('6I')
        r['src'], r['ekind'], r['sev'] = t.n('3B')
        r['a'], r['b'], r['mac'], r['mac2'] = t.text(), t.text(), t.text(), t.text()
    elif kind == FLOWS:
        r['index'], r['active'], n = t.n('IIB')
        r['flows'] = []
        for _ in range(n):
            fid, l4, alen = t.n('IBB')
            a, b = t.b[t.at:t.at + alen], t.b[t.at + alen:t.at + 2 * alen]
            t.at += 2 * alen
            ap, bp, ab, ba, pk = t.n('HHIII')
            r['flows'].append((fid, l4, a, b, ap, bp, ab, ba, pk))
    elif kind == MARK:
        r['id'], r['at'] = t.n('II')
    elif kind in (SEG_OPEN, SEG_CLOSE, SEG_GONE):
        r['n'], r['t0'], r['first'] = t.n('III')
        if kind != SEG_OPEN:
            r['t1'], r['last'], r['packets'], r['bytes'], r['flags'] = t.n('IIIQB')
    elif kind == NOTE:
        r['t'], r['note'], r['value'] = t.n('IBq')
    elif kind == END:
        r['t'], r['why'], r['losses_known'] = t.n('IBB')
        (r['seen'], r['stored'], r['held'], r['shed'], r['kdrop'], r['ifdrop'], r['written'], r['unwritten'],
         r['removed']) = t.n('9Q')
        r['segments'], r['gone'], r['bytes_kept'], r['bytes_written'] = t.n('IIQQ')
    elif kind == RECOVERED:
        r['t'], r['seg'], r['packets'], r['cut'], r['journal_cut'], r['missing'] = t.n('6I')
    else:
        return r
    if t.at != len(p):
        raise ValueError('a record of kind %d with %d bytes left over' % (kind, len(p) - t.at))
    return r


def journal(path):
    """Its records, and the bytes after the last whole one."""
    b = open(path, 'rb').read()
    if b[:8] != b'PSJRNL1\n' or b[8:16] != b'\x01\0\0\0\0\0\0\0':
        raise ValueError('not a journal')
    at, out = 16, []
    while len(b) - at >= 8:
        kind, flags, n, crc = struct.unpack_from('<BBHI', b, at)
        if len(b) - at - 8 < n:
            break
        if flags or zlib.crc32(b[at:at + 4] + b[at + 8:at + 8 + n]) != crc:
            break
        out.append(record(kind, b[at + 8:at + 8 + n]))
        at += 8 + n
    return out, len(b) - at


def options(b, off, end):
    out = []
    while off + 4 <= end:
        code, n = struct.unpack_from('<HH', b, off)
        if code == 0:
            break
        out.append((code, b[off + 4:off + 4 + n]))
        off += 4 + ((n + 3) & ~3)
    return out


class Seg:
    """A pcapng file: whole, one section, one interface, the statistics last
    (but in one that was closed after its last whole block, SALVAGED)."""

    def __init__(self, path, salvaged=False):
        b = open(path, 'rb').read()
        self.size = len(b)
        self.packets, self.section, self.comments = [], [], []
        self.stats = {}
        self.ok = True
        order, at = [], 0
        while at < len(b):
            kind, n = struct.unpack_from('<II', b, at) if at + 12 <= len(b) else (0, 0)
            if n < 12 or n % 4 or at + n > len(b) or struct.unpack_from('<I', b, at + n - 4)[0] != n:
                self.ok = False
                break
            end = at + n - 4
            order.append(kind)
            if kind == 0x0A0D0D0A:
                self.section = [v.decode('utf-8') for c, v in options(b, at + 24, end) if c == 1]
            elif kind == 1:
                self.linktype = struct.unpack_from('<H', b, at + 8)[0]
            elif kind == 5:
                self.stats = {c: v for c, v in options(b, at + 20, end)}
            elif kind == 6:
                hi, lo, cap, orig = struct.unpack_from('<IIII', b, at + 12)
                o = options(b, at + 28 + ((cap + 3) & ~3), end)
                num = [struct.unpack('<Q', v)[0] for c, v in o if c == 5]
                said = [v.decode('utf-8') for c, v in o if c == 1]
                self.packets.append((num[0] if num else 0, (hi << 32) | lo, orig, b[at + 28:at + 28 + cap]))
                self.comments.append(said)
            at += n
        self.ok = self.ok and order[:2] == [0x0A0D0D0A, 1] and order.count(0x0A0D0D0A) == 1 and order.count(1) == 1 and \
            (salvaged or (order[-1:] == [5] and order.count(5) == 1))


def files(folder):
    out = {}
    for name in os.listdir(folder):
        m = re.match(r'^seg-(\d{6})\.pcapng$', name)
        if m:
            out[int(m.group(1))] = os.path.join(folder, name)
    return out


GAP = re.compile(r'^PacketShark: (\d+) packets? before this one (?:is|are) not in this recording: the card was behind$')
WORDS = re.compile(r'^PacketShark: (RETRANSMISSION|CONNECTION RESET|DNS FAILURE|DESTINATION UNREACHABLE|SYN NOT ANSWERED'
                   r'|DNS QUERY NOT ANSWERED|MARK \d+ \u00b7 (\d+:)?\d\d:\d\d into the capture)$')


def check(folder):
    say = lambda k, v: print('%s=%s' % (k, v))
    js, torn = journal(os.path.join(folder, 'journal.psj'))
    of = lambda k: [r for r in js if r['kind'] == k]
    bad = []
    have = files(folder)
    others = sorted(x for x in os.listdir(folder) if x != 'journal.psj' and not re.match(r'^seg-\d{6}\.pcapng$', x))
    say('others', ','.join(others))
    say('torn', torn)
    say('records', len(js))
    if not js or js[0]['kind'] != SESSION or len(of(SESSION)) != 1:
        bad.append('session')
    s = js[0]
    say('session', 'limit %(limit)d roll %(roll)d live %(live)d proto %(proto)d cfilter %(cfilter)d' % s)
    say('budget', s['budget'])
    say('start_set', int(s['start'] > 1735689600 * 10 ** 9))
    ends = of(END)
    say('ends', len(ends))
    e = ends[-1] if ends else None
    if e:
        say('why', WHY[e['why']])
        say('end_ms', e['t'])
        say('seen', e['seen'])
        say('stored', e['stored'])
        say('held', e['held'])
        say('shed', e['shed'])
        say('written', e['written'])
        say('unwritten', e['unwritten'])
        say('removed', e['removed'])
        say('gone', e['gone'])
        if js[-1]['kind'] != END:
            bad.append('end is not last')
    rec = of(RECOVERED)
    say('recovered', len(rec))
    # an end the recorder did not write (the helper was gone, or both were)
    # counts what the files and the buckets have; the last bucket is not there
    rec = rec or (e and WHY[e['why']] in ('helper', 'interrupted'))
    # buckets
    bs = of(BUCKET)
    say('buckets', len(bs))
    idx = [b['index'] for b in bs]
    say('bucket_holes', sum(1 for i, x in enumerate(idx) if x != i))
    if any(b['frames'] != b['written'] + b['unwritten'] + b['shed'] + b['held'] for b in bs):
        bad.append('a bucket that does not add up')
    tot = lambda k: sum(b[k] for b in bs)
    say('short', sum(1 for b in bs if b['flags'] & 0x10))
    say('held_buckets', sum(1 for b in bs if b['flags'] & 0x04))
    say('unwritten_buckets', sum(1 for b in bs if b['flags'] & 0x08))
    if e and not rec:
        if (tot('frames'), tot('shed'), tot('held')) != (e['seen'], e['shed'], e['held']):
            bad.append('the buckets against the end')
        if (tot('written'), tot('unwritten')) != (e['written'], e['unwritten']):
            bad.append('the buckets\' packets against the end')
        if e['seen'] != e['stored'] + e['shed'] + e['held'] or e['stored'] != e['written'] + e['unwritten']:
            bad.append('the end\'s own sums')
    fl = of(FLOWS)
    say('flow_minutes', len(fl))
    if any(len(f['flows']) > 8 or f['active'] < len(f['flows']) for f in fl) or \
            any([x[6] + x[7] for x in f['flows']] != sorted((x[6] + x[7] for x in f['flows']), reverse=True) for f in fl):
        bad.append('a minute of flows')
    # events: new, then not more than once a minute (by the journal's own order of time)
    ev = of(EVENT)
    say('events', len(ev))
    say('event_ids', len(set(x['id'] for x in ev)))
    counts = {}
    for x in ev:
        if x['count'] <= counts.get(x['id'], 0):
            bad.append('an event said again with nothing new')
        counts[x['id']] = x['count']
    say('marks', len(of(MARK)))
    notes = {}
    for x in of(NOTE):
        notes[NOTES[x['note']]] = notes.get(NOTES[x['note']], 0) + 1
    say('notes', ','.join('%s:%d' % kv for kv in sorted(notes.items())))
    noted = sum(x['value'] for x in of(NOTE) if x['note'] == 6)
    say('noted_unwritten', noted)
    if e and not rec and noted != e['unwritten']:
        bad.append('the notes of packets not written')
    # segments: each opened, closed, removed at most once, in order
    opened = [r['n'] for r in of(SEG_OPEN)]
    closed = {r['n']: r for r in of(SEG_CLOSE)}
    gone = {r['n']: r for r in of(SEG_GONE)}
    if opened != list(range(1, len(opened) + 1)):
        bad.append('the files\' numbers')
    for r in of(SEG_OPEN):
        c = closed.get(r['n'])
        if c and (c['t0'], c['first']) != (r['t0'], r['first']) and not (c['flags'] & 2):
            bad.append('file %d opened for another packet' % r['n'])
    want = set(closed) - set(gone)
    if set(have) != want:
        bad.append('the files there (%s) against the journal (%s)' % (sorted(have), sorted(want)))
    say('segments', len(have))
    say('protected', sum(1 for n in have if closed[n]['flags'] & 1) if set(have) <= set(closed) else -1)
    kept, held_ids, last_id, words, gaps, size, over = 0, 0, 0, 0, 0, 0, 0
    foreign, prev_t1 = 0, 0
    mark_said = 0
    for n in sorted(have):
        c = closed.get(n)
        g = Seg(have[n], bool(c and c['flags'] & 2))
        size += g.size
        if not g.ok or g.linktype != 1:
            bad.append('file %d is not whole' % n)
            continue
        ids = [p[0] for p in g.packets]
        ts = [p[1] for p in g.packets]
        kept += len(ids)
        if c and ((c['packets'], c['bytes'], c['first'], c['last']) != (len(ids), g.size, ids[0] if ids else 0, ids[-1] if ids else 0)):
            bad.append('file %d against its record' % n)
        if ids != sorted(set(ids)) or (ids and ids[0] <= last_id):
            bad.append('the packets\' numbers in file %d' % n)
        if c and c['t0'] < prev_t1:
            bad.append('file %d begins before the one before it ended' % n)
        prev_t1 = c['t1'] if c else 0
        # a number that is not there is said on the next packet that is, unless its file was removed
        for k, i in enumerate(ids):
            said = [int(m.group(1)) for m in map(GAP.match, g.comments[k]) if m]
            gaps += sum(said)
            hole = i - last_id - 1
            if last_id == 0 and gone:
                hole = said[0] if said else 0  # what was before went with its file
            elif k == 0 and (n - 1) in gone:
                hole = said[0] if said else 0
            if hole != sum(said) or len(said) > 1:
                bad.append('a hole before packet %d that is not said' % i)
            last_id = i
            for x in g.comments[k]:
                words += 1
                mark_said += 'MARK' in x
                foreign += not (GAP.match(x) or WORDS.match(x))
        if ids:
            st, en = g.stats.get(2), g.stats.get(3)
            t = lambda v: (struct.unpack_from('<I', v, 0)[0] << 32) | struct.unpack_from('<I', v, 4)[0]
            if st and (t(st), t(en)) != (ts[0], ts[-1]):
                bad.append('file %d: the time of its statistics' % n)
            u = struct.unpack('<Q', g.stats[8])[0] if 8 in g.stats else -1
            seen = struct.unpack('<Q', g.stats[4])[0] if 4 in g.stats else -1
            if not (c and c['flags'] & 2) and (u != len(ids) or seen < u):
                bad.append('file %d: its statistics' % n)
        if not any(('file %d of %s' % (n, os.path.basename(folder.rstrip('/')))) in x for x in g.section):
            bad.append('file %d: its section does not say which it is' % n)
    say('packets', kept)
    say('gaps_said', gaps)
    say('marks_said', mark_said)
    say('comments', words)
    say('comments_foreign', foreign)
    size += os.path.getsize(os.path.join(folder, 'journal.psj'))
    say('size', size)
    say('inside_budget', int(size <= s['budget']))
    if e and not rec:
        if kept != e['written'] - e['removed'] or len(have) != e['segments'] or len(gone) != e['gone']:
            bad.append('what is kept against the end')
        if sum(g['packets'] for g in gone.values()) != e['removed']:
            bad.append('what was removed against the end')
    order = [r['n'] for r in of(SEG_GONE)]
    say('gone_in_order', int(order == sorted(order)))
    say('bad', '; '.join(bad) if bad else 'none')


def all_packets(folder):
    """Every kept packet with its time on the session's clock, as a reader
    works it out: its file's first one's, and what its stamp is past that
    one's."""
    js, _ = journal(os.path.join(folder, 'journal.psj'))
    t0 = {r['n']: r['t0'] for r in js if r['kind'] == SEG_OPEN}
    out = []
    for n, path in sorted(files(folder).items()):
        g = Seg(path, True)
        if not g.packets:
            continue
        base = g.packets[0][1]
        out += [(t0[n] + max(0, p[1] - base) // 1000000, p) for p in g.packets]
    return out


def same(folder, path):
    mine = {p[0]: p for _, p in all_packets(folder)}
    theirs = Seg(path).packets
    first = max(mine) - len(theirs) + 1 if mine else 0
    bad = sum(1 for i, p in enumerate(theirs) if mine.get(first + i, (0,))[1:] != p[1:])
    print('packets=%d' % len(theirs))
    print('differ=%d' % bad)


def window(folder, path, a, b, seq):
    want = [p for t, p in all_packets(folder) if a <= t < b]
    got = Seg(path).packets if os.path.exists(path) else []
    n = len(got)
    print('want=%d' % len(want))
    print('got=%d' % n)
    print('same=%d' % int([p[2:] for p in want[:n]] == [p[2:] for p in got]))
    gaps = [y[1] - x[1] for x, y in zip(got, got[1:])]
    print('largest_step_ms=%d' % (max(map(abs, gaps)) // 1000000 if gaps else 0))
    ids = [p[0] for p in want[:n]]
    print('place=%d' % (ids.index(seq) + 1 if seq in ids else 0))


def hist(path):
    for line in open(path, errors='replace'):
        f = line.rstrip('\n').split('\t')
        if f[0].startswith('hist.'):
            print('\t'.join([f[0]] + f[2:]))


if __name__ == '__main__':
    if sys.argv[1] == 'check':
        check(sys.argv[2])
    elif sys.argv[1] == 'same':
        same(sys.argv[2], sys.argv[3])
    elif sys.argv[1] == 'window':
        window(sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]), int(sys.argv[6]) if len(sys.argv) > 6 else 0)
    elif sys.argv[1] == 'hist':
        hist(sys.argv[2])

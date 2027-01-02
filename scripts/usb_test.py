#!/usr/bin/env python3
"""usb_test.py: test the board's USB, end to end (PIZERO-424).

  python3 scripts/usb_test.py board            what needs nobody: ports, typing, MIDI
  python3 scripts/usb_test.py hands            what needs hands: it says what to do
  python3 scripts/usb_test.py hands keys pad   only those
  python3 scripts/usb_test.py list

Needs the board on this computer by its USB-C cable, at the OK prompt, and
pyserial, mido and python-rtmidi. It types a BASIC program in, so the one in
memory is lost; nothing is written to the card. What the CoCo received comes
back through the emulated MIDI Pak (docs/usb-checks/usbtest.bas). The whole
serial log goes to build/usb/. docs/usb-tests.md lists the claims.
"""
import glob
import os
import queue
import re
import sys
import threading
import time

import mido
import serial
from serial.tools import list_ports

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAM = os.path.join(ROOT, 'docs/usb-checks/usbtest.bas')
PER_KEY = 0.11          # the board types a key every 6 fields
WAIT = float(os.environ.get('WAIT', 45))      # seconds to wait for a person

results = []


def report(ok, name, detail=''):
    word = {True: 'PASS', False: 'FAIL', None: 'SKIP'}[ok]
    results.append((word, name, detail))
    print('  %s  %-26s %s' % (word, name, detail), flush=True)
    return ok


def say(text):
    print('\n>> ' + text, flush=True)


class Board:
    def __init__(self):
        self.info = next((p for p in list_ports.comports() if p.vid == 0x2E8A), None)
        if not self.info:
            sys.exit('No board: nothing on USB with the Raspberry Pi id 2E8A.')
        os.makedirs(os.path.join(ROOT, 'build/usb'), exist_ok=True)
        self.log = os.path.join(ROOT, 'build/usb', time.strftime('%Y-%m-%d-%H%M%S.log'))
        self.out = open(self.log, 'w')
        self.lines, self.lost = [], False
        self.s = serial.Serial(self.info.device, 115200, timeout=.05)
        threading.Thread(target=self._read, daemon=True).start()
        self.midi, self.notes, self.inp = None, queue.Queue(), None

    def _read(self):
        part = ''
        while True:
            try:
                part += self.s.read(4096).decode('latin1')
            except Exception as e:                      # the board left the bus
                self.out.write('\n#### serial lost: %s\n' % e)
                self.out.flush()
                self.lost = True
                return
            *whole, part = part.split('\n')
            for l in whole:
                self.out.write('%.2f %s\n' % (time.time(), l.rstrip()))
                self.lines.append(l.rstrip())
            if whole:
                self.out.flush()

    def wait_line(self, pattern, secs, start=None):
        """The first log line from index start on (default: from now) that matches."""
        at, end = len(self.lines) if start is None else start, time.time() + secs
        while time.time() < end:
            while at < len(self.lines):
                m = re.search(pattern, self.lines[at])
                at += 1
                if m:
                    return m
            if self.lost:
                return None
            time.sleep(.02)
        return None

    def type(self, text, enter=True):
        for ch in text:
            self.s.write(ch.encode('ascii'))
            time.sleep(PER_KEY)
        if enter:
            self.s.write(b'\r')
            time.sleep(1)

    def brk(self):
        self.s.write(b'\x03')
        time.sleep(.6)

    def open_midi(self):
        def port(names):
            return next((n for n in names if 'RP2350' in n or 'CoCo Zero' in n), None)
        i, o = port(mido.get_input_names()), port(mido.get_output_names())
        if not i or not o:
            return False
        self.inp = mido.open_input(i, callback=lambda m: self.notes.put((time.time(), m)))
        self.midi = mido.open_output(o)
        return i

    def drain(self):
        while not self.notes.empty():
            self.notes.get()

    def next(self, secs):
        """(time, bytes) of the next MIDI message, or None."""
        try:
            t, m = self.notes.get(timeout=max(secs, .001))
            return t, m.bytes()
        except queue.Empty:
            return None

    def start(self, line, which):
        """RUN a part of the program; True once it says it is there."""
        self.brk()
        self.drain()
        self.type('RUN' + line)
        end = time.time() + 8
        while time.time() < end:
            m = self.next(end - time.time())
            if m and m[1] == [0x9F, which, 1]:
                return True
        return False

    def load(self, sticks):
        """Type the program in, without the joystick part unless asked."""
        self.brk()
        self.type('')
        for l in open(PROGRAM):
            l = l.rstrip()
            if l and not l.startswith("'") and (sticks or not 50 <= int('0' + re.match(r'\d*', l)[0]) < 200):
                self.type(l)

    def devices(self):
        self.brk()                          # whatever was running, twice: INKEY$ can take one
        self.brk()
        self.type('')
        at = len(self.lines)
        self.type('INFO')
        for _ in range(3):                  # past its MORE, if it stops for one
            if self.wait_line(r'\[info\] usb end', 2.5, at):
                break
            self.type('')
        self.brk()
        return [re.search(r'addr=(\d+) (\w+:\w+) (\w+)', l).groups()
                for l in self.lines[at:] if l.startswith('[info] usb addr')]

    def run_lines(self, start=0):
        pat = (r'\[run\] fps=(\d+).* usb=(\d+) .*freezes=(\d+).*late=(\d+) cmax=\d+us wmax=(\d+)us')
        return [tuple(map(int, m.groups())) for m in
                (re.search(pat, l) for l in self.lines[start:]) if m]


# What needs nobody ---------------------------------------------------------

def t_ports(b):
    p = b.info
    report('CoCo Zero' in (p.product or ''), 'name on USB', '%s (%04X:%04X)' % (p.product, p.vid, p.pid))
    report(bool(b.wait_line(r'^\[run\]', 4)), 'serial log runs')
    name = b.open_midi()
    report(bool(name), 'MIDI port appears', str(name or 'none'))
    return bool(name)


def t_devices(b):
    d = b.devices()
    seen = ', '.join('%s %s' % (k, i) for _, i, k in d)
    lines = b.run_lines()
    n = lines[-1][1] if lines else -1
    plain = [x for x in d if x[2] != 'hub']
    report(len(plain) == n, 'host port devices', '%s (the log counts %d)' % (seen or 'nothing plugged in', n))


def t_typing(b):
    if not b.start('10', 1):
        return report(False, 'serial typing', 'the test program did not start; see the log')
    want = 'THE QUICK BROWN FOX 0123456789 !"#$%&\'()*+,-./:;<=>?@'
    got = []
    b.type(want * 2, enter=False)
    while True:
        m = b.next(1)
        if not m:
            break
        if m[1][0] == 0x90:
            got.append(chr(m[1][1]))
    got = ''.join(got)
    report(got == want * 2, 'serial typing',
           '%d of %d characters' % (len(got), len(want) * 2) + ('' if got == want * 2 else ', got ' + repr(got)))


def t_midi(b):
    if not b.start('200', 3):
        return report(False, 'MIDI both ways', 'the echo program did not start; see the log')
    time.sleep(.3)
    bad, ms = 0, []
    for k in range(100):
        sent = [0x90 | (k % 16), (k * 37) % 128, 1 + (k * 53) % 127]
        t = time.time()
        b.midi.send(mido.Message.from_bytes(sent))
        m = b.next(.5)
        if not m or m[1] != sent:
            bad += 1
        else:
            ms.append((m[0] - t) * 1000)
    ms.sort()
    report(bad == 0, 'MIDI both ways', '100 notes, %d wrong%s' % (
        bad, ', there and back in %.0f ms (worst %.0f)' % (ms[len(ms) // 2], ms[-1]) if ms else ''))
    b.drain()
    burst = [[0x90, 40 + k, 99] for k in range(20)]
    for x in burst:
        b.midi.send(mido.Message.from_bytes(x))
    got = [m[1] for m in iter(lambda: b.next(.5), None)]
    report(got == burst, 'MIDI burst of 20 notes', '%d came back' % len(got))
    big = [0xF0, 0x7D] + [k % 128 for k in range(60)] + [0xF7]
    b.midi.send(mido.Message.from_bytes(big))
    m = b.next(2)
    report(bool(m) and m[1] == big, 'MIDI SysEx, 63 bytes', '%d came back' % (len(m[1]) if m else 0))
    # Flat out both ways (PIZERO-339): a packet landing while the board was
    # sending one hung it, within seconds at this rate. Bytes may be dropped
    # here, so only the board's survival counts.
    b.drain()
    t, sent, got = time.time(), 0, 0
    while time.time() - t < 30 and not b.lost:
        for k in range(4):
            b.midi.send(mido.Message('note_on', note=(sent + k) % 128, velocity=1))
        sent += 4
        time.sleep(.004)
        while not b.notes.empty():
            b.notes.get()
            got += 1
    report(not b.lost and got > sent / 4, 'MIDI flat out, both ways', '%s after %.0f s, %d notes sent, %d back' % (
        'the board RESTARTED' if b.lost else 'alive', time.time() - t, sent, got))
    if b.lost:
        return
    time.sleep(1)
    b.midi.send(mido.Message('stop'))               # FC ends the loop
    time.sleep(.5)


def t_health(b):
    r = b.run_lines()
    if not r:
        return report(False, 'board health', 'no [run] lines')
    slow = sum(1 for x in r if x[0] < 59)
    report(r[0][2] == r[-1][2] and not b.lost and not slow, 'no freeze, 60 fps',
           '%d s, %d slow, %d freezes, %d late frames, longest frame %.1f ms' % (
               len(r), slow, r[-1][2] - r[0][2], sum(x[3] for x in r), max(x[4] for x in r) / 1000))


# What needs hands ----------------------------------------------------------

UP, DOWN, LEFT, RIGHT = '\x5e', '\x0a', '\x08', '\x09'


def keys_until(b, want, secs):
    """Keys as the CoCo gets them, until as many as wanted or a quiet spell."""
    got, end = '', time.time() + secs
    while len(got) < len(want) and time.time() < end:
        m = b.next(.2)
        if m and m[1][0] == 0x90:
            got += chr(m[1][1])
            end = max(end, time.time() + 6)
    return got


def h_keys(b):
    if not b.start('10', 1):
        return report(False, 'USB keyboard', 'the test program did not start')
    for name, ask, want in (
            ('letters', 'type: thequickbrownfox', 'THEQUICKBROWNFOX'),
            ('digits', 'type: 1234567890', '1234567890'),
            ('shifted digits', 'hold Shift, type the same row: !@#$%^&*()', '!@#$%^&*()'),
            ('symbols', 'type: - = [ ] \\ ; \' , . /   (no spaces)', None),
            ('arrows', 'press the arrows: up, down, left, right', UP + DOWN + LEFT + RIGHT),
            ('Enter, Space, Home', 'press Enter, then Space, then Home', '\x0d \x0c')):
        b.drain()
        say('On the USB keyboard, ' + ask)
        n = want or '-=[]\\;\',./'
        got = keys_until(b, n, WAIT)
        if want is None:                    # [ ] \ are BASIC's own codes
            ok = len(got) == len(n) and all(g == w for g, w in zip(got, n) if w not in '[]\\')
        elif '^' in n and name == 'shifted digits':
            ok = len(got) == len(n) and all(g == w for g, w in zip(got, n) if w != '^')
        else:
            ok = got == n
        report(ok if got else False, 'keyboard: ' + name, 'got ' + repr(got) if got else 'nothing arrived')
    b.drain()
    say('Hold the J key down for about three seconds, then let go')
    got = keys_until(b, 'J' * 8, WAIT)
    report(got.startswith('JJJJ'), 'keyboard: held key repeats', '%d came' % len(got))


def h_pad(b):
    if not any(k == 'gamepad' for _, _, k in b.devices()):
        return report(None, 'gamepad', 'none plugged in')
    if not b.start('50', 2):
        return report(False, 'gamepad', 'the test program did not start')
    now = {}

    def until(test, secs=WAIT):
        end = time.time() + secs
        while time.time() < end:
            if test():
                return True
            m = b.next(.2)
            if m and m[1][0] == 0x91:
                now[m[1][1]] = m[1][2] - 1
            elif m and m[1][0] == 0x90:
                now['key'] = m[1][1]
        return False
    until(lambda: len(now) >= 5, 6)
    say('Let go of the gamepad')
    ok = until(lambda: all(28 <= now.get(k, 0) <= 35 for k in range(4)) and now.get(4) == 15, 15)
    report(ok, 'gamepad: at rest', 'sticks %s, buttons %s' % ([now.get(k) for k in range(4)], now.get(4)))
    for name, ask, axis, high in (
            ('left stick left', 'the LEFT stick fully LEFT', 0, False), ('left stick right', 'the LEFT stick fully RIGHT', 0, True),
            ('left stick up', 'the LEFT stick fully UP', 1, False), ('left stick down', 'the LEFT stick fully DOWN', 1, True),
            ('right stick left', 'the RIGHT stick fully LEFT', 2, False), ('right stick down', 'the RIGHT stick fully DOWN', 3, True),
            ('D-pad up', 'UP on the D-pad', 1, False), ('D-pad right', 'RIGHT on the D-pad', 0, True)):
        until(lambda: 20 < now.get(axis, 0) < 44, 10)       # back to the middle first
        say('Push ' + ask + ' and hold it a moment')
        ok = until(lambda: now.get(axis, 31) >= 62 if high else now.get(axis, 31) <= 1)
        report(ok, 'gamepad: ' + name, 'JOYSTK(%d) = %s' % (axis, now.get(axis)))
    for name, ask, bit in (('fire', 'the BOTTOM face button (A or cross)', 0),
                           ('other fire', 'the LEFT face button (X or square)', 1)):
        until(lambda: now.get(4) == 15, 10)
        say('Hold ' + ask + ' a moment')
        report(until(lambda: not now.get(4, 15) >> bit & 1), 'gamepad: ' + name, 'buttons %s' % now.get(4))
    now.pop('key', None)
    say('Press START')
    report(until(lambda: now.get('key') == 13), 'gamepad: START is Enter')


def count(b):
    r = b.run_lines()
    return r[-1][1] if r else 0


def h_replug(b):
    n = count(b)
    at = len(b.lines)
    say('The hub must be on the board and a keyboard on the hub. Unplug the KEYBOARD from the hub')
    if not report(bool(b.wait_line(r'\[usb\] device removed', WAIT, at)), 'hub: unplug is noticed', 'from %d devices' % n):
        return
    time.sleep(2)
    at = len(b.lines)
    say('Plug the keyboard back into the hub')
    m = b.wait_line(r'\[usb\] HID mount .*\((\w+)', WAIT, at)
    report(bool(m), 'hub: replug is noticed', m.group(0)[6:] if m else '')
    one_key(b, 'hub: types after a replug')


def one_key(b, name):
    if b.start('10', 1):
        say('Press the letter A on that keyboard')
        report(keys_until(b, 'A', WAIT) == 'A', name)
    else:
        report(False, name, 'the test program did not start')


def h_new(b):
    at = len(b.lines)
    say('Plug a device that was NOT there at power-on into the hub (PIZERO-423)')
    m = b.wait_line(r'\[usb\] device attached|\[midi\] host device|\[uac\] addr', WAIT, at)
    time.sleep(2)
    report(bool(m), 'hub: a new device is noticed',
           '; '.join(l for l in b.lines[at:] if re.match(r'\[(usb|midi|uac|pad)\] (device|HID|host|addr)', l))[:300])


def h_midi(b):
    pat = r'host=(\d) hout=(\d+) hin=(\d+)'
    b.start('200', 3)
    m = b.wait_line(pat, 5)
    if not m or m.group(1) != '1':
        return report(None, 'MIDI on the host port', 'no MIDI instrument on it')
    first = int(m.group(3))
    say('Play a few notes on the MIDI instrument plugged into the board. They echo back to it')
    end = time.time() + WAIT
    while time.time() < end:
        m = b.wait_line(pat, 3) or m
        if int(m.group(3)) >= first + 6 and int(m.group(2)) >= 6:
            break
    report(int(m.group(3)) >= first + 6, 'MIDI in, host port', '%d messages' % (int(m.group(3)) - first))
    report(int(m.group(2)) >= 6, 'MIDI out, host port', '%s messages; listen for them' % m.group(2))
    b.midi.send(mido.Message('stop'))


def h_dac(b):
    m = b.wait_line(r'\[uac\] (\w+) packets=\d+ \((\d+)/s\) under=(\d+)/s', 5)
    if not m:
        return report(None, 'USB headphone DAC', 'none was there at power-on')
    b.type('FORI=1TO3:SOUND100,20:NEXT')
    r = [b.wait_line(r'\[uac\] (\w+) packets=\d+ \((\d+)/s\) under=(\d+)/s', 3) for _ in range(5)]
    r = [x for x in r if x]
    ok = bool(r) and all(980 <= int(x.group(2)) <= 1020 and x.group(3) == '0' for x in r)
    report(ok, 'USB headphone DAC', ', '.join('%s/s' % x.group(2) for x in r) + ' packets; three tones should sound')


HANDS = {'keys': h_keys, 'pad': h_pad, 'replug': h_replug, 'new': h_new, 'midi': h_midi, 'dac': h_dac}


def main():
    what, pick = (sys.argv[1:2] or ['list'])[0], sys.argv[2:]
    if what not in ('board', 'hands') or any(p not in HANDS for p in pick):
        print(__doc__)
        sys.exit('hands tests: ' + ' '.join(HANDS))
    b = Board()
    print('Board on %s, log %s\n' % (b.info.device, b.log))
    if not t_ports(b):
        sys.exit(1)
    if what == 'board':
        t_devices(b)
    print('  ...   typing the test program in', flush=True)
    b.load(what == 'hands' and 'pad' in (pick or HANDS))
    if what == 'board':
        t_typing(b)
        t_midi(b)
    else:
        for p in pick or HANDS:
            HANDS[p](b)
    t_health(b)
    b.brk()
    b.type('NEW')
    n = {w: sum(1 for r in results if r[0] == w) for w in ('PASS', 'FAIL', 'SKIP')}
    print('\n%(PASS)d passed, %(FAIL)d failed, %(SKIP)d skipped' % n)
    sys.exit(1 if n['FAIL'] else 0)


if __name__ == '__main__':
    main()

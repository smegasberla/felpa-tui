#!/usr/bin/env python3
"""End-to-end driver: runs a felpa program inside a real pseudo-terminal,
feeds its output through a VT emulator (pyte) and lets scripted steps send
keys / mouse events and inspect the resulting screen.

Usage (as a module):
    from pty_drive import Session
    s = Session(["./build/demo"], cols=100, rows=30)
    s.wait(0.5); s.send("\t"); s.wait(0.3)
    print(s.text())
    s.close()
"""
import os
import pty
import select
import signal
import struct
import fcntl
import termios
import time

import pyte


class Session:
    def __init__(self, argv, cols=100, rows=30, env=None):
        self.cols, self.rows = cols, rows
        self.screen = pyte.Screen(cols, rows)
        self.stream = pyte.ByteStream(self.screen)
        self.raw = bytearray()
        pid, fd = pty.fork()
        if pid == 0:
            e = dict(os.environ, TERM="xterm-256color", COLORTERM="truecolor")
            if env:
                e.update(env)
            os.execvpe(argv[0], argv, e)
        self.pid, self.fd = pid, fd
        fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        self.alive = True

    def _pump(self, timeout):
        end = time.time() + timeout
        while True:
            left = end - time.time()
            if left <= 0:
                break
            r, _, _ = select.select([self.fd], [], [], left)
            if not r:
                break
            try:
                data = os.read(self.fd, 65536)
            except OSError:
                self.alive = False
                break
            if not data:
                self.alive = False
                break
            self.raw.extend(data)
            self.stream.feed(data)

    def wait(self, seconds):
        self._pump(seconds)

    def send(self, data):
        if isinstance(data, str):
            data = data.encode()
        os.write(self.fd, data)
        self._pump(0.15)

    def resize(self, cols, rows):
        self.cols, self.rows = cols, rows
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        os.kill(self.pid, signal.SIGWINCH)
        self.screen.resize(rows, cols)
        self._pump(0.3)

    def text(self):
        return "\n".join(line.rstrip() for line in self.screen.display)

    def cell(self, x, y):
        return self.screen.buffer[y][x]

    def close(self):
        if self.alive:
            try:
                os.write(self.fd, b"\x11")          # Ctrl+Q
            except OSError:
                pass
            self._pump(0.3)
        try:
            os.kill(self.pid, signal.SIGKILL)
        except OSError:
            pass
        try:
            _, status = os.waitpid(self.pid, 0)
        except ChildProcessError:
            status = None
        try:
            os.close(self.fd)
        except OSError:
            pass
        return status

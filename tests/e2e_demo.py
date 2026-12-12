#!/usr/bin/env python3
"""End-to-end checks for the demo running in a real pseudo-terminal."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from pty_drive import Session

BIN = sys.argv[1] if len(sys.argv) > 1 else "build/demo"
failures = []

def check(cond, what):
    print(("  ok   " if cond else "  FAIL ") + what)
    if not cond:
        failures.append(what)

s = Session([BIN], cols=100, rows=30)
s.wait(1.2)
t = s.text()
check("Dashboard" in t and "CPU" in t, "dashboard renders")
check("uptime 00:00:0" in t, "uptime clock ticks")
check("Count  0" in t, "counter starts at 0")

s.send("\t"); s.send("\t"); s.send("\r"); s.wait(0.3)
check("Count  1    (x2 = 2)" in s.text(), "Tab Tab Enter increments count, computed x2 updates")

s.send("2"); s.wait(0.5)
t = s.text()
check("╭─ Tasks" in t, "key '2' switches to Tasks page")
check("▸   Tasks" in t, "sidebar selection follows page switch")

s.send("\t"); s.send("buy milk"); s.send("\r"); s.wait(0.3)
check("buy milk" in s.text(), "typed task appears in list")

s.send("3"); s.wait(0.5)
s.send("\t"); s.send(" "); s.wait(1.0)
c = s.cell(5, 10)
check(c.bg == "ffffff", "theme checkbox switches to light background")

s.send("\x11")          # Ctrl+Q
s.wait(0.5)
check(not s.alive, "Ctrl+Q exits")
raw = bytes(s.raw)
check(b"\x1b[?1049h" in raw and b"\x1b[?1049l" in raw, "alternate screen entered and left")
check(b"\x1b[?25h" in raw, "cursor restored")
check(b"\x1b[?1000l" in raw, "mouse reporting disabled on exit")
status = s.close()
check(status is not None and os.waitstatus_to_exitcode(status) == 0, "exit code 0")

print("\n%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)

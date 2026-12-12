"""Drives examples/opencode in a pty, checks each screen's text, and saves PNG screenshots.

Usage: python3 tests/e2e_opencode.py [outdir]
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
from pty_drive import Session  # noqa: E402
from screenshot import snapshot  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build")
ENV = {"TERM": "xterm-256color", "COLORTERM": "truecolor", "LANG": "C.UTF-8"}
ENTER, ESC, TAB = "\r", "\x1b", "\t"
UP, DOWN = "\x1b[A", "\x1b[B"
CTRL_P, CTRL_Q = "\x10", "\x11"
failures = []


def check(name, cond):
    print(("  ok   " if cond else "  FAIL ") + name)
    if not cond:
        failures.append(name)


def settle(s, seconds=1.0):
    s.wait(seconds)


def find(text, needle):
    """Returns (row, col) of needle on the screen, or None."""
    for r, line in enumerate(text.split("\n")):
        c = line.find(needle)
        if c >= 0:
            return r, c
    return None


def click(s, col, row, button=0):
    """SGR mouse press and release at 0-based screen cell (col, row)."""
    x, y = col + 1, row + 1
    s.send("\x1b[<%d;%d;%dM" % (button, x, y))
    s.send("\x1b[<%d;%d;%dm" % (button, x, y))


def wheel(s, col, row, up, times):
    for _ in range(times):
        s.send("\x1b[<%d;%d;%dM" % (64 if up else 65, col + 1, row + 1))


def mouse_tests():
    print("mouse:")
    s = Session([os.path.join(ROOT, "build", "opencode")], cols=120, rows=40, env=ENV)
    try:
        settle(s, 1.2)
        s.send("/mo")
        settle(s, 0.5)
        pos = find(s.text(), "/models")
        check("palette filters to /models", pos is not None and "/agents" not in s.text())
        if pos:
            click(s, pos[1] + 2, pos[0])
            settle(s, 0.6)
        check("clicking a palette row runs the command", "Select model" in s.text())

        pos = find(s.text(), "Beam Contributor")
        check("model dialog lists Beam Contributor", pos is not None)
        if pos:
            click(s, pos[1] + 3, pos[0])
            settle(s, 0.6)
        check("clicking a model closes the dialog", "Select model" not in s.text())
        check("clicked model becomes the prompt model", "Beam Contributor" in s.text())
        snapshot(s, os.path.join(OUT, "oc_5_mouse_model.png"))
    finally:
        s.close()

    s = Session([os.path.join(ROOT, "build", "opencode")], cols=120, rows=40, env=ENV)
    try:
        settle(s, 1.2)
        s.send("/")
        settle(s, 0.5)
        pos = find(s.text(), "/agents")
        wheel(s, 40, pos[0] if pos else 20, up=False, times=12)
        settle(s, 0.4)
        text = s.text()
        check("wheel down moves the palette selection and scrolls it", "/new" in text and "/agents" not in text)
        s.send(ESC)
        settle(s, 0.3)
        s.close()
        s = Session([os.path.join(ROOT, "build", "opencode")], cols=120, rows=40, env=ENV)
        settle(s, 1.2)
        for i in range(6):
            s.send("message number %d with enough words to wrap across the column so the list grows" % (i + 1))
            s.send(ENTER)
            settle(s, 0.6)
        settle(s, 1.0)
        check("newest message is visible at the bottom", "message number 6" in s.text())
        check("oldest message is scrolled out of view", "message number 1" not in s.text())
        wheel(s, 40, 20, up=True, times=25)
        settle(s, 0.4)
        check("wheel up scrolls back to the first message", "message number 1" in s.text())
    finally:
        s.close()


def main():
    os.makedirs(OUT, exist_ok=True)
    s = Session([os.path.join(ROOT, "build", "opencode")], cols=120, rows=40, env=ENV)
    try:
        settle(s, 1.5)
        home = s.text()
        check("home shows logo prompt placeholder", "nything" in home and "Fix broken tests" in home)
        check("home shows update line", "/update to install v2.5.1" in home)
        check("home shows hint row", "shift+tab agents" in home and "ctrl+p commands" in home)
        check("home footer shows MCP and plugin failures", "2 MCP failed" in home and "4 plugins failed" in home)
        snapshot(s, os.path.join(OUT, "oc_1_home.png"))

        s.send("/")
        settle(s, 0.8)
        pal = s.text()
        check("typing / opens the command palette", "/agents" in pal and "Switch agent" in pal)
        check("palette lists clear, connect and code-review", "/clear" in pal and "/connect" in pal and "/code-review" in pal)
        snapshot(s, os.path.join(OUT, "oc_2_palette.png"))

        s.send(ESC)
        settle(s, 0.5)
        check("Esc empties the prompt and closes the palette", "/agents" not in s.text())

        s.send(CTRL_P)
        settle(s, 0.5)
        check("Ctrl+P opens the palette", "/agents" in s.text())
        s.send("mo")
        settle(s, 0.4)
        check("palette filters as you type", "/models" in s.text() and "/agents" not in s.text())
        s.send(ENTER)
        settle(s, 0.8)
        dlg = s.text()
        check("Enter on /models opens Select model", "Select model" in dlg)
        check("model dialog shows sections and models", "Favorites" in dlg and "Recent" in dlg and "OpenCode Go" in dlg and "Big Pickle" in dlg)
        snapshot(s, os.path.join(OUT, "oc_3_models.png"))
        s.send("beam")
        settle(s, 0.4)
        check("model search filters the list", "Beam Contributor" in s.text() and "Muse Ember" not in s.text())
        s.send(ESC)
        settle(s, 0.5)
        check("Esc closes the model dialog", "Select model" not in s.text())

        s.send("Hello")
        settle(s, 0.3)
        s.send(ENTER)
        settle(s, 0.6)
        mid = s.text()
        check("sending a message opens the session view", "New session" in mid and "Sidebar" not in mid)
        check("user message is shown", "Hello" in mid)
        settle(s, 2.0)
        sess = s.text()
        check("assistant reply streams in", "Hello! How can I help you today?" in sess)
        check("reply meta line shows agent and model", "Build" in sess and "SubQ Savant 1.4 Free" in sess and "tok/s" in sess)
        check("sidebar shows context and MCP status", "Context" in sess and "tokens" in sess and "Connected" in sess and "Error" in sess)
        check("status row shows token count and ctrl+p", "ctrl+p commands" in sess)
        snapshot(s, os.path.join(OUT, "oc_4_session.png"))

        s.send(CTRL_Q)
        settle(s, 1.0)
        check("Ctrl+Q exits", not s.alive)
    finally:
        s.close()
    mouse_tests()
    print("\n%d failure(s)" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

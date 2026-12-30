"""Checks the keys typed in a terminal of Windows, and that this terminal does not change.

Usage: python windows.py PROGRAM, where PROGRAM is keys.azr once built.
"""

import ctypes
import msvcrt
import queue
import subprocess
import sys
import threading
from ctypes import wintypes

kernel = ctypes.WinDLL("kernel32", use_last_error=True)
kernel.CreateFileW.restype = wintypes.HANDLE
OLD_CODE_PAGE = 850
started = []  # Those of a test that failed would take the keys of the next one.


class KeyEvent(ctypes.Structure):
    _fields_ = [("down", wintypes.BOOL), ("repeat", wintypes.WORD), ("code", wintypes.WORD),
                ("scan", wintypes.WORD), ("character", wintypes.WCHAR), ("state", wintypes.DWORD)]


class Record(ctypes.Structure):
    _fields_ = [("kind", wintypes.WORD), ("key", KeyEvent)]


class Program:
    """keys.azr, whose input is the terminal, and whose output comes to us."""

    def __init__(self, terminal):
        self.terminal = terminal
        kernel.SetConsoleOutputCP(OLD_CODE_PAGE)
        kernel.SetConsoleCtrlHandler(None, False)  # The program inherits what we ignore.
        self.before = self.state()
        self.process = subprocess.Popen([sys.argv[1]], stdin=TERMINAL_FILE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        started.append(self.process)
        self.lines = queue.Queue()
        threading.Thread(target=self.read, daemon=True).start()
        self.expect("ready")

    def read(self):
        for line in self.process.stdout:
            self.lines.put(line.decode().strip())

    def expect(self, wanted):
        try:
            line = self.lines.get(timeout=20)
        except queue.Empty:
            line = "nothing"
        assert line == wanted, f"{line!r} instead of {wanted!r}"

    def state(self):
        mode = wintypes.DWORD()
        assert kernel.GetConsoleMode(self.terminal, ctypes.byref(mode)), ctypes.get_last_error()
        return mode.value, kernel.GetConsoleOutputCP()

    def type(self, characters, code=0, down=True):
        # As with a real keyboard, each key has its scan code: Windows joins two presses in a row
        # that have the same one and the same character.
        records = (Record * len(characters))(
            *(Record(1, KeyEvent(down, 1, code, code, character, 0)) for character in characters))
        written = wintypes.DWORD()
        assert kernel.WriteConsoleInputW(self.terminal, records, len(records),
                                         ctypes.byref(written))

    def stop(self):
        code = self.process.wait(timeout=20)
        assert self.state() == self.before, f"{self.state()} instead of {self.before}"
        return code


def test_keys(terminal):
    program = Program(terminal)
    for character, code, wanted in [
            ("a", 0x41, "<a>"), ("é", 0, "<é>"), ("\r", 0x0D, "<enter>"), ("\b", 8, "<backspace>"),
            ("\x1b", 0x1B, "<escape>"), ("\0", 0x26, "<up>"), ("\0", 0x22, "<page_down>"),
            ("\0", 0x70, "<f1>"), ("\0", 0x7B, "<f12>"), ("\x01", 0x41, "<ctrl+a>")]:
        program.type("\0", 0x10)  # Shift alone has no name.
        program.type(character, code)
        program.type(character, code, down=False)
        program.expect(wanted)
    program.type("\ud83d\ude00")  # A character in two halves.
    program.expect("<😀>")
    program.type("q")
    program.expect("<q>")
    assert program.stop() == 0


def test_line(terminal):
    program = Program(terminal)
    program.type("l")
    program.expect("<l>")
    for character in "hi\r":
        program.type(character, 0x0D if character == "\r" else 0)
    program.expect("hi")
    program.type("e")
    program.expect("<e>")
    assert program.stop() == 1


def test_limits(terminal):
    program = Program(terminal)
    program.type("t")
    program.expect("<t>")
    program.type("\0", 0x10)  # Shift alone does not end the wait.
    program.expect("<timeout> true")
    program.expect("sleep")
    program.type("\0", 0x26)
    program.type("\0", 0x26, down=False)
    for wanted in ["<up>", "<timeout>", "long"]:
        program.expect(wanted)
    program.type("b")
    program.expect("<b>")
    program.type("w")
    program.expect("<w>")
    assert program.stop() == 1


def test_ctrl_c(terminal):
    program = Program(terminal)
    # Both programs of this terminal receive it. Only once it is started: it would inherit this.
    kernel.SetConsoleCtrlHandler(None, True)
    kernel.GenerateConsoleCtrlEvent(0, 0)
    code = program.stop()
    assert code != 0, code


def run_in_new_terminal():
    """The terminal of the tests is not always real, and must not receive these keys. The new one
    has no window, which would hide the work of the user."""
    result = subprocess.run([sys.executable, *sys.argv, "inside"], capture_output=True, text=True,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    print(result.stdout + result.stderr, end="")
    sys.exit(result.returncode)


def main():
    terminal = wintypes.HANDLE(msvcrt.get_osfhandle(TERMINAL_FILE.fileno()))
    failures = 0
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            try:
                test(terminal)
            except (AssertionError, subprocess.TimeoutExpired) as error:
                print(f"FAILED {name}: {error!r}")
                failures += 1
            for process in started:
                process.kill()
    print("keys in a terminal: " + ("OK" if failures == 0 else f"{failures} failure(s)"))
    sys.exit(1 if failures > 0 else 0)


if len(sys.argv) == 2:
    run_in_new_terminal()
TERMINAL_FILE = open("CONIN$", "r+b", buffering=0)
main()

"""Checks the keys typed in a terminal of Linux, and that this terminal is always put back.

Usage: python linux.py PROGRAM, where PROGRAM is keys.azr once built.
"""

import os
import pty
import select
import signal
import sys
import termios
import time


class Program:
    """keys.azr in a new terminal, of which we are the keyboard and the screen."""

    def __init__(self, prepare=lambda: None):
        self.screen, self.slave = pty.openpty()
        self.before = termios.tcgetattr(self.slave)
        self.text = ""
        self.pid = os.fork()
        if self.pid == 0:
            os.setsid()
            for number in range(3):
                os.dup2(self.slave, number)
            # The terminal then sends Ctrl-C to the program.
            os.close(os.open(os.ttyname(0), os.O_RDWR))
            prepare()
            os.execv(sys.argv[1], [sys.argv[1]])
        self.wait_for("ready")
        self.wait_for_mode(False)

    def wait_for(self, text):
        end = time.time() + 20
        while text not in self.text:
            assert select.select([self.screen], [], [], end - time.time())[0], self.text
            self.text += os.read(self.screen, 1000).decode()

    def is_restored(self):
        return termios.tcgetattr(self.slave) == self.before

    def wait_for_mode(self, is_restored):
        end = time.time() + 20
        while self.is_restored() != is_restored:
            assert time.time() < end, "the mode of the terminal does not change"
            time.sleep(0.01)

    def type(self, typed, shown):
        """typed is a key, which must not come before the program waits for it."""
        self.wait_for_mode(False)
        os.write(self.screen, typed)
        self.wait_for(shown)

    def stop(self):
        """How the program ended. The terminal must be as before."""
        end = time.time() + 20
        status = (0, 0)
        while status[0] == 0:
            assert time.time() < end, "the program does not stop"
            status = os.waitpid(self.pid, os.WNOHANG)
            time.sleep(0.01)
        assert self.is_restored(), "the terminal is not put back"
        return os.waitstatus_to_exitcode(status[1])


def test_keys():
    program = Program()
    program.type(b"a", "<a>")
    program.type("é".encode(), "<é>")
    program.type(b"\x1b[A", "<up>")
    program.type(b"\x1b", "<escape>")
    program.type(b"\r", "<enter>")
    program.type(b"bc", "<c>")
    # Shown by print only, never by the terminal.
    names = ["ready", "<a>", "<é>", "<up>", "<escape>", "<enter>", "<b>", "<c>"]
    assert program.text.split() == names, program.text
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_line():
    """read_line works as usual between two keys: it waits for Enter, and shows the text."""
    program = Program()
    program.type(b"l", "<l>")
    program.wait_for_mode(True)
    os.write(program.screen, b"hello")
    program.wait_for("hello")
    os.write(program.screen, b"\x7f!\r")
    program.wait_for("hell!")
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_limits():
    program = Program()
    program.type(b"t", "<timeout> true")
    program.wait_for("sleep")
    os.write(program.screen, b"\x1b[A")
    program.wait_for("<up>")
    program.wait_for("long")
    assert program.text.count("<timeout>") == 2, program.text
    assert "[A" not in program.text, program.text  # Not even between two calls.
    program.type(b"b", "<b>")
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_stop_with_a_limit():
    program = Program()
    program.type(b"t", "long")
    program.wait_for_mode(False)
    os.write(program.screen, b"\x03")
    assert program.stop() == -signal.SIGINT


def test_signals_between_limits():
    for number in [signal.SIGINT, signal.SIGTERM, signal.SIGQUIT, signal.SIGPIPE]:
        # Python ignores SIGPIPE, and the program would inherit it.
        program = Program(lambda: signal.signal(signal.SIGPIPE, signal.SIG_DFL))
        program.type(b"t", "sleep")
        os.kill(program.pid, number)
        assert program.stop() == -number


def test_pause_between_limits():
    program = Program()
    program.type(b"t", "sleep")
    os.kill(program.pid, signal.SIGTSTP)  # As in test_pause, the program goes on.
    program.wait_for_mode(True)
    program.wait_for("long")
    program.type(b"b", "<b>")
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_stop_after_limit():
    for key, shown, code in [(b"x", "", 0), (b"e", "stopped", 1), (b"r", "too many nested", 1)]:
        program = Program()
        program.type(b"s", "<s>")
        program.type(key, shown)
        assert program.stop() == code


def test_line_after_limit():
    program = Program()
    program.type(b"s", "<s>")
    program.type(b"l", "")
    program.wait_for_mode(True)
    os.write(program.screen, b"hello")
    program.wait_for("hello")
    os.write(program.screen, b"\r")
    assert program.stop() == 0


def test_wrong_limit():
    program = Program()
    program.type(b"w", "read_key: -1.0 is not a possible duration")
    assert program.stop() == 1


def test_error():
    program = Program()
    program.type(b"e", "stopped")
    assert program.stop() == 1


def test_keyboard_stop():
    for key, expected in [(b"\x03", signal.SIGINT), (b"\x1c", signal.SIGQUIT)]:
        program = Program()
        os.write(program.screen, key)
        assert program.stop() == -expected


def test_signals():
    for number in [signal.SIGTERM, signal.SIGHUP, signal.SIGINT]:
        program = Program()
        os.kill(program.pid, number)
        assert program.stop() == -number


def test_stop_in_a_key():
    """The signal comes when the key has started, but does not go on."""
    for start in [b"\x1b[", b"\xc3"]:
        program = Program()
        os.write(program.screen, start)
        time.sleep(0.01)
        os.write(program.screen, b"\x03")
        assert program.stop() == -signal.SIGINT


def test_flow_keys():
    """Outside of read_key, Ctrl-S freezes the terminal until Ctrl-Q."""
    program = Program()
    program.type(b"\x13", "<ctrl+s>")
    program.type(b"\x11", "<ctrl+q>")
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_ignored_signal():
    """nohup asks to ignore SIGHUP: the program goes on."""
    program = Program(lambda: signal.signal(signal.SIGHUP, signal.SIG_IGN))
    os.kill(program.pid, signal.SIGHUP)
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_pause():
    """Ctrl-Z gives the terminal back, and fg takes it again."""
    program = Program()
    for _ in range(2):
        os.kill(program.pid, signal.SIGTSTP)
        # Without a shell, the system does not stop the program, which goes on waiting for a key.
        program.type(b"a", "<a>")
        program.text = ""
    os.kill(program.pid, signal.SIGSTOP)
    os.waitpid(program.pid, os.WUNTRACED)
    os.kill(program.pid, signal.SIGCONT)
    program.type(b"q", "<q>")
    assert program.stop() == 0


def test_end():
    program = Program()
    program.type(b"\x04", "<ctrl+d>")  # Not the end of the input: only a key.
    program.type(b"q", "<q>")
    assert program.stop() == 0


def main():
    failures = 0
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            try:
                test()
            except AssertionError as error:
                print(f"FAILED {name}: {error}")
                failures += 1
    print("keys in a terminal: " + ("OK" if failures == 0 else f"{failures} failure(s)"))
    sys.exit(1 if failures > 0 else 0)


main()

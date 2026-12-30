"""Checks the names of the keys given by a file, on Linux and on Windows.

Usage: python names.py PROGRAM, where PROGRAM is keys.azr once built.
"""

import subprocess
import sys

CASES = [
    (b"aZ 9~", ["a", "Z", " ", "9", "~"]),
    ("é€😀".encode(), ["é", "€", "😀"]),
    (b"\n\r\t\x7f\b", ["enter", "enter", "tab", "backspace", "backspace"]),
    (b"\x01\x04\x1a", ["ctrl+a", "ctrl+d", "ctrl+z"]),
    (b"\x1b[A\x1b[B\x1b[C\x1b[D\x1bOA", ["up", "down", "right", "left", "up"]),
    (b"\x1b[1;5C\x1b[3;2~\x1b[Z", ["right", "delete", "tab"]),  # With Ctrl or Shift.
    (b"\x1b[H\x1b[F\x1b[1~\x1b[4~\x1b[2~\x1b[5~\x1b[6~",
     ["home", "end", "home", "end", "insert", "page_up", "page_down"]),
    (b"\x1bOP\x1b[15~\x1b[24~\x1b[[E", ["f1", "f5", "f12", "f5"]),
    (b"\x1b\x1b", ["escape"]),
    (b"\x1b\x1b[A", ["up"]),  # Alt and an arrow, in some terminals.
    (b"a\r\nb\r", ["a", "enter", "b", "enter"]),
    (b"a\x1b", ["a", "escape"]),
    (b"\x1bx", ["x"]),  # Alt is ignored.
    # Without a name, or wrong: skipped.
    (b"\0\x1c\x1b[99~\x1b[999999999999999999999~\x1b[\x80\xc3(a", ["a"]),
    (b"\x1b[", []),
    (b"\xe2\x82", []),
    (b"labc\nd", ["l", "d"]),  # read_line takes the rest of the line.
    (b"tabcd", ["t", "a", "b", "c", "d"]),  # A file never makes anyone wait.
    (b"", []),
]


def main():
    failures = 0
    for typed, expected in CASES:
        result = subprocess.run([sys.argv[1]], input=typed, capture_output=True, timeout=20)
        lines = result.stdout.decode().replace("\r", "").splitlines()
        names = [line[1:line.rindex(">")] for line in lines if line.startswith("<")]
        if names != expected or lines[-1] != "end" or result.returncode != 0:
            print(f"FAILED {typed}: {lines} {result.stderr}")
            failures += 1
    print("names of the keys: " + ("OK" if failures == 0 else f"{failures} failure(s)"))
    sys.exit(1 if failures > 0 else 0)


main()

"""Mistreats azur lsp: files cut at random, memory, speed.

Usage: python3 tests/lsp/stress.py COMPILER FOLDER cut SEED TRIALS
       python3 tests/lsp/stress.py COMPILER FOLDER memory
       python3 tests/lsp/stress.py COMPILER FOLDER speed

SEED chooses the files cut at random: the same one always gives the same files. TRIALS is their
number.
"""

import glob
import os
import random
import sys
import time

from client import Editor, address_of, at

COMPILER, FOLDER, TEST = sys.argv[1:4]
MAIN = os.path.join(FOLDER, "stress.azr")

# What an author or a bad paste can leave anywhere.
PIECES = ["(", ")", "{", "}", "[", "]", "\"", "`", "`{", "--", "--[[", "end", "then", "do", "else",
          "function", "local", "return", "=", ".", ":", ",", "T?", "nil", "if", "for", "in", "\n",
          "import \"", "type", "export", "extern", "match", "é", "😀", "\0", "\r\n", "9" * 40, "_"]


def read_examples():
    paths = [path for folder in ["examples", "tests/programs", "tests/errors", "runtime/std"]
             for path in glob.glob(f"{folder}/**/*.azr", recursive=True)]
    texts = []
    for path in sorted(paths):
        with open(path, "rb") as file:
            texts.append(file.read().decode("utf-8", "replace"))
    assert len(texts) > 100, len(texts)
    return texts


def damage(chance, text):
    """The text cut, or without a part, or with a piece added. Returns it with a position."""
    first = chance.randrange(len(text) + 1)
    kind = chance.randrange(3)
    if kind == 0:
        text = text[:first]
    elif kind == 1:
        last = min(len(text), first + chance.randrange(1, 60))
        text = text[:first] + text[last:]
    else:
        piece = chance.choice(PIECES)
        text = text[:first] + piece + text[first:]
        first += len(piece)
    return text, min(first, len(text))


REQUESTS = ["completion", "hover", "signatureHelp", "definition", "prepareRename", "rename",
            "formatting", "onTypeFormatting"]


def ask_about_damaged(editor, method, text, offset):
    try:
        editor.answer("textDocument/" + method, {**at(MAIN, text, offset), "newName": "other"})
    except AssertionError:
        with open(MAIN, "w", encoding="utf-8", newline="") as file:
            file.write(text)
        print(f"FAILED {method} at {at(MAIN, text, offset)['position']} of {MAIN}")
        raise


def test_cut(editor):
    """No answer matters here: the server must only stay alive and answer everything."""
    seed, trials = int(sys.argv[4]), int(sys.argv[5])
    chance = random.Random(seed)
    texts = read_examples()
    slowest = 0
    for _ in range(trials):
        text, place = damage(chance, chance.choice(texts))
        editor.change(MAIN, text)
        for offset in [place, chance.randrange(len(text) + 1)]:
            for method in REQUESTS:
                start = time.perf_counter()
                ask_about_damaged(editor, method, text, offset)
                slowest = max(slowest, time.perf_counter() - start)
    print(f"  {trials} damaged files of seed {seed}, slowest answer: {1000 * slowest:.0f} ms")


# --- Memory ---

def used_memory(process):
    """In bytes, or None if the system does not say."""
    if os.name != "nt":
        with open(f"/proc/{process.pid}/statm", encoding="ascii") as file:
            return int(file.read().split()[1]) * os.sysconf("SC_PAGE_SIZE")
    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
            (f"value{i}", ctypes.c_size_t) for i in range(8)]

    counters = Counters(size=ctypes.sizeof(Counters))
    get = ctypes.WinDLL("psapi").GetProcessMemoryInfo
    get.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
    get(int(process._handle), ctypes.byref(counters), ctypes.sizeof(counters))
    return counters.value7  # What it alone uses.


def long_program(lines):
    """A program of this many lines, without any error."""
    text = "type Point = { x: int, y: int }\n\n"
    index = 0
    while text.count("\n") < lines - 5:
        text += (f"-- Adds {index}.\nfunction add_{index}(p: Point, names: {{string}}): int\n"
                 f"  local total = p.x + {index}\n  for i, name in ipairs(names) do\n"
                 "    if name:contains(\"a\") then\n      total += i * p.y\n    end\n  end\n"
                 "  return total\nend\n\n")
        index += 1
    return text + "function main()\n  print(add_0({ x = 1, y = 2 }, { \"a\" }))\nend\n"


def edit_many_times(editor, text, count):
    offset = text.index("p.x") + 2
    for i in range(count):
        editor.change(MAIN, text + f"-- {i}\n" + ("local = (" if i % 2 == 0 else ""))
        for method in REQUESTS:
            editor.answer("textDocument/" + method,
                          {**at(MAIN, text, offset), "newName": "other"})


def test_memory(editor):
    text = long_program(300)
    edit_many_times(editor, text, 60)
    before = used_memory(editor.server)
    edit_many_times(editor, text, 300)
    growth = used_memory(editor.server) - before
    print(f"  memory after 300 more changes: {growth / 1024:+.0f} KiB")
    assert growth < 2 * 1024 * 1024, growth


# --- Speed ---

def test_speed(editor):
    """Less than 100 ms on 1,000 lines, between a change and any answer. The middle of nine
    trials: another program can slow one of them."""
    text = long_program(1000)
    assert 990 <= text.count("\n") <= 1010
    editor.change(MAIN, text)
    assert editor.errors_of(MAIN) == []
    offset = text.rindex("p.x") + 2
    for method in REQUESTS:
        times = []
        for i in range(9):
            start = time.perf_counter()
            editor.change(MAIN, text + f"-- {i}\n")
            answer = editor.answer("textDocument/" + method,
                                   {**at(MAIN, text, offset), "newName": "other"})
            times.append(1000 * (time.perf_counter() - start))
        assert "result" in answer or method == "signatureHelp", answer
        middle = sorted(times)[4]
        print(f"  1,000 lines, change then {method}: {middle:.1f} ms")
        assert middle < 100, method


def main():
    os.makedirs(FOLDER, exist_ok=True)
    editor = Editor(COMPILER)
    editor.open(MAIN, "")
    {"cut": test_cut, "memory": test_memory, "speed": test_speed}[TEST](editor)
    editor.close(MAIN)
    editor.stop()


main()

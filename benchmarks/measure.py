"""Measures the programs of this folder in Azur, Python and JavaScript.

Usage, from the root of the project: python3 benchmarks/measure.py
Prints a Markdown table: best time of 5 runs, maximum memory and
number of lines, without the empty lines or the comments.
"""

import os
import subprocess
import sys
import tempfile
import time

FOLDER = os.path.dirname(os.path.abspath(__file__))
AZUR = os.path.join(FOLDER, "..", "build", "azur")
PROGRAMS = ["compute", "strings", "structs", "arrays", "mixed"]
RUNS = 5


def launch(launcher, command):
    """Returns the time in seconds, the memory in MB and the printed text."""
    result = launcher + ".txt"
    start = time.perf_counter()
    output = subprocess.run([launcher, result, *command], stdout=subprocess.PIPE)
    elapsed = time.perf_counter() - start
    if output.returncode != 0:
        sys.exit(f"failure of {command}")
    with open(result) as file:
        return elapsed, int(file.read()) / 1024, output.stdout


def count_lines(path, comment):
    with open(path) as file:
        lines = [line.strip() for line in file]
    return sum(1 for line in lines if line and not line.startswith(comment))


def main():
    print("| Program | Language | Time | Memory | Lines |")
    print("| --- | --- | --- | --- | --- |")
    with tempfile.TemporaryDirectory() as temporary:
        launcher = os.path.join(temporary, "memory")
        source = os.path.join(FOLDER, "memory.c")
        subprocess.run(["cc", "-O1", source, "-o", launcher], check=True)
        for name in PROGRAMS:
            source = os.path.join(FOLDER, name)
            copy = os.path.join(temporary, name + ".azr")
            with open(source + ".azr") as input_file, open(copy, "w") as output_file:
                output_file.write(input_file.read())
            subprocess.run([AZUR, "build", copy], check=True)
            languages = [
                ("Azur", [os.path.join(temporary, name)], ".azr", "--"),
                ("Python", ["python3", source + ".py"], ".py", "#"),
                ("JavaScript", ["node", source + ".js"], ".js", "//"),
            ]
            expected = None
            for language, command, extension, comment in languages:
                measures = [launch(launcher, command) for _ in range(RUNS)]
                text = measures[0][2]
                expected = expected or text
                if text != expected:
                    sys.exit(f"{name}: {language} does not print the same as Azur")
                elapsed = min(measure[0] for measure in measures)
                memory = max(measure[1] for measure in measures)
                lines = count_lines(source + extension, comment)
                print(f"| {name} | {language} | {elapsed:.2f} s | {memory:.1f} MB | {lines} |",
                      flush=True)


main()

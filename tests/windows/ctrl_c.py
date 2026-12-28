"""Checks what a stop request does to azur run, on Windows.

Usage: python ctrl_c.py AZUR.EXE FOLDER
The program must stop, and azur must delete its temporary files. Windows only lets a program
send Ctrl-Break to another one, not Ctrl-C: azur treats them in the same way.
"""

import os
import signal
import subprocess
import sys

PROGRAM = """import "std/time" as time
function main()
  print("ready")
  time.sleep(60.0)
  print("not stopped")
end
"""


def main():
    azur, folder = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    temporary = os.path.join(folder, "temporary")
    os.makedirs(temporary, exist_ok=True)
    source = os.path.join(folder, "wait.azr")
    with open(source, "w") as file:
        file.write(PROGRAM)
    # The sleep of std/time writes what was printed first.
    process = subprocess.Popen(
        [azur, "run", source], stdout=subprocess.PIPE, text=True,
        env={**os.environ, "TMP": temporary, "TEMP": temporary},
        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    first = process.stdout.readline().strip()
    process.send_signal(signal.CTRL_BREAK_EVENT)
    rest, _ = process.communicate(timeout=20)
    left = os.listdir(temporary)
    if first != "ready" or rest != "" or process.returncode == 0 or left:
        sys.exit(f"stop request: FAILED: {first!r} {rest!r} {process.returncode} {left}")
    print("stop request: OK")


main()

"""Tests azur on Windows as a user has it: installed by setup.exe, without MSYS2 nor C compiler.

Usage, from the root of the project: python tests/windows/installed.py SETUP.EXE ARCHIVE.ZIP
Installs azur, uses it, then uninstalls it: to run on a computer of GitHub, not on yours.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time
import winreg
import zipfile

WINDOWS = os.environ["SystemRoot"]
SYSTEM_PATH = f"{WINDOWS}\\System32;{WINDOWS}"
FOLDER = os.path.join(os.environ["LOCALAPPDATA"], "Programs", "Azur")
failures = 0


def check(name, actual, expected):
    global failures
    if actual != expected:
        failures += 1
        print(f"FAILED {name}: expected {expected!r}, got {actual!r}")


def user_path():
    """The PATH of the user in the registry, and its kind. None if there is none."""
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment") as key:
        try:
            return winreg.QueryValueEx(key, "Path")
        except FileNotFoundError:
            return None


def set_user_path(value):
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment", 0, winreg.KEY_WRITE) as key:
        if value is not None:
            winreg.SetValueEx(key, "Path", 0, value[1], value[0])
        elif user_path() is not None:
            winreg.DeleteValue(key, "Path")


def run(command, path, folder, **variables):
    """Returns the exit code and what the program printed, errors included."""
    program = shutil.which(command[0], path=path)
    if program is None:
        return None, f"{command[0]} not found"
    result = subprocess.run([program, *command[1:]], cwd=folder, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120,
                            env={**os.environ, "PATH": path, **variables})
    return result.returncode, result.stdout.decode("utf-8")


def write(path, text):
    with open(path, "w", encoding="utf-8", newline="") as file:
        file.write(text)


def test_programs(path, folder):
    check("version", run(["azur", "--version"], path, folder)[0], 0)
    check("init", run(["azur", "init"], path, folder)[0], 0)
    check("run", run(["azur", "run", "main.azr"], path, folder), (0, "Hello!\n"))
    write(os.path.join(folder, "été.azr"),
          'import "std/file" as file\r\nfunction main()\r\n'
          '  file.write("œuf.txt", program_args()[1])\r\n  print(file.read("œuf.txt"))\r\n'
          "  print(file.list(\".\"):find(\"œuf.txt\") ~= nil)\r\nend\r\n")
    check("accents", run(["azur", "run", ".\\été.azr", "ça * va"], path, folder),
          (0, "ça * va\ntrue\n"))
    check("build", run(["azur", "build", "été.azr", "--release"], path, folder), (0, ""))
    # Alone, elsewhere, without anything of azur in the PATH.
    alone = os.path.join(folder, "alone")
    os.makedirs(alone)
    shutil.copy(os.path.join(folder, "été.exe"), alone)
    check("executable alone", run([os.path.join(alone, "été.exe"), "x"], SYSTEM_PATH, alone),
          (0, "x\ntrue\n"))
    code, text = run(["azur", "check", "missing.azr"], path, folder)
    check("missing file", (code, "E0902" in text), (1, True))


def test_packages(path, folder):
    repository = os.path.join(folder, "shapes")
    os.makedirs(repository)
    write(os.path.join(repository, "azur.toml"),
          'format = 1\nname = "shapes"\nversion = "1.0.0"\n')
    write(os.path.join(repository, "shapes.azr"),
          'export function area(): int\n  return 6\nend\n')
    for command in (["init", "-q"], ["add", "-A"], ["commit", "-q", "-m", "one"], ["tag", "v1.0.0"]):
        code, text = run(["git", "-c", "user.name=test", "-c", "user.email=test@example.com",
                          *command], path, repository)
        check(f"git {command[0]}", (code, text if code else ""), (0, ""))
    project = os.path.join(folder, "project")
    os.makedirs(project)
    run(["azur", "init"], path, project)
    # A git.exe left in a project must never be started.
    shutil.copy(os.path.join(WINDOWS, "System32", "where.exe"), os.path.join(project, "git.exe"))
    code, text = run(["azur", "add", "..\\shapes@1.0.0"], path, project)
    check("add", (code, "shapes 1.0.0" in text), (0, True))
    write(os.path.join(project, "main.azr"),
          'import "pkg/shapes" as shapes\nfunction main()\n  print(shapes.area())\nend\n')
    check("package", run(["azur", "run", "main.azr"], path, project), (0, "6\n"))


def test_https(path, folder):
    write(os.path.join(folder, "https.azr"), """import "std/http" as http
function main()
  print(http.get("https://github.com/").status)
  for _, name in ipairs({ "expired", "wrong.host", "self-signed", "untrusted-root" }) do
    local ok = pcall(http.get, "https://" .. name .. ".badssl.com/")
    print(ok)
  end
end
""")
    check("https", run(["azur", "run", "https.azr"], path, folder),
          (0, "200\n" + "false\n" * 4))


def test_bot(path, folder):
    shutil.copytree("packages", os.path.join(folder, "packages"))
    bot = os.path.join(folder, "examples", "discord_bot")
    shutil.copytree("examples/discord_bot", bot, ignore=shutil.ignore_patterns("pkg"))
    port, seen = os.path.join(folder, "port"), os.path.join(folder, "seen")
    with open(seen, "wb") as output:
        server = subprocess.Popen([sys.executable, "-B", "tests/discord/server.py", port],
                                  stdout=output)
    try:
        for _ in range(100):
            if os.path.exists(port) and os.path.getsize(port) > 0:
                break
            time.sleep(0.1)
        with open(port) as file:
            address = "http://127.0.0.1:" + file.read()
        check("bot install", run(["azur", "install"], path, bot)[0], 0)
        check("bot build", run(["azur", "build", "main.azr"], path, bot), (0, ""))
        code, text = run([os.path.join(bot, "main.exe")], SYSTEM_PATH, bot,
                         DISCORD_API=address, DISCORD_TOKEN="test-token")
    finally:
        server.kill()
        server.wait()
    with open("tests/discord/printed.expected", encoding="utf-8") as file:
        check("bot", (code, text), (1, file.read()))
    with open(seen, encoding="utf-8") as actual, \
            open("tests/discord/seen.expected", encoding="utf-8") as expected:
        check("what Discord saw", actual.read(), expected.read())


def use(path, folder):
    """path is the PATH of the computer: Windows, git, and azur."""
    for compiler in ("gcc", "cc", "clang", "cl", "ld"):
        check(f"{compiler} is not there", shutil.which(compiler, path=path), None)
    os.makedirs(folder)
    test_programs(path, folder)
    test_packages(path, folder)
    test_https(path, folder)
    test_bot(path, folder)
    azur = shutil.which("azur", path=path)
    subprocess.run([sys.executable, "tests/windows/ctrl_c.py", azur,
                    os.path.join(folder, "stop")], check=True, env={**os.environ, "PATH": path})


def test_installer(setup, before, expected, git, folder):
    """before: the PATH of the user, that the uninstallation must give back."""
    set_user_path(before)
    subprocess.run([setup, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER"],
                   check=True, timeout=300)
    installed = (user_path() or ("", None))[0]
    check("PATH after the installation", installed, expected)
    # The same version once more: the PATH must not grow.
    subprocess.run([setup, "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"], check=True,
                   timeout=300)
    check("PATH after a second one", (user_path() or ("", None))[0], installed)
    if folder is not None:
        use(f"{SYSTEM_PATH};{git};{FOLDER}", folder)
    subprocess.run([os.path.join(FOLDER, "unins000.exe"), "/VERYSILENT", "/SUPPRESSMSGBOXES",
                    "/NORESTART"], check=True, timeout=300)
    for _ in range(100): # The uninstaller finishes in another process.
        if not os.path.exists(FOLDER):
            break
        time.sleep(0.2)
    check("folder after the uninstallation", os.path.exists(FOLDER), False)
    check("PATH after the uninstallation", user_path(), before)


def test_archive(archive, git, folder):
    os.makedirs(folder)
    with zipfile.ZipFile(archive) as file:
        file.extractall(folder)
    azur = os.path.join(folder, "azur")
    use(f"{SYSTEM_PATH};{git};{azur}", os.path.join(folder, "work"))


def main():
    setup, archive = map(os.path.abspath, sys.argv[1:3])
    git = os.path.dirname(shutil.which("git"))
    first = user_path()
    try:
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
            path = "C:\\one;%USERPROFILE%\\two;"
            test_installer(setup, (path, winreg.REG_EXPAND_SZ), path + ";" + FOLDER, git,
                           os.path.join(folder, "un été à deux"))
            test_installer(setup, ("C:\\one", winreg.REG_SZ), "C:\\one;" + FOLDER, git, None)
            test_installer(setup, None, FOLDER, git, None)
            test_installer(setup, ("", winreg.REG_SZ), FOLDER, git, None)
            # The user had already written it: it is theirs.
            path = FOLDER.upper() + ";C:\\one"
            test_installer(setup, (path, winreg.REG_SZ), path, git, None)
            test_archive(archive, git, os.path.join(folder, "zip"))
    finally:
        set_user_path(first)
    if failures:
        sys.exit(f"installed azur: {failures} failure(s)")
    print("installed azur: OK")


main()

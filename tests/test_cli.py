#!/usr/bin/env python3
"""Checks what mylo does with a script other than just running it.

Usage: python tests/test_cli.py path/to/mylo[.exe]
"""

import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MYLO = None
COLORS = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

# Uses each feature that has an opcode or a jump of its own.
PROGRAM = """n: i32[] = [1, 2]
n[0] += 5
n[1]++
if (false && n[9] > 0) { print("no") }
if (true || n[9] > 0) { print(n) }
for (c in "hi") { print(c) }
b: i32[] = copy(n)
remove(b, 0)
print(b)
print(n)
"""
PRINTS = "[6, 3]\nh\ni\n[3]\n[6, 3]\n"


def run(folder, *command, typed=""):
    done = subprocess.run(command, cwd=folder, input=typed.encode(), capture_output=True, timeout=240)
    return done.returncode, COLORS.sub("", (done.stdout + done.stderr).decode(errors="replace")).replace("\r\n", "\n")


def expect(want, got):
    assert want in got, f"expected:\n{want}\ngot:\n{got}"


def case_run(folder):
    assert run(folder, MYLO, "main.mylo") == (0, PRINTS)


def case_bundle(folder):
    code, out = run(folder, MYLO, "--bundle", "main.mylo")
    assert code == 0, out
    program = folder / "mylo_exe"
    if os.name == "nt":
        program = program.rename(folder / "mylo_exe.exe")
    assert run(folder, str(program)) == (0, PRINTS)


def case_dump(folder):
    out = run(folder, MYLO, "--dump", "main.mylo")[1]
    expect("DUP2", out)
    assert "UNKNOWN" not in out, out


def case_repl(folder):
    out = run(folder, MYLO, "--repl", typed="n: i32 = 1\nn++\nn += 3\nprint(n)\n++n\nn - 1 ++\nlen()\nprint(n * 10)\n")[1]
    expect("5\n", out)
    expect("50\n", out)
    assert out.count("Error: '++' goes after") == 2, out
    expect("'len' takes 1 argument, not 0", out)


def printed_command(text):
    """The compile command in some text, which may go on to a second line, without the notes beside it."""
    command = re.search(r"^ *(?:> )?(g?cc out\.c (?:.*\\\n)?.*)", text, re.M)[1]
    return re.sub(r" <--.*", "", command)


def case_build(folder):
    """Each place that says how to compile out.c has to say something that works."""
    if os.name == "nt":
        return
    (folder / "src").symlink_to(ROOT / "src")
    code, out = run(folder, MYLO, "--build", "main.mylo")
    assert code == 0, out
    commands = {printed_command(t) for t in (out, run(folder, MYLO, "--help")[1])}
    for name in ("README.md", "docs/mylo_reference.md"):
        text = (ROOT / name).read_text(encoding="utf-8")
        commands |= {printed_command(text[m.start():]) for m in re.finditer(r"^ *(?:> )?g?cc out\.c", text, re.M)}
    for command in commands:
        code, out = run(folder, "sh", "-c", command.replace("-o ", "-w -o "))
        assert code == 0, f"{command}\n{out}"
        assert run(folder, "./" + re.search(r"-o (\S+)", command)[1]) == (0, PRINTS), command


def connects(address):
    try:
        socket.create_connection((address, 8080), timeout=2).close()
        return True
    except OSError:
        return False


def case_web_is_local(folder):
    """Every 127.x.x.x address reaches this machine, so a server on all interfaces would answer on
    127.0.0.2 too. (macOS only has 127.0.0.1, so there this only checks that it starts.)"""
    if connects("127.0.0.1"):
        print("       skipped: something else is using port 8080")
        return
    (folder / "web.mylo").write_text("web_init()\n")
    server = subprocess.Popen([MYLO, "web.mylo"], cwd=folder, stdout=subprocess.DEVNULL)
    try:
        for _ in range(50):
            if connects("127.0.0.1"):
                break
            time.sleep(0.1)
        else:
            raise AssertionError("it isn't on 127.0.0.1")
        assert not connects("127.0.0.2"), "it listens on more than 127.0.0.1"
        assert server.poll() is None, "it stopped"
    finally:
        server.kill()
        server.wait()


def main():
    global MYLO
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    MYLO = os.path.abspath(sys.argv[1])
    cases = [v for k, v in sorted(globals().items()) if k.startswith("case_")]
    failed = 0
    for case in cases:
        folder = Path(tempfile.mkdtemp())
        try:
            (folder / "main.mylo").write_text(PROGRAM)
            case(folder)
            print(f"[PASS] {case.__name__}")
        except Exception as e:
            failed += 1
            print(f"[FAIL] {case.__name__}: {e}")
        finally:
            shutil.rmtree(folder, ignore_errors=True)
    print(f"{len(cases) - failed} of {len(cases)} CLI cases passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

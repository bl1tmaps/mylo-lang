#!/usr/bin/env python3
"""Runs every example on the website and compares what it prints with what the page says.

    python tests/test_site.py path/to/mylo             test everything
    python tests/test_site.py path/to/mylo plot.html   test some pages
    python tests/test_site.py path/to/mylo --update    rewrite the outputs, pictures and menus

A <kbd> in the output is what the reader types, so that's what the program is given.

The pages in site/ are the source: there's no second copy of an example to go out of date.
An example is a <pre class="mylo">. If a <pre class="out"> follows, its text must match exactly.
Each page's examples run in one folder, in order, so later ones can use earlier files.

Attributes of <pre class="mylo">:
    data-name="pong.mylo"   save it under this name
    data-add                the program so far, plus this block (for tutorials built up in steps)
    data-fails              it must stop with an error, and the output is part of that error
    data-img="img/a.png"    it draws this picture (--update saves it)
    data-run="build"        only compile it, as it needs a window or a library
    data-run="web"          connect to it like a browser would
Attributes of <pre class="sh">, which hold commands:
    data-test               run it with bash (skipped on Windows); examples/, modules/ and src/ are there
    data-test="mac"         run it on macOS as well as Linux
    data-notest="reason"    don't
"""

import html
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site"
MODULES = ["plot", "pixel_window", "raylib", "gtk"]
PRE = re.compile(r'<pre class="(\w+)"([^>]*)><code>(.*?)</code></pre>', re.S)
NAV = re.compile(r'<nav id="menu">.*?</nav>', re.S)
COLORS = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

failures = []
counts = {"examples": 0, "commands": 0, "links": 0, "skipped": 0}


def fail(where, message):
    failures.append(where)
    print(f"FAILED {where}\n    " + message.replace("\n", "\n    "))


def clean(text):
    lines = COLORS.sub("", text).replace("\r\n", "\n").split("\n")
    return "\n".join(line.rstrip() for line in lines).strip("\n")


def attributes(text):
    return {k: html.unescape(v or "") for k, v in re.findall(r'data-([\w-]+)(?:="([^"]*)")?', text)}


class Page:
    def __init__(self, path, mylo, update):
        self.path, self.mylo, self.update = path, mylo, update
        self.text = path.read_text(encoding="utf-8")
        self.program = ""
        self.edits = []

    def run(self):
        with tempfile.TemporaryDirectory() as folder:
            self.folder = Path(folder)
            # What the reader has beside them, in the download or the source.
            for name in ("examples", "modules", "src", "tests"):
                if os.name == "nt":   # Links need special rights there.
                    shutil.copytree(ROOT / name, self.folder / name, ignore=shutil.ignore_patterns("build*", "_deps"))
                else:
                    (self.folder / name).symlink_to(ROOT / name)
            blocks = list(PRE.finditer(self.text))
            for i, block in enumerate(blocks):
                kind, data = block[1], attributes(block[2])
                where = f"{self.path.name}:{self.text.count(chr(10), 0, block.start()) + 1}"
                # The output has to come straight after, with nothing but space between.
                out = blocks[i + 1] if i + 1 < len(blocks) else None
                if out and (out[1] != "out" or self.text[block.end():out.start()].strip()):
                    out = None
                if kind == "mylo":
                    self.example(where, html.unescape(block[3]), data, out)
                elif kind == "sh":
                    self.command(where, html.unescape(block[3]), data, out)
                elif kind == "out" and (i == 0 or blocks[i - 1][1] not in ("mylo", "sh")):
                    fail(where, "this output doesn't follow an example")
                elif kind not in ("out", "text"):
                    fail(where, f"unknown kind of block '{kind}'")
        if self.edits:
            for start, end, new in reversed(self.edits):
                self.text = self.text[:start] + new + self.text[end:]
            self.path.write_text(self.text, encoding="utf-8", newline="\n")

    def compare(self, where, got, out, part=False):
        got = clean(got)
        if out is None:
            return
        typing = "<kbd>" in out[3]
        want = clean(html.unescape(re.sub(r"<kbd>.*?</kbd>", "", out[3], flags=re.S)))
        if want == got or (part and want and want in got):
            return
        if self.update and not part and not typing:
            self.edits.append((out.start(3), out.end(3), html.escape(got, quote=False)))
            print(f"updated {where}")
        else:
            fail(where, f"the page says:\n{want}\nbut it printed:\n{got}")

    def example(self, where, code, data, out):
        counts["examples"] += 1
        self.program = self.program + "\n" + code if "add" in data else code
        name = data.get("name", "example.mylo")
        (self.folder / name).write_text(self.program + "\n", encoding="utf-8", newline="\n")

        paths = ";".join(str(ROOT / "modules" / m) for m in MODULES)
        command = [self.mylo, "-X", f"module_path={paths}", name]
        env = dict(os.environ, MYLO_PW_FRAMES="100")
        plots = self.folder / "plots"
        shutil.rmtree(plots, ignore_errors=True)
        plots.mkdir()
        env["MYLO_PLOT_HEADLESS"] = str(plots)
        env["MYLO_PW_SAVE"] = str(plots / "window.ppm")

        if data.get("run") == "build":
            command.insert(1, "--build")
        elif data.get("run") == "web":
            return self.web_example(where, command, env, out)
        try:
            typed = "".join(re.findall(r"<kbd>(.*?)</kbd>", out[3], re.S)) if out else ""
            done = subprocess.run(command, cwd=self.folder, env=env, capture_output=True, timeout=60,
                                  input=html.unescape(typed).encode())
        except subprocess.TimeoutExpired:
            return fail(where, "it was still running after a minute")
        stdout, stderr = (s.decode("utf-8", "replace") for s in (done.stdout, done.stderr))

        if "fails" in data:
            if done.returncode == 0:
                return fail(where, "it was meant to stop with an error")
            if out is None:
                return fail(where, "say what the error is")
            return self.compare(where, stdout + stderr, out, part=True)
        if done.returncode != 0 or "[Plot]" in stdout + stderr:
            return fail(where, f"it stopped with code {done.returncode}\n{clean(stdout + stderr)}")
        if data.get("run") != "build":
            if out is None and clean(stdout):
                return fail(where, f"it prints something that the page doesn't show:\n{clean(stdout)}")
            self.compare(where, stdout, out)
        if "img" in data:
            self.picture(where, data["img"], plots)

    def picture(self, where, name, plots):
        made = sorted(plots.iterdir())
        if not made:
            return fail(where, f"it didn't draw anything for {name}")
        if made[0].suffix == ".ppm":
            pixels = made[0].read_bytes().split(b"\n255\n", 1)[1]
            if pixels == pixels[:3] * (len(pixels) // 3):
                return fail(where, f"{name} is all one colour")
        if self.update:
            (SITE / name).parent.mkdir(exist_ok=True)
            # Only needed here, to shrink them: pngs are palette-reduced, and ppms converted.
            subprocess.run(["convert", str(made[0]), "-strip", "-colors", "255", f"png8:{SITE / name}"], check=True)
        elif not (SITE / name).exists():
            fail(where, f"{name} is missing (run with --update)")

    def web_example(self, where, command, env, out):
        """Opens the page that the program serves, then listens to its stream until it ends."""
        program = subprocess.Popen(command, cwd=self.folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        try:
            for attempt in range(50):
                try:
                    with urllib.request.urlopen("http://localhost:8080/", timeout=5) as page:
                        if b"<canvas" not in page.read():
                            return fail(where, "port 8080 is being used by something else")
                    break
                except OSError:
                    time.sleep(0.1)
            with urllib.request.urlopen("http://localhost:8080/stream", timeout=10) as stream:
                sent = stream.read()
            printed = program.communicate(timeout=10)[0].decode("utf-8", "replace")
        except (OSError, subprocess.TimeoutExpired) as error:
            return fail(where, f"couldn't talk to it: {error}")
        finally:
            program.kill()
        if program.returncode != 0 or b"data:" not in sent:
            return fail(where, f"it drew nothing, and printed:\n{clean(printed)}")
        self.compare(where, printed, out)

    def command(self, where, code, data, out):
        if data.get("notest"):
            counts["skipped"] += 1
            return
        if "test" not in data:
            return fail(where, "mark this with data-test, or data-notest and a reason")
        if os.name == "nt" or (sys.platform == "darwin" and data["test"] != "mac"):
            counts["skipped"] += 1
            return
        counts["commands"] += 1
        # mylo and ./mylo both work, as they would from the folder in the zip.
        tools = self.folder / "tools"
        if not tools.exists():
            tools.mkdir()
            (tools / "mylo").symlink_to(self.mylo)
        if not (self.folder / "mylo").exists():
            shutil.copy(self.mylo, self.folder / "mylo")   # A copy, as download.html builds over it.
        env = dict(os.environ, PATH=f"{tools}:{os.environ['PATH']}", MYLO_PLOT_HEADLESS="1", MYLO_PW_FRAMES="10")
        try:
            done = subprocess.run(["bash", "-e", "-o", "pipefail", "-c", code], cwd=self.folder, env=env, timeout=300,
                                  stdin=subprocess.DEVNULL, capture_output=True, text=True)
        except subprocess.TimeoutExpired:
            return fail(where, "it was still running after five minutes")
        if done.returncode != 0:
            return fail(where, f"it stopped with code {done.returncode}\n{clean(done.stdout + done.stderr)}")
        self.compare(where, done.stdout, out)


def check_links(pages):
    """Every link, anchor and picture has to lead somewhere, and every page has the same menu."""
    ids = {p.name: set(re.findall(r'\bid="([^"]+)"', p.read_text(encoding="utf-8"))) for p in pages}
    menu = NAV.search((SITE / "index.html").read_text(encoding="utf-8"))[0]
    for page in pages:
        text = page.read_text(encoding="utf-8")
        if NAV.search(text) is None or NAV.search(text)[0] != menu:
            fail(page.name, "its menu isn't the same as index.html's (run with --update)")
        found = re.findall(r'\bid="([^"]+)"', text)
        for twice in sorted({i for i in found if found.count(i) > 1}):
            fail(page.name, f'id="{twice}" is used more than once')
        for link in re.findall(r'(?:href|src)="([^"]+)"', text):
            counts["links"] += 1
            target, _, anchor = link.partition("#")
            if link.startswith("https://github.com/bl1tmaps/mylo-lang/blob/main/"):
                if not (ROOT / target.split("/blob/main/")[1]).exists():
                    fail(page.name, f"{link} isn't in the repository")
            elif link.startswith("https://github.com/bl1tmaps/mylo-lang/tree/main/"):
                if not (ROOT / target.split("/tree/main/")[1]).is_dir():
                    fail(page.name, f"{link} isn't in the repository")
            elif link.startswith("https://github.com/bl1tmaps/mylo-lang/releases/"):
                if not link.endswith("/releases/latest"):
                    fail(page.name, f"{link} will go out of date: link to releases/latest")
            elif link.startswith(("https://", "http://", "mailto:")):
                pass
            elif target and not (SITE / target).exists():
                fail(page.name, f"{link} doesn't exist")
            elif anchor and anchor not in ids.get(target or page.name, set()):
                fail(page.name, f"{link} has no such heading")
        for image in re.findall(r"<img\b[^>]*>", text):
            if 'alt="' not in image:
                fail(page.name, f"no alt text: {image}")


def check_complete():
    """Everything that can be called has to be documented, by an element with its name as the id."""
    def documented(page):
        return set(re.findall(r'\bid="([^"]+)"', (SITE / page).read_text(encoding="utf-8")))

    library = (ROOT / "src/mylolib.c").read_text(encoding="utf-8")
    table = library[library.index("std_library[] = {"):]
    for name in re.findall(r'\{\s*"(\w+)",\s*std_|\{\s*"(web_\w+)"', table):
        if (name[0] or name[1]) not in documented("stdlib.html"):
            fail("stdlib.html", f"{name[0] or name[1]}() isn't documented")
    for module, page, pattern in (
            ("pixel_window/pixel_window.mylo", "pixel-window.html", r"^    fn (\w+)"),
            ("raylib/raylib_binding.mylo", "raylib.html", r"^    c?fn (\w+)"),
            ("gtk/gtk_bridge.mylo", "gtk.html", r"^fn (\w+)"),
            ("plot/plot.mylo", "plot.html", r"^        fn (\w+)")):
        source = (ROOT / "modules" / module).read_text(encoding="utf-8")
        text = (SITE / page).read_text(encoding="utf-8")
        for name in re.findall(pattern, source, re.M):
            # The y and z axis methods are the x ones with another letter, as the page says.
            other = re.fullmatch(r"[yz](label|lim|step|ticks|ticklabels|tick_count|format|minor|log|reverse|auto)", name)
            if not re.search(rf"\b{'x' + other[1] if other else name}\(", text):
                fail(page, f"{name}() isn't documented")


def main():
    # Windows consoles can't print every character by default.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    update = "--update" in sys.argv
    names = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not names:
        sys.exit(__doc__)
    mylo = str(Path(names[0]).resolve())
    every = sorted(SITE.glob("*.html"))
    chosen = [p for p in every if p.name in names[1:]] or every
    if update:
        menu = NAV.search((SITE / "index.html").read_text(encoding="utf-8"))[0]
        for path in every:
            text = path.read_text(encoding="utf-8")
            path.write_text(NAV.sub(lambda _: menu, text), encoding="utf-8", newline="\n")
    for path in chosen:
        Page(path, mylo, update).run()
    check_links(every)
    check_complete()
    print(", ".join(f"{n} {what}" for what, n in counts.items()) + f", {len(failures)} failed")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()

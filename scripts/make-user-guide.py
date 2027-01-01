#!/usr/bin/env python3
"""The user guide (docs/user/user-guide.md): checks what it names, and makes its PDF.

The guide tells Media Composer editors what differs in Cutthulhu and where things go. It names settings, menu commands
and environment variables, so it goes out of date when those change. `--check` reads it and fails when:

* a "Settings > <setting> > [<tab> >] <option>" path names a setting, tab or option that src/ui/resources/settings.json
  does not have (an option's label may be followed by "> <choice>" or "...");
* the last part of a menu path in bold ("**Help > Check for Updates...**") is not a command's text in
  src/ui/resources/commands.json;
* an environment variable in backquotes (`LUMENIS_...`, `CUTTHULHU_...`) is not read anywhere in src/ or app/;
* a trademark the guide names (tests/data/trademarks.json's marks, and the other companies' names in OTHER_MARKS) is
  not in its closing "Trademarks" section, which says whose each one is.

ctest user_guide_facts runs the check (it needs only Python).

Without --check it makes the PDF: the Markdown through Python-Markdown (pip install markdown; BSD licence) into one
HTML page with a title page, a table of contents and print styles, then printed to PDF by headless Chrome or Chromium
(--chrome, the CHROME environment variable, or found on PATH). The release workflow attaches the PDF to each release;
CI makes it on every push and keeps it as an artifact.

    scripts/make-user-guide.py --check
    scripts/make-user-guide.py --version 2026.15 --out Cutthulhu-2026.15-User-Guide.pdf
"""
import argparse
import datetime
import html
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
GUIDE = ROOT / "docs" / "user" / "user-guide.md"
PRODUCT = "Cutthulhu"


# ---------------------------------------------------------------------------------------------------------------------
# The check

def settings_paths():
    """{setting kind: {tab name or "": {option labels}}} from settings.json, compared without case."""
    data = json.loads((ROOT / "src/ui/resources/settings.json").read_text(encoding="utf-8"))
    out = {}
    for kind in data["settings"]:
        tabs = out.setdefault(kind["kind"].lower(), {})
        for tab in kind.get("tabs", []):
            labels = tabs.setdefault(tab.get("name", "").lower(), set())
            for option in tab.get("options", []):
                if option.get("label"):
                    labels.add(option["label"].lower())
    return out


def command_texts():
    data = json.loads((ROOT / "src/ui/resources/commands.json").read_text(encoding="utf-8"))
    return {c["text"].replace("%PRODUCT%", PRODUCT).lower() for c in data["commands"] if c.get("text")}


def source_text():
    parts = []
    for folder in ("src", "app"):
        for path in (ROOT / folder).rglob("*"):
            if path.suffix in {".cpp", ".h", ".in"} and path.is_file():
                parts.append(path.read_text(encoding="utf-8", errors="replace"))
    return "\n".join(parts)


def check_settings(text, problems):
    known = settings_paths()
    # Every settings path is in bold, and may run onto the next line: "**Settings > Transcript > Transcription Model**",
    # "**Settings > Interface > General > Check for Updates at Startup**". A part after the option is one of its
    # choices, and is not checked.
    for match in re.finditer(r"\*\*Settings > (.+?)\*\*", text, re.S):
        path = " ".join(match.group(1).split())
        parts = [p.strip() for p in path.split(" > ")]
        kind = parts[0].lower()
        if kind not in known:
            problems.append(f"Settings > {path}: no setting {parts[0]!r}")
            continue
        tabs = known[kind]
        rest = parts[1:]
        if not rest:
            continue
        if rest[0].lower() in tabs and rest[0].lower() != "":
            tab, rest = rest[0].lower(), rest[1:]
            labels = tabs[tab]
        else:
            labels = set().union(*tabs.values())
        # An option may be named without the note in brackets its label carries ("Language" for "Language (when
        # Cutthulhu starts again)").
        if rest and not any(l == rest[0].lower() or l.startswith(rest[0].lower() + " (") for l in labels):
            problems.append(f"Settings > {path}: no option {rest[0]!r} in {parts[0]}")


MENUS = ("File", "Edit", "Bin", "Clip", "Tools", "Windows", "Help", "Output")


def check_commands(text, problems):
    texts = command_texts()
    for match in re.finditer(r"\*\*((?:%s) > [^*]+)\*\*" % "|".join(MENUS), text):
        last = match.group(1).split(" > ")[-1].strip()
        if last.lower() not in texts:
            problems.append(f"{match.group(1)}: no command {last!r} in commands.json")


def check_variables(text, problems):
    source = source_text()
    for name in sorted(set(re.findall(r"`((?:LUMENIS|CUTTHULHU)_[A-Z0-9_]+)", text))):
        if name.startswith("CUTTHULHU_"):
            # The branding's prefix: src/core/branding.h.in builds "<PRODUCT>_MODULE_PATH" and the like.
            if "@PRODUCT_ENV_PREFIX@" + name[len("CUTTHULHU"):] not in source:
                problems.append(f"{name}: not read anywhere in src/ or app/")
        elif name not in source:
            problems.append(f"{name}: not read anywhere in src/ or app/")


TRADEMARKS_HEADING = "## Trademarks"

# Names of other companies' products and technologies the guide may mention that tests/data/trademarks.json does not
# hold (it lists marks that could collide with our own names); each needs its owner's notice too.
OTHER_MARKS = ["macOS", "Finder", "Metal", "VideoToolbox", "Microsoft", "Windows", "File Explorer", "Direct3D", "Linux",
               "GitHub", "AJA", "Blackmagic Design", "XAVC", "Vulkan", "OpenGL", "NVIDIA", "AMD", "Intel", "Mackie"]


def check_trademarks(text, problems):
    """Every trademark the guide names is in its Trademarks section, which gives each its owner."""
    if TRADEMARKS_HEADING not in text:
        problems.append(f"no {TRADEMARKS_HEADING!r} section naming the trademarks the guide uses")
        return
    body, notice = text.split(TRADEMARKS_HEADING, 1)
    marks = json.loads((ROOT / "tests" / "data" / "trademarks.json").read_text(encoding="utf-8"))["marks"]
    names = [m["name"] for m in marks if m.get("status") != "descriptive"] + OTHER_MARKS
    for name in sorted(set(names)):
        pattern = r"(?<![\w])" + re.escape(name) + r"(?![\w])"
        if re.search(pattern, body) and not re.search(pattern, notice):
            problems.append(f"{name} is a trademark the guide names but its Trademarks section does not")


def check(text):
    problems = []
    check_settings(text, problems)
    check_commands(text, problems)
    check_variables(text, problems)
    check_trademarks(text, problems)
    for p in problems:
        print(f"user guide: {p}", file=sys.stderr)
    if problems:
        print(f"user guide: {len(problems)} problem(s) in {GUIDE.relative_to(ROOT)}", file=sys.stderr)
        return 1
    print("user guide: facts checked")
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# The PDF

STYLE = """
@page { size: A4; margin: 20mm 18mm 22mm 18mm;
        @bottom-center { content: counter(page); font: 9pt "DejaVu Sans", Arial, sans-serif; color: #666; } }
@page :first { @bottom-center { content: none; } }
html { font: 10.5pt/1.45 "DejaVu Sans", "Segoe UI", Arial, sans-serif; color: #1a1a1a; }
body { margin: 0; }
.cover { height: 240mm; display: flex; flex-direction: column; justify-content: center; page-break-after: always; }
.cover h1 { font-size: 30pt; margin: 0 0 6mm; border: none; }
.cover .sub { font-size: 15pt; color: #444; margin: 0 0 18mm; }
.cover .meta { font-size: 10.5pt; color: #555; }
.toc { page-break-after: always; }
.toc h2 { margin-top: 0; }
.toc ul { list-style: none; padding-left: 0; }
.toc ul ul { padding-left: 6mm; }
.toc a { color: inherit; text-decoration: none; }
h1 { font-size: 20pt; }
h2 { font-size: 15pt; margin-top: 9mm; padding-bottom: 1.5mm; border-bottom: 1px solid #bbb; page-break-after: avoid; }
h3 { font-size: 12pt; margin-top: 6mm; page-break-after: avoid; }
p, li { orphans: 3; widows: 3; }
code { font: 9pt "DejaVu Sans Mono", Consolas, monospace; background: #f1f1f1; padding: 0 1mm; border-radius: 2px;
       overflow-wrap: anywhere; }
table { border-collapse: collapse; width: 100%; margin: 3mm 0 4mm; page-break-inside: avoid; font-size: 9.5pt; }
th, td { border: 1px solid #ccc; padding: 1.5mm 2mm; text-align: left; vertical-align: top; }
th { background: #eee; }
a { color: #1a4f8a; }
"""


def find_chrome(given):
    candidates = [given, os.environ.get("CHROME")]
    candidates += [shutil.which(n) for n in ("google-chrome", "google-chrome-stable", "chromium", "chromium-browser",
                                             "chrome")]
    candidates += ["/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
                   r"C:\Program Files\Google\Chrome\Application\chrome.exe"]
    # Playwright's own Chromium, where it is installed (the cloud sessions' /opt/pw-browsers).
    for root in ("/opt/pw-browsers", os.path.expanduser("~/.cache/ms-playwright")):
        candidates += sorted(str(p) for p in pathlib.Path(root).glob("chromium-*/chrome-linux*/chrome"))
    for c in candidates:
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def build_html(text, version):
    try:
        import markdown
    except ImportError:
        sys.exit("make-user-guide: Python-Markdown is needed: pip install markdown")
    # The guide's own title is the cover's; the rest is the body.
    lines = text.splitlines()
    title = lines[0].lstrip("# ").strip() if lines and lines[0].startswith("# ") else PRODUCT
    body_md = "\n".join(lines[1:] if lines and lines[0].startswith("# ") else lines)
    md = markdown.Markdown(extensions=["tables", "toc", "sane_lists", "attr_list"],
                           extension_configs={"toc": {"toc_depth": "2-3"}})
    body = md.convert(body_md)
    toc = md.toc
    today = datetime.date.today().isoformat()
    # "Cutthulhu for Media Composer editors" makes the cover "Cutthulhu" over "For Media Composer editors".
    rest = title[len(PRODUCT):].strip() if title.startswith(PRODUCT) else title
    subtitle = (rest[:1].upper() + rest[1:]) if rest else "User guide"
    version_line = f"Version {html.escape(version)} · " if version else ""
    return f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>{html.escape(title)}</title><style>{STYLE}</style></head>
<body>
<section class="cover">
  <h1>{html.escape(PRODUCT)}</h1>
  <p class="sub">{html.escape(subtitle)}</p>
  <p class="meta">{version_line}{today}</p>
</section>
<nav class="toc"><h2>Contents</h2>{toc}</nav>
<main>{body}</main>
</body></html>
"""


def build_pdf(text, version, out, chrome):
    browser = find_chrome(chrome)
    if not browser:
        sys.exit("make-user-guide: Chrome or Chromium is needed (--chrome or the CHROME environment variable)")
    page = build_html(text, version)
    out = pathlib.Path(out).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        source = pathlib.Path(tmp) / "user-guide.html"
        source.write_text(page, encoding="utf-8")
        args = [browser, "--headless", "--no-sandbox", "--disable-gpu", "--no-pdf-header-footer",
                f"--user-data-dir={tmp}/profile", f"--print-to-pdf={out}", source.as_uri()]
        result = subprocess.run(args, capture_output=True, text=True, timeout=180)
    if result.returncode != 0 or not out.is_file() or out.stat().st_size < 10000:
        sys.stderr.write(result.stdout + result.stderr)
        sys.exit(f"make-user-guide: {browser} made no PDF")
    print(f"user guide: {out} ({out.stat().st_size // 1024} KB)")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="only check the settings, commands and variables named")
    parser.add_argument("--version", default="", help="the version on the cover (YEAR.N)")
    parser.add_argument("--out", default="Cutthulhu-User-Guide.pdf", help="the PDF to write")
    parser.add_argument("--html", help="also write the HTML page here (to look at the layout)")
    parser.add_argument("--chrome", help="the Chrome or Chromium program")
    args = parser.parse_args()
    text = GUIDE.read_text(encoding="utf-8")
    if args.check:
        return check(text)
    if check(text):
        return 1
    if args.html:
        pathlib.Path(args.html).write_text(build_html(text, args.version), encoding="utf-8")
    build_pdf(text, args.version, args.out, args.chrome)
    return 0


if __name__ == "__main__":
    sys.exit(main())

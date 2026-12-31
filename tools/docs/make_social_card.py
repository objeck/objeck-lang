#!/usr/bin/env python3
"""Draw the two link-preview images from the mascot art.

    python tools/docs/make_social_card.py

    docs/web/style/social-card.png    1200x630, the Open Graph and Twitter card of objeck.org
    docs/images/social-preview.png    1280x640, GitHub's social preview (set by hand in the repository settings)

Renders two small HTML pages with a headless Chrome or Edge; set OBJECK_BROWSER to use another one. The
images are build products kept in the tree so the site needs no tooling to serve them; run this again when
the headline or the mascot changes.
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
CARD = ROOT / "docs" / "web" / "style" / "social-card.png"
PREVIEW = ROOT / "docs" / "images" / "social-preview.png"
LOGO = ROOT / "core" / "lib" / "code_doc" / "templates" / "resources" / "objeck-logo-alt.png"
MASCOT = ROOT / "docs" / "web" / "images" / "objeck-mascot.svg"

STYLE = """<!doctype html><meta charset="utf-8"><style>
body{margin:0;width:@W@px;height:@H@px;overflow:hidden;background:#12132f;color:#fff;position:relative;
     font-family:'Segoe UI','DejaVu Sans',Arial,sans-serif}
.glow{position:absolute;inset:0;background:
     radial-gradient(760px 560px at 78% 45%,rgba(255,110,120,.26),transparent 70%),
     radial-gradient(520px 420px at 6% 100%,rgba(90,120,255,.22),transparent 70%)}
.logo{height:62px;display:block}
h1{margin:0;line-height:1.08;font-weight:700;letter-spacing:-1px}
h1 em{font-style:normal;color:#ffb14d}
p{color:#cfd2ea;line-height:1.45}
.gila{position:absolute;display:block;filter:drop-shadow(0 0 46px rgba(255,120,130,.35))}
</style><div class="glow"></div>"""

# GitHub: the lizard large, four things it does, where to try it
PREVIEW_BODY = """<style>
.gila{left:712px;top:44px;width:560px}
.col{position:absolute;left:72px;top:64px;width:680px}
h1{margin-top:44px;font-size:68px}
p{margin:26px 0 0;font-size:29px}
.chips{margin-top:34px;display:flex;gap:12px}
.chips span{font-size:23px;padding:9px 18px;border-radius:999px;border:1.5px solid rgba(255,255,255,.28);
            background:rgba(255,255,255,.06)}
.foot{position:absolute;left:72px;bottom:44px;font-size:25px;color:#aab0d6}
.foot b{color:#ffd479;font-weight:600}
.aka{position:absolute;right:64px;bottom:46px;font-size:21px;letter-spacing:5px;color:#ffd479}
</style>
<img class="gila" src="@GILA@">
<div class="col">
 <img class="logo" src="@LOGO@">
 <h1>An <em>agentic</em> language<br>and runtime.</h1>
 <p>Your functions become tools. Serve them over MCP,<br>run agents with budgets, use local or hosted models.</p>
 <div class="chips"><span>Agents</span><span>MCP</span><span>Local models</span><span>Speech &amp; vision</span></div>
</div>
<div class="foot">Try it in your browser: <b>playground.objeck.org</b></div>
<div class="aka">AKA GILA</div>"""

# the site: the code an AI programmer writes. The alt text of every page describes this card.
CARD_BODY = """<style>
.col{position:absolute;left:64px;top:52px;width:520px}
h1{margin-top:58px;font-size:62px}
p{margin:24px 0 0;font-size:29px}
.foot{position:absolute;left:64px;bottom:48px;font-size:27px;color:#ffd479}
.code{position:absolute;left:600px;top:118px;width:536px;height:394px;border-radius:16px;background:#0b0c22;
      border:1.5px solid rgba(255,255,255,.18);box-shadow:0 18px 50px rgba(0,0,0,.45)}
pre{margin:0;padding:30px 30px;font:25px/1.42 Consolas,'DejaVu Sans Mono',monospace;color:#e7e9ff}
.c{color:#8d93bd}.t{color:#ffb14d}.k{color:#7cc4ff}.f{color:#ff8fb0}.y{color:#7ee0cf}.s{color:#a8e08a}
.gila{left:952px;top:-4px;width:230px}
</style>
<div class="col">
 <img class="logo" src="@LOGO@">
 <h1>An <em>agentic</em><br>language and<br>runtime.</h1>
 <p>Object-oriented. Functional. Fast.</p>
</div>
<div class="code"><pre><span class="c">#~
Greet a person.</span>
<span class="t">@tool</span>
<span class="c">~#</span>
<span class="k">function</span> : <span class="f">Greet</span>(name : <span class="y">String</span>)
    ~ <span class="y">String</span> {
  <span class="k">return</span> <span class="s">"Hello, {$name}"</span>;
}

<span class="c">$</span> obr --mcp tool.obe</pre></div>
<img class="gila" src="@GILA@">
<div class="foot">objeck.org</div>"""


def browser():
    found = os.environ.get("OBJECK_BROWSER")
    if found:
        return found
    for name in ("msedge", "google-chrome", "chromium", "chrome"):
        found = shutil.which(name)
        if found:
            return found
    for found in (r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
                  r"C:\Program Files\Google\Chrome\Application\chrome.exe",
                  "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"):
        if os.path.exists(found):
            return found
    sys.exit("no Chrome or Edge found; set OBJECK_BROWSER")


def lizard(folder):
    """The mascot without its card: no sky, hills, skyline or captions, so it sits on any background."""
    svg = MASCOT.read_text(encoding="utf-8")
    svg = re.sub(r"<text\b.*?</text>", "", svg, flags=re.S)
    svg = svg.replace('<rect width="640" height="640" fill="url(#sky)"/>', "")
    svg = re.sub(r'<path transform="translate\(0 -140\)"[^>]*/>', "", svg)
    svg = re.sub(r'<(rect|circle)[^>]*url\(#halo\)[^>]*/>', "", svg)  # its square edge shows
    skyline = svg.find('<g transform="translate(-314 224.0) scale(0.8)">')
    art = svg.find('<g transform="translate(318 282)')
    if skyline < 0 or art < skyline:
        sys.exit("the mascot's layers changed; update lizard()")
    path = folder / "lizard.svg"
    path.write_text(svg[:skyline] + svg[art:], encoding="utf-8")
    return path


def main():
    exe = browser()
    with tempfile.TemporaryDirectory() as name:
        folder = pathlib.Path(name)
        gila = lizard(folder)
        for out, body, width, height in ((CARD, CARD_BODY, 1200, 630), (PREVIEW, PREVIEW_BODY, 1280, 640)):
            page = folder / (out.stem + ".html")
            html = (STYLE + body).replace("@W@", str(width)).replace("@H@", str(height))
            page.write_text(html.replace("@GILA@", gila.as_uri()).replace("@LOGO@", LOGO.as_uri()),
                            encoding="utf-8")
            before = out.stat().st_mtime_ns if out.exists() else 0
            subprocess.run([exe, "--headless=new", "--disable-gpu", "--hide-scrollbars",
                            "--user-data-dir=" + str(folder / "profile"), "--force-device-scale-factor=1",
                            "--window-size=%d,%d" % (width, height), "--screenshot=" + str(out), page.as_uri()],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=90)
            if not out.exists() or out.stat().st_mtime_ns == before:
                sys.exit("%s was not written" % out)
            print("wrote", out.relative_to(ROOT))


if __name__ == "__main__":
    main()
